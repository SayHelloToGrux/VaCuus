// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT
#include "Misc/EngineVersionComparison.h"
#include "VaCuusMaterialDraw.h"

#include "VaCuusCommandBuffer.h"
#include "VaCuusDefines.h"
#include "VaCuusReplayRenderer.h" // VaCuusReplay::MakePixelToClipMatrix — the pass projection the view UB mirrors
#include "VaCuusStyleSet.h"
#include "VaCuusUIShaders.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
#include "RenderUtils.h"
#else
#include "GameTime.h"
#include "GlobalRenderResources.h"
#include "Materials/MaterialRenderProxy.h"
#endif
#include "MaterialShared.h"
#include "PipelineStateCache.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ShaderParameterUtils.h"
#include "ShowFlags.h"

#include <atomic>

// Same type names, same entry points, same .usf as the spike (commit 8d14cd5): the
// registered shader types carry over, so nothing recompiles for the rename.
IMPLEMENT_MATERIAL_SHADER_TYPE(, FVaCuusMaterialVS, TEXT("/Plugin/VaCuus/Private/VaCuusMaterial.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FVaCuusMaterialPS, TEXT("/Plugin/VaCuus/Private/VaCuusMaterial.usf"), TEXT("MainPS"), SF_Pixel);

/**
 * RENDERER_API but declared in a private engine header (SceneRendering.h:3135), so the
 * declaration is repeated here rather than included. It swaps the real noise textures
 * into the fabricated view UB — the same patch Slate applies to ITS fabricated UB
 * (SlateRHIRenderingPolicy.cpp:751-753); without it a material using the Noise node
 * samples a white dummy.
 */
RENDERER_API void UpdateNoiseTextureParameters(FViewUniformShaderParameters& ViewUniformShaderParameters);

/**
 * THE TIER'S MASTER SWITCH, default 1 since Task 5b (the spike ran it dark at 0). Off
 * means the recorder stops resolving style keys — `shader(<stylekey>)` then refuses
 * like any unknown key. Flipping it OFF at runtime does not undraw already-compiled
 * decorators (their descs are live resources); it stops new compiles and is honestly a
 * kill-switch, not a toggle.
 */
static TAutoConsoleVariable<int32> CVarVaCuusMaterialDecorators(
	TEXT("vacuus.MaterialDecorators"),
	1,
	TEXT("M5 material-decorator tier (spec §3.3, GO). 1 (default) = `decorator: shader(<key>)` resolves registered ")
	TEXT("UVaCuusStyleSet keys to MD_UI materials drawn in the replay pass. 0 = style keys refuse at CompileShader ")
	TEXT("(builtins and gradients unaffected)."));

/**
 * THE FREEZE REMEDY'S KILL-SWITCH, kept from the spike (same name, same default): the
 * composite cannot re-evaluate a material and the RT is written only in the
 * publish-gated replay branch (spec §2(f)), so a time-animated MD_UI material freezes
 * between publishes. 1 = a view whose live shader table holds a Material kind publishes
 * every recorded frame, clamped to engine rate (the per-recorder term in
 * EndFrameAndPublish). 0 = observe the freeze the remedy exists for.
 */
static TAutoConsoleVariable<int32> CVarVaCuusMaterialForcedRepublish(
	TEXT("vacuus.MaterialForcedRepublish"),
	1,
	TEXT("1 (default) = while a view holds a live material decorator, every recorded UI frame publishes (clamped to ")
	TEXT("one per engine frame), so the replay pass re-evaluates materials with fresh time/parameters. ")
	TEXT("0 = observe the publish-gate freeze the remedy exists for."));

namespace VaCuusMaterialDraw
{
static std::atomic<int64> GDrawCount{0};		 // render thread writes, anyone reads
static std::atomic<int64> GShaderMissCount{0};	 // render thread writes, anyone reads
static std::atomic<int64> GUnresolvedCount{0};	 // render thread writes, anyone reads

bool IsEnabled()
{
	return CVarVaCuusMaterialDecorators.GetValueOnAnyThread() != 0;
}

bool IsForcedRepublishEnabled()
{
	return CVarVaCuusMaterialForcedRepublish.GetValueOnAnyThread() != 0;
}

int64 GetDrawCount()
{
	return GDrawCount.load(std::memory_order_relaxed);
}

int64 GetShaderMissCount()
{
	return GShaderMissCount.load(std::memory_order_relaxed);
}

int64 GetUnresolvedCount()
{
	return GUnresolvedCount.load(std::memory_order_relaxed);
}

/**
 * The synthetic view UB — Slate's own recipe for drawing UI materials outside any scene
 * (SlateRHIRenderingPolicy.cpp:706-756), reproduced: ortho FViewMatrices whose
 * projection matches the replay pass in XY, with an invertible Z range on UE 4.27.
 * Use the RT-sized view rect, game show flags and the two
 * patches Slate applies on top (noise textures; BufferToSceneTextureScale positive).
 * ONE UB per replay pass with material draws — built lazily by the first such draw.
 */
#if UE_VERSION_OLDER_THAN(5, 0, 0)
static void CreateMaterialView(FPassState& PassState, FIntPoint RTSize, const FMatrix44f& Projection)
{
	const FEngineShowFlags ShowFlags(ESFIM_Game);
	FSceneViewFamily::ConstructionValues FamilyValues(nullptr, nullptr, ShowFlags);
	FamilyValues.SetWorldTimes(PassState.AppTime.WorldTime, PassState.AppTime.DeltaTime, PassState.AppTime.RealTime);
	PassState.ViewFamily = MakeUnique<FSceneViewFamilyContext>(FamilyValues);

	const FIntRect ViewRect(FIntPoint::ZeroValue, RTSize);
	FSceneViewInitOptions Options;
	Options.ViewFamily = PassState.ViewFamily.Get();
	Options.SetViewRectangle(ViewRect);
	Options.ViewOrigin = FVector::ZeroVector;
	Options.ViewRotationMatrix = FMatrix::Identity;
	Options.ProjectionMatrix = Projection;
	// The raster projection pins z at 0.5. For the view, Slate's reversed-Z range of
	// [-100, 100] keeps the same UI plane at 0.5 while allowing SceneView.cpp:487
	// to reconstruct finite depth and MaterialTemplate.ush:2677 to reconstruct position.
	Options.ProjectionMatrix.M[2][2] = -1.0f / 200.0f;
	Options.BackgroundColor = FLinearColor::Black;
	Options.OverlayColor = FLinearColor::White;
	FSceneView* View = new FSceneView(Options);
	PassState.ViewFamily->Views.Add(View);

	FViewUniformShaderParameters Parameters;
	Parameters.VTFeedbackBuffer = GEmptyVertexBufferWithUAV->UnorderedAccessViewRHI;
	View->SetupCommonViewUniformBufferParameters(Parameters, RTSize, 1, ViewRect, View->ViewMatrices, FViewMatrices());
	Parameters.WorldViewOrigin = View->ViewMatrices.GetViewOrigin();
	UpdateNoiseTextureParameters(Parameters);
	View->ViewUniformBuffer = TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(Parameters, UniformBuffer_SingleFrame);
	PassState.View = View;
}

TUniformBufferRef<FViewUniformShaderParameters> CreateViewUniformBuffer(FIntPoint RTSize, const FMatrix44f& Projection)
{
	// The same recipe as the replay pass's view, at time zero; only the uniform buffer outlives it.
	FPassState PassState;
	CreateMaterialView(PassState, RTSize, Projection);
	return PassState.View->ViewUniformBuffer;
}
#else
TUniformBufferRef<FViewUniformShaderParameters> CreateViewUniformBuffer(FIntPoint RTSize, const FMatrix44f& Projection)
{
	static const FEngineShowFlags DefaultShowFlags(ESFIM_Game);
	const FIntRect ViewRect(0, 0, RTSize.X, RTSize.Y);

	FViewMatrices::FMinimalInitializer Initializer;
	Initializer.ProjectionMatrix = FMatrix(Projection);
	Initializer.ConstrainedViewRect = ViewRect;
	const FViewMatrices ViewMatrices(Initializer);

	const FSetupViewUniformParametersInputs SetupInputs = {
		.EngineShowFlags = &DefaultShowFlags,
		.UnscaledViewRect = ViewRect,
		// Real app time so Time-driven materials ANIMATE across publishes — the forced
		// republish is what makes the publishes happen; this is what makes them differ.
		.Time = FGameTime::GetTimeSinceAppStart(),
	};

	FViewUniformShaderParameters Parameters;
	SetupCommonViewUniformBufferParameters(Parameters, RTSize, 1, ViewRect, ViewMatrices, ViewMatrices, SetupInputs);

	// Slate's own two post-patches (SlateRHIRenderingPolicy.cpp:744-753). VT feedback is
	// NOT wired (VT-sampling materials are refused at registration — the registry's
	// named refusal); the empty UAV keeps the UB's resource table valid where the RHI
	// validates it.
	Parameters.BufferToSceneTextureScale = FVector2f(1.0f, 1.0f);
	UpdateNoiseTextureParameters(Parameters);
	if (GEmptyStructuredBufferWithUAV && GEmptyStructuredBufferWithUAV->UnorderedAccessViewRHI)
	{
		Parameters.VTFeedbackBuffer = GEmptyStructuredBufferWithUAV->UnorderedAccessViewRHI;
	}

	return TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(Parameters, UniformBuffer_SingleFrame);
}

#endif

/**
 * THE MATERIAL-SHADER WALK — Slate's, verbatim in shape (SlateRHIRenderingPolicy.cpp
 * :1157-1170): refresh the proxy's uniform expression cache, ask the material for OUR
 * shader types, and fall back down the proxy chain. Returns the resolved material, or
 * null when the whole chain is pair-less.
 *
 * WHAT THE FALLBACK IS NOT: a default UI material. The engine has none — GDefaultMaterialNames
 * maps MD_UI to Engine.DefaultMaterialName (Material.cpp:581-594), which is WorldGridMaterial
 * (BaseEngine.ini:155), an MD_Surface material; both shader types above gate on MD_UI, so the
 * fallback proxy can never carry the pair. An MD_UI material that is still compiling therefore
 * walks to null and its draw is SKIPPED (GShaderMissCount); the registration-time pre-warm,
 * not this walk, is what closes that window. An earlier version of this comment claimed the
 * draw "lands on the default UI material" — it was wrong, and nothing in the code did that.
 */
static const FMaterial* WalkForShaders(FRHICommandListBase& RHICmdList, const FMaterialRenderProxy*& InOutProxy,
	TShaderRef<FVaCuusMaterialVS>& OutVS, TShaderRef<FVaCuusMaterialPS>& OutPS)
{
	FMaterialShaderTypes ShaderTypes;
	ShaderTypes.AddShaderType<FVaCuusMaterialVS>();
	ShaderTypes.AddShaderType<FVaCuusMaterialPS>();

	const FMaterialRenderProxy* Proxy = InOutProxy;
	while (Proxy)
	{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		const FMaterial* Candidate = Proxy->GetMaterialNoFallback(GMaxRHIFeatureLevel);
		const FMaterialShaderMap* ShaderMap = Candidate && Candidate->GetMaterialDomain() == MD_UI
			? Candidate->GetRenderingThreadShaderMap() : nullptr;
		if (ShaderMap)
		{
			if (Candidate->IsRenderingThreadShaderMapComplete())
			{
				// Complete means all eligible stages are present. A preview resource may
				// exclude this pair and TryGetShaders would assert (MaterialShared.cpp:2584).
				OutVS = ShaderMap->GetShader<FVaCuusMaterialVS>();
				OutPS = ShaderMap->GetShader<FVaCuusMaterialPS>();
			}
			else if (Candidate->ShouldCacheShaders(ShaderTypes, nullptr))
			{
				// Eligible incomplete maps can submit deferred compile jobs here.
				FMaterialShaders Shaders;
				if (Candidate->TryGetShaders(ShaderTypes, nullptr, Shaders))
				{
					Shaders.TryGetShader(SF_Vertex, OutVS);
					Shaders.TryGetShader(SF_Pixel, OutPS);
				}
			}
			if (OutVS.IsValid() && OutPS.IsValid())
			{
				Proxy->UpdateUniformExpressionCacheIfNeeded(GMaxRHIFeatureLevel);
				InOutProxy = Proxy;
				return Candidate;
			}
			OutVS.Reset();
			OutPS.Reset();
		}
#else
		const FMaterial* Candidate = Proxy->UpdateUniformExpressionCacheIfNeeded(RHICmdList, GMaxRHIFeatureLevel);
		FMaterialShaders Shaders;
		if (Candidate && Candidate->TryGetShaders(ShaderTypes, nullptr, Shaders))
		{
			Shaders.TryGetShader(SF_Vertex, OutVS);
			Shaders.TryGetShader(SF_Pixel, OutPS);
			if (OutVS.IsValid() && OutPS.IsValid())
			{
				InOutProxy = Proxy;
				return Candidate;
			}
		}
#endif
		Proxy = Proxy->GetFallback(GMaxRHIFeatureLevel);
	}

	return nullptr;
}

bool DrawMaterial_RenderThread(FRHICommandList& RHICmdList, FPassState& PassState, FIntPoint RTSize,
	const FMatrix44f& DrawMatrix, const FVaCuusShaderDesc& Desc,
	VaCuusRHI::FVertexBuffer* VertexBuffer, VaCuusRHI::FIndexBuffer* IndexBuffer, int32 NumVertices, int32 NumIndices,
	FRHIDepthStencilState* DepthStencilState, uint32 StencilRef, bool& bLoggedUnresolved)
{
	check(IsInRenderingThread());

	const uint64 StableId = Desc.MaterialId;
	const FString& Key = Desc.BuiltinKey;

	const FMaterialRenderProxy* Proxy = FVaCuusStyleRegistry::ResolveProxy_RenderThread(StableId);
	if (!Proxy)
	{
		// The unregistered-under-a-live-draw refusal the registry documents: the mirror
		// dropped the id before the game-side root could drop the material, so this can
		// only ever be an absent entry, never a dangling proxy. The live replay
		// shader owns the warning latch and retires it with the handle.
		GUnresolvedCount.fetch_add(1, std::memory_order_relaxed);
		if (!bLoggedUnresolved)
		{
			bLoggedUnresolved = true;
			UE_LOG(LogVaCuus, Warning,
				TEXT("DrawShader: style key '%s' (id %llu) is no longer registered — the decorator draws nothing. ")
				TEXT("Live documents keep their compiled keys until they restyle or reload"),
				*Key, StableId);
		}
		return false;
	}

#if UE_VERSION_OLDER_THAN(5, 0, 0)
	if (!PassState.View)
	{
		CreateMaterialView(PassState, RTSize, VaCuusReplay::MakePixelToClipMatrix(RTSize));
	}
#else
	if (!PassState.ViewUB.IsValid())
	{
		// First material draw of this pass: build the pass's one view UB.
		PassState.ViewUB = CreateViewUniformBuffer(RTSize, VaCuusReplay::MakePixelToClipMatrix(RTSize));
	}

#endif

	TShaderRef<FVaCuusMaterialVS> VertexShader;
	TShaderRef<FVaCuusMaterialPS> PixelShader;
	const FMaterial* Material = WalkForShaders(RHICmdList, Proxy, VertexShader, PixelShader);
	if (!Material)
	{
		// The async-compile transient (the spike's frame-2 observation): skipped draw +
		// one Verbose line per pass until TryGetShaders yields — which the fallback walk
		// does naturally once the shader map lands. The registration-time pre-warm
		// exists to make this window end before the first draw.
		GShaderMissCount.fetch_add(1, std::memory_order_relaxed);
		if (!PassState.bLoggedShaderMiss)
		{
			PassState.bLoggedShaderMiss = true;
			UE_LOG(LogVaCuus, Verbose,
				TEXT("DrawShader: no FVaCuusMaterialVS/PS pair down the proxy chain for '%s' — draw skipped this pass"),
				*Key);
		}
		return false;
	}

	// A material draw is a full pipeline, not a PS swap — the VS differs from the
	// recorded-draw pipeline too. Everything else matches it: SAME vertex declaration,
	// SAME premultiplied One/InvSrcAlpha blend (the .usf maps material blend modes onto
	// it, so no blend-state switch either), so PSO count grows by one per distinct
	// material shader map, cached by the engine's PSO cache like any other. N
	// consecutive draws with one material bind once (the PassState memo); the caller
	// invalidates ITS pipeline memo after us (EBoundPS::Material in ReplayCommands).
	FRHIVertexShader* VertexShaderRHI = VertexShader.GetVertexShader();
	FRHIPixelShader* PixelShaderRHI = PixelShader.GetPixelShader();
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_VERSION_OLDER_THAN(5, 0, 0)
	if (PassState.SharedPixelShaderForTest)
	{
		if (!ensureMsgf(PassState.SharedPixelShaderForTest->GetHash() == PixelShaderRHI->GetHash(),
			TEXT("The consecutive-stage test must supply identical pixel shader code")))
		{
			return false;
		}
		PixelShaderRHI = PassState.SharedPixelShaderForTest;
	}
#endif
	// Cooked shader libraries deduplicate stages independently (ShaderCodeLibrary.cpp:948,1065).
	if (PassState.BoundMaterialVS != VertexShaderRHI || PassState.BoundMaterialPS != PixelShaderRHI ||
		PassState.BoundDepthStencil != DepthStencilState)
	{
		PassState.BoundMaterialVS = VertexShaderRHI;
		PassState.BoundMaterialPS = PixelShaderRHI;
		PassState.BoundDepthStencil = DepthStencilState;
		PassState.BoundStencilRef = int64(StencilRef);

		FGraphicsPipelineStateInitializer GraphicsPSOInit;
		RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
		GraphicsPSOInit.BlendState =
			TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
		GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
		// The CALLER's, since bead VaCuus-4ik: inside a clip-masked subtree this is the stencil
		// EQUAL test, and hardcoding "no stencil" here is what would let a material decorator
		// paint outside the scroll container every other draw in the frame respects.
		GraphicsPSOInit.DepthStencilState = DepthStencilState;
		GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GVaCuusVertexDeclaration.VertexDeclarationRHI;
		GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShaderRHI;
		GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShaderRHI;
		GraphicsPSOInit.PrimitiveType = PT_TriangleList;
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit);
		RHICmdList.SetStencilRef(StencilRef);
#else
		SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, StencilRef);
#endif
	}
	else if (PassState.BoundStencilRef != int64(StencilRef))
	{
		// Same pipeline, deeper (or shallower) mask level. Command-list state, no PSO switch.
		PassState.BoundStencilRef = int64(StencilRef);
		RHICmdList.SetStencilRef(StencilRef);
	}

	{
		// Channel 3 of the material's vertex table: the paint box in WHOLE pixels, >= 1.
		// Rounded because Slate's PixelSize is an integer (RenderingCommon.h:298-299) and a
		// content-box decorator under a fractional padding records a fractional fill size;
		// clamped because a box not yet laid out is 0 x 0 and a material may divide by it.
		const FVector2f PaintBoxPx = FVector2f::Max(
			FVector2f(FMath::RoundToFloat(Desc.Dimensions.X), FMath::RoundToFloat(Desc.Dimensions.Y)),
			FVector2f::UnitVector);
		// Slot 4's source. Unrounded on purpose: it reproduces DecoratorShader's own
		// (pos - offset) / dims, where dims is the fill size as recorded.
		const FVector4f PaintBox = Desc.bHasPaintOffset
			? FVector4f(Desc.PaintOffset.X, Desc.PaintOffset.Y,
				FMath::Max(Desc.Dimensions.X, 1.0f), FMath::Max(Desc.Dimensions.Y, 1.0f))
			: FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		VertexShader->SetParameters(RHICmdList, VertexShaderRHI, *PassState.View, Proxy, *Material, DrawMatrix, PaintBoxPx, PaintBox);
		PixelShader->SetParameters(RHICmdList, PixelShaderRHI, *PassState.View, Proxy, *Material);
	}
#else
		FRHIBatchedShaderParameters& BatchedParameters = RHICmdList.GetScratchShaderParameters();
		VertexShader->SetParameters(BatchedParameters, PassState.ViewUB, DrawMatrix, PaintBoxPx, PaintBox);
		RHICmdList.SetBatchedShaderParameters(VertexShaderRHI, BatchedParameters);
	}
	{
		FRHIBatchedShaderParameters& BatchedParameters = RHICmdList.GetScratchShaderParameters();
		PixelShader->SetParameters(BatchedParameters, PassState.ViewUB, Proxy, *Material);
		RHICmdList.SetBatchedShaderParameters(PixelShaderRHI, BatchedParameters);
	}

#endif

	RHICmdList.SetStreamSource(0, VertexBuffer, 0);
	RHICmdList.DrawIndexedPrimitive(IndexBuffer,
		/*BaseVertexIndex=*/0, /*FirstInstance=*/0, uint32(NumVertices),
		/*StartIndex=*/0, uint32(NumIndices / 3), /*NumInstances=*/1);
	GDrawCount.fetch_add(1, std::memory_order_relaxed);
	return true;
}

void PreWarmProxy_RenderThread(FRHICommandListImmediate& RHICmdList, const FMaterialRenderProxy* Proxy)
{
	check(IsInRenderingThread());

	const FMaterialRenderProxy* Resolved = Proxy;
	TShaderRef<FVaCuusMaterialVS> VertexShader;
	TShaderRef<FVaCuusMaterialPS> PixelShader;
	const FMaterial* Material = WalkForShaders(RHICmdList, Resolved, VertexShader, PixelShader);

	// The measurement hook for the report's "did the frame-2 transient survive?": a
	// pair found HERE means the first draw cannot miss; "not yet" here followed by no
	// draw-time Verbose miss means the map landed in between; a draw-time miss after a
	// "not yet" is the transient surviving pre-warm.
	UE_LOG(LogVaCuus, Verbose, TEXT("Style pre-warm: material shader pair %s at registration (proxy %p)"),
		Material ? TEXT("READY") : TEXT("unavailable — first draws may skip"),
		static_cast<const void*>(Proxy));
}
} // namespace VaCuusMaterialDraw
