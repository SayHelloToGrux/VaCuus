// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT
#include "Misc/EngineVersionComparison.h"
#include "Misc/AutomationTest.h"

#include "VaCuusCommandBuffer.h"
#include "VaCuusDefines.h"
#include "VaCuusRecordingRenderInterface.h"
#include "VaCuusSlateElement.h"

#include "VaCuusScreenPassCompat.h"
#include "RHIGPUReadback.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

#include <RmlUi/Core/Vertex.h>
#endif

#include <RmlUi/Core/Dictionary.h>
#include <RmlUi/Core/Variant.h>

#if WITH_DEV_AUTOMATION_TESTS

namespace VaCuusGlassOpacityGPU
{
static const FIntPoint ViewSize(64, 64);
static constexpr float Opacities[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 0.0f, 0.5f};
static constexpr int32 NumCases = UE_ARRAY_COUNT(Opacities);

struct FFrameResult
{
	bool bRead = false;
	float Pixel = 0.0f;
};

struct FCaseResult
{
	FFrameResult Published;
	FFrameResult Idle;
	uint64 GlassFrames = 0;
};

/**
 * The recorder sequence is covered through real RmlUi documents by BackdropOpacity and
 * DistillOpacity. Drive that sequence here directly (ElementEffects.cpp:277-305) so this
 * test isolates the production GPU path, including the GlassOpacity binding and blend.
 */
static TUniquePtr<FVaCuusCommandBuffer> RecordFrame(FVaCuusRecordingRenderInterface& Recorder,
	Rml::CompiledFilterHandle Blur, Rml::CompiledFilterHandle& PreviousOpacity, int32 CaseIndex)
{
	Recorder.BeginFrame(ViewSize);
	if (PreviousOpacity)
	{
		Recorder.ReleaseFilter(PreviousOpacity);
		PreviousOpacity = 0;
	}

	const float Opacity = Opacities[CaseIndex];
	if (Opacity > 0.0f && Opacity < 1.0f)
	{
		PreviousOpacity = Recorder.CompileFilter("backdrop-opacity", Rml::Dictionary{{"value", Rml::Variant(Opacity)}});
	}
	if (Opacity > 0.0f)
	{
		const Rml::LayerHandle Layer = Recorder.PushLayer();
		Recorder.CompositeLayers(Rml::LayerHandle(0), Layer, Rml::BlendMode::Blend,
			Rml::Span<const Rml::CompiledFilterHandle>(&Blur, 1));
		const Rml::Span<const Rml::CompiledFilterHandle> OpacityFilters = PreviousOpacity
			? Rml::Span<const Rml::CompiledFilterHandle>(&PreviousOpacity, 1)
			: Rml::Span<const Rml::CompiledFilterHandle>();
		Recorder.CompositeLayers(Layer, Rml::LayerHandle(0), Rml::BlendMode::Blend, OpacityFilters);
		Recorder.PopLayer();
	}

	if (CaseIndex == NumCases - 1)
	{
		// Retirement follows the last buffer's commands. Its distilled entry must still
		// serve the idle draw, which has no new resource payload or UI publication.
		Recorder.ReleaseFilter(PreviousOpacity);
		Recorder.ReleaseFilter(Blur);
		PreviousOpacity = 0;
	}
	return Recorder.EndFrameAndPublish();
}

/** Inverting the scene on an idle frame makes a stale scene/blur distinguishable in the readback. */
static FFrameResult DrawAndRead(FRHICommandListImmediate& RHICmdList, FVaCuusSlateElement& Element, bool bInvertScene,
	TArray<FColor>* Capture = nullptr
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	, const FVaCuusLegacyDrawContext* Context = nullptr, ETextureCreateFlags ExtraSceneFlags = TexCreate_None
#endif
	)
{
	FFrameResult Result;
	TArray<FColor> Checker;
	Checker.SetNumUninitialized(ViewSize.X * ViewSize.Y);
	for (int32 Y = 0; Y < ViewSize.Y; ++Y)
	{
		for (int32 X = 0; X < ViewSize.X; ++X)
		{
			const bool bWhite = ((X + Y) % 2 == 0) != bInvertScene;
			Checker[Y * ViewSize.X + X] = bWhite ? FColor::White : FColor::Black;
		}
	}

	const FRHITextureCreateDesc SceneDesc = FRHITextureCreateDesc::Create2D(TEXT("VaCuusGlassOpacityScene"), ViewSize, PF_B8G8R8A8)
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		.SetFlags(TexCreate_RenderTargetable | TexCreate_ShaderResource | ExtraSceneFlags)
		.SetInitialState(ERHIAccess::RTV);
#else
		.SetFlags(VaCuusTexCreate::RenderTargetable | VaCuusTexCreate::ShaderResource)
		.SetInitialState(ERHIAccess::SRVMask);
#endif
	FTextureRHIRef Scene = VaCuusRHI::CreateTexture(RHICmdList, SceneDesc);
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	FTexture2DRHIRef UploadTarget = Scene->GetTexture2D();
#else
	FRHITexture* UploadTarget = Scene;
#endif
	RHICmdList.UpdateTexture2D(UploadTarget, 0,
		FUpdateTextureRegion2D(0, 0, 0, 0, uint32(ViewSize.X), uint32(ViewSize.Y)),
		uint32(ViewSize.X * sizeof(FColor)), reinterpret_cast<const uint8*>(Checker.GetData()));

	FRHIGPUTextureReadback Readback(TEXT("VaCuusGlassOpacityReadback"));
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	FVaCuusLegacyDrawContext FullScene;
	FullScene.DestRect = FIntRect(FIntPoint::ZeroValue, ViewSize);
	FullScene.SceneViewRect = FullScene.DestRect;
	Element.DrawRenderThread(RHICmdList, &UploadTarget, Context ? *Context : FullScene);
	Readback.EnqueueCopy(RHICmdList, Scene);
#else
	FRDGBuilder GraphBuilder(RHICmdList);
	FRDGTextureRef Output = VaCuusScreenPass::RegisterExternalTexture(GraphBuilder, Scene, TEXT("VaCuusGlassOpacityScene"));
	FVaCuusDrawPassInputs Inputs;
	Inputs.OutputTexture = Output;
	Inputs.SceneViewRect = FIntRect(FIntPoint::ZeroValue, ViewSize);
	Inputs.ElementsOffset = FVector2f::ZeroVector;
	Inputs.ElementsMatrix = FMatrix44f::Identity;
	Element.Draw_RenderThread(GraphBuilder, Inputs);

	AddEnqueueCopyPass(GraphBuilder, &Readback, Output);
	GraphBuilder.Execute();
#endif
	VaCuusRHI::WaitForGPU(RHICmdList);
	int32 RowPitchInPixels = 0;
	if (const void* Data = VaCuusRHI::LockTextureReadback(RHICmdList, Readback, RowPitchInPixels))
	{
		const FColor* Pixels = static_cast<const FColor*>(Data);
		Result.Pixel = Pixels[(ViewSize.Y / 2) * RowPitchInPixels + ViewSize.X / 2].G / 255.0f;
		Result.bRead = true;
		if (Capture)
		{
			Capture->Reserve(ViewSize.X * ViewSize.Y);
			for (int32 Y = 0; Y < ViewSize.Y; ++Y)
			{
				Capture->Append(Pixels + Y * RowPitchInPixels, ViewSize.X);
			}
		}
		Readback.Unlock();
	}
	return Result;
}
} // namespace VaCuusGlassOpacityGPU

/**
 * A real Slate glass draw over a 1px checker must blend sharp and blurred pixels at the
 * panel's opacity. The same element receives every publish, covering filter replacement,
 * full-opacity release and removal/reappearance at zero. An inverted scene is drawn after
 * each publish without SetPendingBuffer, exercising the persistent entry on an idle frame.
 * NullRHI cannot execute this test's observable and explicitly skips it.
 *
 * Restore-the-bug (2026-11-13, Linux, Vulkan): omitting MainGlassPS's GlassOpacity
 * multiplier gives eight failed blend assertions, on both published and idle draws at
 * fractional opacity. Restored, opacity 0.5 reads 0.7490 over white and 0.2471 over black,
 * against the full blur's 0.4980. Zero-opacity cases schedule no glass passes.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusGlassOpacityGPUTest, "VaCuus.Render.Glass.OpacityGPU",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusGlassOpacityGPUTest::RunTest(const FString& Parameters)
{
	using namespace VaCuusGlassOpacityGPU;
	if (GUsingNullRHI)
	{
		UE_LOG(LogVaCuus, Display, TEXT("VaCuus.Render.Glass.OpacityGPU: SKIPPED under NullRHI (no draw, no readback)"));
		return true;
	}

	FVaCuusRecordingRenderInterface Recorder;
	const Rml::CompiledFilterHandle Blur = Recorder.CompileFilter("blur", Rml::Dictionary{{"sigma", Rml::Variant(12.0f)}});
	Rml::CompiledFilterHandle PreviousOpacity = 0;
	TArray<TUniquePtr<FVaCuusCommandBuffer>> Buffers;
	for (int32 Index = 0; Index < NumCases; ++Index)
	{
		Buffers.Add(RecordFrame(Recorder, Blur, PreviousOpacity, Index));
		if (!TestNotNull(TEXT("Each opacity change publishes a frame"), Buffers.Last().Get()))
		{
			return false;
		}
	}

	FCaseResult Results[NumCases];
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	FString EvidencePath;
	FParse::Value(FCommandLine::Get(), TEXT("VaCuusGlassEvidence="), EvidencePath);
	TArray<FColor> SharpPixels, BlurredPixels;
#endif
	ENQUEUE_RENDER_COMMAND(VaCuusGlassOpacityGPUCases)
	([&](FRHICommandListImmediate& RHICmdList)
		{
			FVaCuusSlateElement Element;
#if !UE_VERSION_OLDER_THAN(5, 0, 0)
			Element.SetDestRect_RenderThread(FIntRect(FIntPoint::ZeroValue, ViewSize));
#endif
			for (int32 Index = 0; Index < NumCases; ++Index)
			{
				Element.SetPendingBuffer_RenderThread(RHICmdList, MoveTemp(Buffers[Index]));
				const uint64 Before = Element.GetNumGlassFrames_RenderThread();
#if UE_VERSION_OLDER_THAN(5, 0, 0)
				TArray<FColor>* Capture = EvidencePath.IsEmpty() ? nullptr : Index == 0 ? &SharpPixels : Index == 4 ? &BlurredPixels : nullptr;
				Results[Index].Published = DrawAndRead(RHICmdList, Element, false, Capture);
#else
				Results[Index].Published = DrawAndRead(RHICmdList, Element, false);
#endif
				Results[Index].Idle = DrawAndRead(RHICmdList, Element, true);
				Results[Index].GlassFrames = Element.GetNumGlassFrames_RenderThread() - Before;
			}
			Element.ReleaseResources_RenderThread();
		});
	FlushRenderingCommands();

	for (int32 Index = 0; Index < NumCases; ++Index)
	{
		if (!TestTrue(FString::Printf(TEXT("Case %d: both readbacks completed"), Index),
			Results[Index].Published.bRead && Results[Index].Idle.bRead))
		{
			return false;
		}
	}

	// The full-opacity readback calibrates the blur's truncation/quantization loss. It
	// must independently be near the checker's mean, so a missing draw cannot calibrate
	// every expected result back to the untouched scene.
	const float FullBlur = Results[4].Published.Pixel;
	TestTrue(TEXT("Full blur removes the checker detail"), FullBlur > 0.45f && FullBlur < 0.55f);
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	if (!EvidencePath.IsEmpty())
	{
		TArray<FColor> Comparison;
		Comparison.Reserve(2 * ViewSize.X * ViewSize.Y);
		for (int32 Y = 0; Y < ViewSize.Y; ++Y)
		{
			Comparison.Append(SharpPixels.GetData() + Y * ViewSize.X, ViewSize.X);
			Comparison.Append(BlurredPixels.GetData() + Y * ViewSize.X, ViewSize.X);
		}
		TArray<uint8> Png;
		FImageUtils::CompressImageArray(2 * ViewSize.X, ViewSize.Y, Comparison, Png);
		TestTrue(TEXT("The sharp and blurred scene capture was saved"), FFileHelper::SaveArrayToFile(Png, *EvidencePath));
	}
#endif
	for (int32 Index = 0; Index < NumCases; ++Index)
	{
		const float Opacity = Opacities[Index];
		const float ExpectedPublished = 1.0f - Opacity + Opacity * FullBlur;
		const float ExpectedIdle = Opacity * FullBlur;
		const FCaseResult& Result = Results[Index];
		AddInfo(FString::Printf(TEXT("Case %d, opacity %.2f: published %.4f (expected %.4f), idle %.4f (expected %.4f)"),
			Index, Opacity, Result.Published.Pixel, ExpectedPublished, Result.Idle.Pixel, ExpectedIdle));

		// Three unorm steps cover blur-target and output quantization. Omitting opacity
		// differs by at least 0.125 at the fractional values in this fixture.
		TestTrue(FString::Printf(TEXT("Case %d: published draw blends at panel opacity"), Index),
			FMath::Abs(Result.Published.Pixel - ExpectedPublished) < 0.012f);
		TestTrue(FString::Printf(TEXT("Case %d: idle draw keeps opacity over the changed scene"), Index),
			FMath::Abs(Result.Idle.Pixel - ExpectedIdle) < 0.012f);
		TestEqual(FString::Printf(TEXT("Case %d: only visible glass schedules passes"), Index),
			Result.GlassFrames, Opacity > 0.0f ? uint64(2) : uint64(0));
	}
	return true;
}

#if UE_VERSION_OLDER_THAN(5, 0, 0)
namespace VaCuusGlassOpacityGPU
{
static void RecordQuad(FVaCuusRecordingRenderInterface& Recorder, const FIntRect& Rect, const Rml::ColourbPremultiplied& Colour)
{
	Rml::Vertex Vertices[] = {
		{Rml::Vector2f(Rect.Min.X, Rect.Min.Y), Colour, {}},
		{Rml::Vector2f(Rect.Max.X, Rect.Min.Y), Colour, {}},
		{Rml::Vector2f(Rect.Max.X, Rect.Max.Y), Colour, {}},
		{Rml::Vector2f(Rect.Min.X, Rect.Max.Y), Colour, {}},
	};
	const int Indices[] = {0, 1, 2, 0, 2, 3};
	const Rml::CompiledGeometryHandle Handle = Recorder.CompileGeometry(
		Rml::Span<const Rml::Vertex>(Vertices, UE_ARRAY_COUNT(Vertices)),
		Rml::Span<const int>(Indices, UE_ARRAY_COUNT(Indices)));
	Recorder.RenderGeometry(Handle, Rml::Vector2f(), 0);
	Recorder.ReleaseGeometry(Handle);
}

static float DrawOpaqueMidgray(FRHICommandListImmediate& RHICmdList, FVaCuusSlateElement& Element,
	EPixelFormat Format, ETextureCreateFlags Flags)
{
	const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("VaCuusLegacyCompositeGamma"), ViewSize, Format)
		.SetFlags(TexCreate_RenderTargetable | TexCreate_ShaderResource | Flags)
		.SetClearValue(FClearValueBinding::Black)
		.SetInitialState(ERHIAccess::RTV);
	FTextureRHIRef Target = VaCuusRHI::CreateTexture(RHICmdList, Desc);
	FTexture2DRHIRef Output = Target->GetTexture2D();
	RHICmdList.BeginRenderPass(FRHIRenderPassInfo(Output, ERenderTargetActions::Clear_Store), TEXT("VaCuusLegacyCompositeGammaClear"));
	RHICmdList.EndRenderPass();

	FVaCuusLegacyDrawContext Context;
	Context.DestRect = FIntRect(FIntPoint::ZeroValue, ViewSize);
	Element.DrawRenderThread(RHICmdList, &Output, Context);

	FRHIGPUTextureReadback Readback(TEXT("VaCuusLegacyCompositeGammaReadback"));
	Readback.EnqueueCopy(RHICmdList, Target);
	VaCuusRHI::WaitForGPU(RHICmdList);
	int32 RowPitchInPixels = 0;
	if (const void* Data = VaCuusRHI::LockTextureReadback(RHICmdList, Readback, RowPitchInPixels))
	{
		const int32 Index = (ViewSize.Y / 2) * RowPitchInPixels + ViewSize.X / 2;
		const float Green = Format == PF_FloatRGBA
			? static_cast<const FFloat16Color*>(Data)[Index].G.GetFloat()
			: static_cast<const FColor*>(Data)[Index].G / 255.0f;
		Readback.Unlock();
		return Green;
	}
	return -1.0f;
}
} // namespace VaCuusGlassOpacityGPU

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusLegacyGlassTargetsTest, "VaCuus.Render.Glass.LegacyTargetsGPU",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusLegacyGlassTargetsTest::RunTest(const FString& Parameters)
{
	using namespace VaCuusGlassOpacityGPU;
	if (GUsingNullRHI || !GDynamicRHI || FCString::Strcmp(GDynamicRHI->GetName(), TEXT("D3D11")) != 0)
	{
		AddInfo(TEXT("SKIPPED: the raw-copy and sRGB attachment fixtures exercise D3D11"));
		return true;
	}

	FVaCuusRecordingRenderInterface Recorder;
	const Rml::CompiledFilterHandle Blur = Recorder.CompileFilter("blur", Rml::Dictionary{{"sigma", Rml::Variant(12.0f)}});
	Rml::CompiledFilterHandle PreviousOpacity = 0;
	TUniquePtr<FVaCuusCommandBuffer> BlurFrame = RecordFrame(Recorder, Blur, PreviousOpacity, 4);

	Recorder.BeginFrame(ViewSize);
	const Rml::LayerHandle Layer = Recorder.PushLayer();
	Recorder.CompositeLayers(Rml::LayerHandle(0), Layer, Rml::BlendMode::Blend,
		Rml::Span<const Rml::CompiledFilterHandle>(&Blur, 1));
	Recorder.CompositeLayers(Layer, Rml::LayerHandle(0), Rml::BlendMode::Blend, {});
	Recorder.PopLayer();
	RecordQuad(Recorder, FIntRect(0, 0, 32, 16), Rml::ColourbPremultiplied(255, 0, 0, 255));
	RecordQuad(Recorder, FIntRect(32, 0, 64, 16), Rml::ColourbPremultiplied(0, 255, 0, 255));
	Recorder.ReleaseFilter(Blur);
	TUniquePtr<FVaCuusCommandBuffer> InsetFrame = Recorder.EndFrameAndPublish();

	Recorder.BeginFrame(ViewSize);
	RecordQuad(Recorder, FIntRect(FIntPoint::ZeroValue, ViewSize), Rml::ColourbPremultiplied(128, 128, 128, 255));
	TUniquePtr<FVaCuusCommandBuffer> GammaFrame = Recorder.EndFrameAndPublish();

	FFrameResult NoSRV, Inset;
	TArray<FColor> InsetPixels, FadedPixels;
	uint64 ArrayGlassFrames = 0;
	uint64 HDRGlassFrames = 0;
	float SRGBMidgray = -1.0f;
	float FloatMidgray = -1.0f;
	ENQUEUE_RENDER_COMMAND(VaCuusLegacyGlassTargetsGPU)
	([&](FRHICommandListImmediate& RHICmdList)
		{
			FVaCuusSlateElement Element;
			Element.SetPendingBuffer_RenderThread(RHICmdList, MoveTemp(BlurFrame));
			// Both flags are explicit: DisableSRVCreation wins even when ShaderResource
			// is also set in the original flags, before the graph can add it.
			NoSRV = DrawAndRead(RHICmdList, Element, false, nullptr, nullptr, TexCreate_DisableSRVCreation);

			FVaCuusLegacyDrawContext Context;
			Context.DestRect = FIntRect(FIntPoint::ZeroValue, ViewSize);
			Context.SceneViewRect = Context.DestRect;
			FRHIResourceCreateInfo ArrayInfo;
			FTexture2DArrayRHIRef Array = RHICreateTexture2DArray(ViewSize.X, ViewSize.Y, 2, PF_B8G8R8A8, 1, 1,
				TexCreate_RenderTargetable | TexCreate_ShaderResource, ArrayInfo);
			// Stock OculusHMD::GetRenderTargetTexture hands Slate its array in the 2D ref.
			FTexture2DRHIRef ArrayWindow = static_cast<FRHITexture2D*>(static_cast<void*>(Array.GetReference()));
			uint64 Before = Element.GetNumGlassFrames_RenderThread();
			Element.DrawRenderThread(RHICmdList, &ArrayWindow, Context);
			ArrayGlassFrames = Element.GetNumGlassFrames_RenderThread() - Before;

			Context.bOutputIsHDRDisplay = true;
			Before = Element.GetNumGlassFrames_RenderThread();
			DrawAndRead(RHICmdList, Element, false, nullptr, &Context);
			HDRGlassFrames = Element.GetNumGlassFrames_RenderThread() - Before;

			Element.SetPendingBuffer_RenderThread(RHICmdList, MoveTemp(InsetFrame));
			Context.bOutputIsHDRDisplay = false;
			Context.DestRect = FIntRect(-32, 8, 32, 72);
			Context.SceneViewRect = FIntRect(8, 16, 28, 44);
			Context.ClipRect = FIntRect(0, 12, 32, 56);
			Inset = DrawAndRead(RHICmdList, Element, false, &InsetPixels, &Context);

			Context.Opacity = 0.5f;
			Context.SceneViewRect.Reset();
			DrawAndRead(RHICmdList, Element, false, &FadedPixels, &Context);

			Element.SetPendingBuffer_RenderThread(RHICmdList, MoveTemp(GammaFrame));
			SRGBMidgray = DrawOpaqueMidgray(RHICmdList, Element, PF_B8G8R8A8, TexCreate_SRGB);
			FloatMidgray = DrawOpaqueMidgray(RHICmdList, Element, PF_FloatRGBA, TexCreate_None);
			Element.ReleaseResources_RenderThread();
		});
	FlushRenderingCommands();

	TestTrue(TEXT("A D3D11 target without an SRV still blurs through a raw copy"),
		NoSRV.bRead && NoSRV.Pixel > 0.45f && NoSRV.Pixel < 0.55f);
	TestEqual(TEXT("A multiview array schedules no glass passes"), ArrayGlassFrames, uint64(0));
	TestEqual(TEXT("An HDR window schedules no glass passes"), HDRGlassFrames, uint64(0));

	if (TestTrue(TEXT("The partially offscreen widget readback completed"), Inset.bRead))
	{
		auto PixelAt = [&InsetPixels](int32 X, int32 Y) { return InsetPixels[Y * ViewSize.X + X]; };
		TestEqual(TEXT("Output clipping preserves the visible half of the source image"), PixelAt(4, 14), FColor::Green);
		TestEqual(TEXT("The paint clip leaves the row above it untouched"), PixelAt(4, 10), FColor::White);
		const uint8 Filtered = PixelAt(12, 32).G;
		TestTrue(TEXT("Glass still blurs inside the inset scene"), Filtered > 114 && Filtered < 141);
		TestEqual(TEXT("Glass leaves the adjacent editor pixels untouched"), PixelAt(4, 32), FColor::White);
	}
	if (TestEqual(TEXT("The clipped-and-faded output was read back"), FadedPixels.Num(), ViewSize.X * ViewSize.Y))
	{
		const FColor Faded = FadedPixels[14 * ViewSize.X + 4];
		TestTrue(TEXT("Inherited opacity scales premultiplied UI and alpha together"),
			Faded.G == 255 && Faded.R >= 126 && Faded.R <= 129 && Faded.B >= 126 && Faded.B <= 129);
		TestEqual(TEXT("The inherited clip still prevents drawing outside its edge"),
			FadedPixels[10 * ViewSize.X + 4], FColor::White);
	}
	TestTrue(FString::Printf(TEXT("sRGB attachment stores midgray once (read %.4f)"), SRGBMidgray),
		FMath::IsNearlyEqual(SRGBMidgray, 128.0f / 255.0f, 0.012f));
	TestTrue(FString::Printf(TEXT("Display-gamma editor float attachment preserves midgray (read %.4f)"), FloatMidgray),
		FMath::IsNearlyEqual(FloatMidgray, 128.0f / 255.0f, 0.012f));
	return true;
}
#endif // UE 4.27

#endif // WITH_DEV_AUTOMATION_TESTS
