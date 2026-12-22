// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

#include "VaCuusWorldSink.h"

#include "VaCuusCommandBuffer.h"
#include "VaCuusDefines.h"
#include "VaCuusLegacyRHICompat.h"
#include "VaCuusStats.h"

#include "GenerateMips.h"
#include "RHICommandList.h"
// IPooledRenderTarget via the umbrella, not the 5.8-only split header -- see the
// include note in VaCuusWorldSink.h.
#include "RendererInterface.h"
#include "RenderGraphBuilder.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
#include "CommonRenderResources.h" // GEmptyVertexDeclaration
#include "GlobalShader.h"
#include "Misc/MemStack.h"
#include "PipelineStateCache.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "ShaderCompilerCore.h" // CFLAG_UseFullPrecisionInPS
#include "ShaderParameterStruct.h"

/**
 * UE 4.27's world panel mip chain, one level from the level above it, on every RHI (HSA-11.5).
 *
 * Not FGenerateMips. Its 4.27 raster pass, the one this sink called on mobile, passes the
 * screen rectangle's 0..1 positions straight to SV_Position (ComputeGenerateMips.usf:47-51,
 * GScreenRectangleVertexBuffer, CommonRenderResources.cpp:26-36), so each level gets a quarter
 * of its pixels and the rest keeps whatever it held. Its compute pass writes a UAV into
 * PF_B8G8R8A8, a format Vulkan does not require to support storage (VaCuusWorldComponent.cpp,
 * UpdateRenderTarget, keeps the engine from running either). One pass for every RHI also means
 * the desktop tests run the pass the headset runs, if not its Vulkan compile.
 */
class FVaCuusWorldMipsVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVaCuusWorldMipsVS);
	SHADER_USE_PARAMETER_STRUCT(FVaCuusWorldMipsVS, FGlobalShader);
	using FParameters = FEmptyShaderParameters;
};

class FVaCuusWorldMipsPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVaCuusWorldMipsPS);
	SHADER_USE_PARAMETER_STRUCT(FVaCuusWorldMipsPS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, SourceMip)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
		SHADER_PARAMETER(FVector2D, InvDestSize)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		// Vulkan on mobile compiles pixel shaders at mediump unless asked otherwise (the Oculus
		// fork's VulkanBackend.cpp:3989, VulkanShaderCompiler.cpp:3084-3086). At half precision
		// a pixel position past 1024 loses its .5, and a UV near 1 moves in steps of 1/2048: half
		// a texel of a 1024-wide level, which a 2048-wide panel's mip 1 is.
		OutEnvironment.CompilerFlags.Add(CFLAG_UseFullPrecisionInPS);
	}
};

IMPLEMENT_GLOBAL_SHADER(FVaCuusWorldMipsVS, "/Plugin/VaCuus/Private/VaCuusWorldMips.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FVaCuusWorldMipsPS, "/Plugin/VaCuus/Private/VaCuusWorldMips.usf", "MainPS", SF_Pixel);

namespace VaCuusWorldMipsPrivate
{
static FIntPoint MipExtent(const FRDGTextureDesc& Desc, uint32 MipLevel)
{
	return FIntPoint(FMath::Max(Desc.Extent.X >> MipLevel, 1), FMath::Max(Desc.Extent.Y >> MipLevel, 1));
}

static void AddMipPasses(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	TShaderMapRef<FVaCuusWorldMipsVS> VertexShader(ShaderMap);
	TShaderMapRef<FVaCuusWorldMipsPS> PixelShader(ShaderMap);

	const FRDGTextureDesc& Desc = Texture->Desc;
	for (uint32 MipLevel = 1; MipLevel < Desc.NumMips; ++MipLevel)
	{
		const FIntPoint DestExtent = MipExtent(Desc, MipLevel);

		// Mip N-1 is read through an SRV of that level alone while mip N is the render target,
		// and RDG transitions the two subresources apart; the engine's raster generator binds
		// the same pair (GenerateMips.cpp:110-112).
		FVaCuusWorldMipsPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FVaCuusWorldMipsPS::FParameters>();
		PassParameters->SourceMip = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Texture, MipLevel - 1));
		PassParameters->SourceSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->InvDestSize = FVector2D(1.0f / DestExtent.X, 1.0f / DestExtent.Y);
		// No load: the triangle covers every pixel of the level.
		PassParameters->RenderTargets[0] = FRenderTargetBinding(Texture, ERenderTargetLoadAction::ENoAction, MipLevel);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("VaCuusWorldMips DestMipLevel=%d", MipLevel),
			PassParameters,
			ERDGPassFlags::Raster,
			[VertexShader, PixelShader, PassParameters, DestExtent](FRHICommandList& RHICmdList)
			{
				RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, float(DestExtent.X), float(DestExtent.Y), 1.0f);

				FGraphicsPipelineStateInitializer Pipeline;
				RHICmdList.ApplyCachedRenderTargets(Pipeline);
				Pipeline.BlendState = TStaticBlendState<>::GetRHI();
				Pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				Pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				Pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				Pipeline.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				Pipeline.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				Pipeline.PrimitiveType = PT_TriangleList;
				SetGraphicsPipelineState(RHICmdList, Pipeline);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
				RHICmdList.DrawPrimitive(0, 1, 1);
			});
	}
}

static void AddMipClearPasses(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture)
{
	for (uint32 MipLevel = 1; MipLevel < Texture->Desc.NumMips; ++MipLevel)
	{
		// The render target's own clear value, transparent (the component sets ClearColor
		// before InitCustomFormat; InitDynamicRHI binds it, TextureRenderTarget2D.cpp:503).
		FRenderTargetParameters* Parameters = GraphBuilder.AllocParameters<FRenderTargetParameters>();
		Parameters->RenderTargets[0] = FRenderTargetBinding(Texture, ERenderTargetLoadAction::EClear, MipLevel);
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("VaCuusWorldMipClear MipLevel=%d", MipLevel),
			Parameters,
			ERDGPassFlags::Raster,
			[](FRHICommandList&) {});
	}
}
} // namespace VaCuusWorldMipsPrivate
#endif

void FVaCuusWorldSink::SetPendingBuffer_RenderThread(FRHICommandListImmediate& RHICmdList, TUniquePtr<FVaCuusCommandBuffer> InBuffer)
{
	check(IsInRenderingThread());
	if (!InBuffer)
	{
		return;
	}
	NumArrivals.fetch_add(1, std::memory_order_relaxed);

	// EnsureOutputRT BEFORE Replay, the Slate element's own order
	// (VaCuusSlateElement.cpp:113-141): Replay's mid-pass-recreate tripwire
	// (VaCuusReplayRenderer.cpp:56-64) ensure()s the RT already matches the buffer's
	// ViewSize -- the tripwire protects a composite that registered the texture at
	// graph-build time, which this path does not have, but tripping an ensure per
	// resize would still bury the log and the ordering costs nothing.
	Replayer.EnsureOutputRT(RHICmdList, InBuffer->ViewSize);

	// The async upload starts HERE, before anything else touches this buffer (bead
	// VaCuus-9b3, finishing what akj.6.25 did for the screen path). The placement rule is
	// the same one BeginAsyncTextureUploads' header states and it is about RDG, not about
	// replay: QueueAsyncCommandListSubmit detaches and dispatches whatever the immediate
	// list has recorded so far, so it must not run while a graph is half-built. This path
	// builds its only graph inside GenerateDestinationMips, three calls below -- so the
	// legal window is everything above it, and the top of the function is where the
	// payload is still in the buffer.
	//
	// NO EnsureOutputRT ORDERING SUBTLETY between the two: EnsureOutputRT's texture
	// creation is a complete command, and dispatching the stream that carries it is what
	// this call does to every command before it, in order.
	Replayer.BeginAsyncTextureUploads(RHICmdList, *InBuffer);

	Replayer.Replay(RHICmdList, *InBuffer);

	// The copy is recorded on the same immediate list the parallel upload list was queued
	// into, AFTER it, so it inherits the engine's ordering rather than needing a fence of
	// ours: the RHI thread does not replay a queued list until FinishRecording() has run on
	// it (RHICommandList.h:4448-4453), and it replays the lists in queue order. A world
	// panel therefore cannot copy an unfilled image into its render target.
	CopyToDestination(RHICmdList);
}

void FVaCuusWorldSink::SetDestination_RenderThread(FRHICommandListImmediate& RHICmdList, FTextureRHIRef InDestination)
{
	check(IsInRenderingThread());
	Destination = MoveTemp(InDestination);

	// The pooled wrapper holds its own TRefCountPtr<FRHITexture>; released with the
	// slot it wrapped, so a retired destination is not kept alive by our cache.
	// GenerateDestinationMips rebuilds it on the next >1-mip copy.
	DestinationPooled.SafeRelease();

#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// UE 4.27: the levels below mip 0 of a fresh destination hold whatever memory they were
	// given -- on Vulkan, a pool allocation's previous contents -- until the first copy builds
	// them, and the repaint below skips before the first replay or mid-resize. UE5's engine
	// builds them from the cleared mip 0 at init (its UpdateDeferredResource); the 4.27
	// panel's render target leaves that to us (VaCuusWorldComponent.cpp,
	// UpdateRenderTarget), so they start cleared too.
	if (Destination.IsValid() && Destination->GetNumMips() > 1)
	{
		ClearDestinationMips(RHICmdList);
	}
#endif

	// The immediate repaint the header calls load-bearing: a fresh destination on an
	// idle view would otherwise wait for a publish the idle gate never sends. No-ops
	// harmlessly before the first replay (no OutputRT yet) or while extents disagree
	// mid-resize (the guard skips; the matching publish is already on its way, since
	// a resize always relayouts and ViewSize is hashed -- VaCuusCommandBuffer.h:561).
	if (Destination.IsValid())
	{
		CopyToDestination(RHICmdList);
	}
}

void FVaCuusWorldSink::ReleaseResources_RenderThread()
{
	check(IsInRenderingThread());
	Replayer.ReleaseResources();
	Destination.SafeRelease();
	DestinationPooled.SafeRelease();
}

void FVaCuusWorldSink::CopyToDestination(FRHICommandListImmediate& RHICmdList)
{
	FRHITexture* Source = Replayer.GetOutputRT();
	if (!Source || !Destination.IsValid())
	{
		return;
	}

	// The extent guard (spec 2(g)): skip on mismatch, self-healing -- see the header.
	if (VaCuusRHI::GetSizeXY(Source) != VaCuusRHI::GetSizeXY(Destination))
	{
		NumExtentSkips.fetch_add(1, std::memory_order_relaxed);
		UE_LOG(LogVaCuus, Verbose, TEXT("World sink copy skipped: RT %dx%d vs destination %dx%d (resize in flight)"),
			VaCuusRHI::GetSizeXY(Source).X, VaCuusRHI::GetSizeXY(Source).Y, VaCuusRHI::GetSizeXY(Destination).X, VaCuusRHI::GetSizeXY(Destination).Y);
		return;
	}

	// Formats agree by construction -- both sides are PF_B8G8R8A8 without TexCreate_SRGB
	// (VaCuusReplayRenderer.cpp:172-178; the component's InitCustomFormat with
	// bForceLinearGamma=true, whose IsSRGB() is !bForceLinearGamma for override formats,
	// TextureRenderTarget2D.cpp:72-87) -- so this can only fire if someone changes one
	// side's creation without the other.
	if (!ensureMsgf(Source->GetFormat() == Destination->GetFormat(),
			TEXT("World sink copy format mismatch: %d vs %d"), int32(Source->GetFormat()), int32(Destination->GetFormat())))
	{
		return;
	}

	{
		// Braced so the scope CLOSES before the mips branch: WorldCopy and WorldMips
		// are disjoint samples a reader may sum, never nested -- an open copy scope
		// around the generation would double-count it into both lines.
		VACUUS_PERF_SCOPE(WorldCopy);

		// OutputRT sits in SRVMask outside Replay by class invariant
		// (VaCuusReplayRenderer.cpp:176-177, :617), so its transitions are explicit
		// round trips. The destination's before-state is Unknown on purpose: a freshly
		// (re)initialized render-target resource arrives in whatever state its InitRHI
		// left, and only after our first copy is SRVMask its steady state.
		RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::SRVMask, ERHIAccess::CopySrc));
		RHICmdList.Transition(FRHITransitionInfo(Destination, ERHIAccess::Unknown, ERHIAccess::CopyDest));
		// The extent is named, not left zero: a zero Size means "the whole resource", which UE 4.27's
		// D3D11 turns into ID3D11DeviceContext::CopyResource (D3D11Texture.cpp:2728-2733 there) -- and
		// CopyResource requires both resources to match in mip count, so into a mips-on destination
		// (the chain against the replay RT's single mip) D3D11 dropped the call and mip 0 stayed
		// clear (HSA-11.5). A named Size takes CopySubresourceRegion of mip 0 instead
		// (:2700-2726), the region every RHI copies for a zero Size anyway.
		FRHICopyTextureInfo CopyInfo;
		const FIntPoint Extent = VaCuusRHI::GetSizeXY(Source);
		CopyInfo.Size = FIntVector(Extent.X, Extent.Y, 1);
		RHICmdList.CopyTexture(Source, Destination, CopyInfo);
		RHICmdList.Transition(FRHITransitionInfo(Destination, ERHIAccess::CopyDest, ERHIAccess::SRVMask));
		RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::CopySrc, ERHIAccess::SRVMask));

		NumCopies.fetch_add(1, std::memory_order_relaxed);
	}

	// The copy above writes mip 0 only (FRHICopyTextureInfo::NumMips defaults to 1,
	// RHICommandList.h:207); a >1-mip destination means the component asked for a
	// chain (bGenerateMips -> bAutoGenerateMips -> NumMips = FloorLog2(max side) + 1,
	// TextureRenderTarget2D.cpp:96-103), and stale far mips under a fresh mip 0 would
	// show the OLD frame to any minified sample. One branch is the whole cost of the
	// off path: a 1-mip destination never reaches GenerateDestinationMips.
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	if (Destination->GetNumMips() > 1)
#else
	if (Destination->GetDesc().NumMips > 1)
#endif
	{
		GenerateDestinationMips(RHICmdList);
	}
}

void FVaCuusWorldSink::GenerateDestinationMips(FRHICommandListImmediate& RHICmdList)
{
	VACUUS_PERF_SCOPE(WorldMips);

	// FGenerateMips is RDG-only (GenerateMips.h:38-43), and an FRDGBuilder wants the
	// immediate list -- which every caller already is: both entry points are bodies of
	// ENQUEUE_RENDER_COMMAND lambdas (VaCuusRmlDocumentHost.cpp:548-552, the component's
	// slot update), whose parameter IS FRHICommandListImmediate. Bead VaCuus-9b3 made that
	// the TYPE of this path rather than a FRHICommandListImmediate::Get() check() here: a
	// runtime check parked behind the >1-mip branch is a rule most runs never evaluate,
	// while the parameter rejects a non-immediate caller at every call site, in every build.
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// UE 4.27's RDG keeps its bookkeeping on the thread's FMemStack (SceneRenderingAllocator
	// containers, RenderGraphDefinitions.h:291 and :419) and pushes no mark of its own. The
	// engine's own graphs run under one (UpdateDeferredResource, TextureRenderTarget2D.cpp:579;
	// Slate's DrawWindow_RenderThread, SlateRHIRenderer.cpp:694); these run in a bare render
	// command, where without this mark every publish would leave its graph on the stack for good.
	FMemMark MemMark(FMemStack::Get());
#endif
	FRDGBuilder GraphBuilder(RHICmdList);

	CacheRenderTarget(Destination, TEXT("VaCuusWorldPanelMips"), DestinationPooled);
	FRDGTextureRef DestinationRDG = GraphBuilder.RegisterExternalTexture(DestinationPooled);

	// THE TRANSITION STORY. The copy block left Destination in SRVMask (all
	// subresources -- our transitions are whole-texture). RDG assumes nothing about a
	// registered external texture's current state (prologue Access defaults to
	// Unknown, RenderGraphResources.h:110), transitions per PASS and per SUBRESOURCE
	// while the chain builds -- each level reads mip N-1 as SRV and writes mip N as
	// RTV or UAV (GenerateMips.cpp:154-196 raster, :234-261 compute; AutoDetect picks
	// compute iff the format has TypedUAVStore AND the texture carries the UAV flag,
	// :370-376, which is exactly when the RT resource added that flag,
	// TextureRenderTarget2D.cpp:498-504 -- the two sites consult the same
	// WillFormatSupportCompute, so they cannot disagree) -- and its epilogue returns
	// the whole texture to SRVMask (EpilogueAccess default, RenderGraphResources.h:361
	// and :454, applied at RenderGraphBuilder.cpp:4163). SRVMask in, SRVMask out: the
	// steady state the material sampler and the next copy's Unknown->CopyDest both
	// expect.
	//
	// THE GAMMA NOTE (WS-GAMMA): the chain is downsampled in display-encoded
	// premultiplied space -- the only space these pixels exist in (the replay RT is
	// raw-encoded bytes, VaCuusReplayRenderer.cpp:170-178, and this destination is
	// deliberately not sRGB-tagged, so the generator's own decode permutation stays
	// off, GenerateMips.cpp:209). Averaging encoded values darkens gradients slightly
	// on far mips -- accepted; premultiplied is the CORRECT form for edge filtering
	// (a straight-alpha average would bleed the transparent texels' dead RGB into
	// glyph edges as fringes).
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// UE 4.27: our own raster pass on every RHI, not FGenerateMips (see the shader classes above).
	VaCuusWorldMipsPrivate::AddMipPasses(GraphBuilder, DestinationRDG);
#else
	FGenerateMips::Execute(GraphBuilder, GMaxRHIFeatureLevel, DestinationRDG, FGenerateMipsParams{});
#endif

	GraphBuilder.Execute();

	NumMipGenerations.fetch_add(1, std::memory_order_relaxed);
}

#if UE_VERSION_OLDER_THAN(5, 0, 0)
void FVaCuusWorldSink::ClearDestinationMips(FRHICommandListImmediate& RHICmdList)
{
	FMemMark MemMark(FMemStack::Get()); // see GenerateDestinationMips
	FRDGBuilder GraphBuilder(RHICmdList);
	CacheRenderTarget(Destination, TEXT("VaCuusWorldPanelMips"), DestinationPooled);
	VaCuusWorldMipsPrivate::AddMipClearPasses(GraphBuilder, GraphBuilder.RegisterExternalTexture(DestinationPooled));
	GraphBuilder.Execute();
}
#endif
