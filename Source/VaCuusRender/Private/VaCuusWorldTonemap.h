// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"
#include "SceneView.h"
#include "SceneViewExtension.h"

class FVaCuusWorldSink;

/** The same quad as the material path, in homogeneous clip coordinates. */
struct FVaCuusPanelQuad
{
	FVector4f Origin;
	FVector4f Across;
	FVector4f Down;

	static FVaCuusPanelQuad Project(const FMatrix& LocalToClip, FIntPoint Size, FVector2D Pivot);
};

/**
 * The scene proxy submits only the views in which its quad was visible.
 * Mesh gathering can be parallel, so only value snapshots cross into the
 * render-thread post process callback.
 */
class FVaCuusWorldTonemap final : public FSceneViewExtensionBase
{
public:
	explicit FVaCuusWorldTonemap(const FAutoRegister& AutoRegister) : FSceneViewExtensionBase(AutoRegister) {}
	static TSharedRef<FVaCuusWorldTonemap, ESPMode::ThreadSafe> Acquire_GameThread();

	bool Collect(const FSceneView& View, const FMatrix& LocalToWorld, FIntPoint Size, FVector2D Pivot,
		bool bTwoSided, const TSharedPtr<FVaCuusWorldSink, ESPMode::ThreadSafe>& Sink);

#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// UE 4.27 subscribes without the view, and passes the immediate command list after rendering.
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass Pass,
		FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;
	virtual void PostRenderViewFamily_RenderThread(FRHICommandListImmediate& RHICmdList, FSceneViewFamily& Family) override;
	// Pure on 4.27, empty defaults on UE5.
	virtual void SetupViewFamily(FSceneViewFamily&) override {}
	virtual void SetupView(FSceneViewFamily&, FSceneView&) override {}
	virtual void BeginRenderViewFamily(FSceneViewFamily&) override {}
	virtual void PreRenderViewFamily_RenderThread(FRHICommandListImmediate&, FSceneViewFamily&) override {}
	virtual void PreRenderView_RenderThread(FRHICommandListImmediate&, FSceneView&) override {}
#else
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass Pass, const FSceneView& InView,
		FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;
	virtual void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& Family) override;
#endif

private:
	struct FPanel
	{
		TSharedPtr<FVaCuusWorldSink, ESPMode::ThreadSafe> Sink;
		FVaCuusPanelQuad Quad;
		double DistanceSquared;
	};

	FCriticalSection Lock;
	struct FViewPanels
	{
		const FSceneViewFamily* Family = nullptr;
		TArray<FPanel> Panels;
	};
	TMap<const FSceneView*, FViewPanels> Visible;
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	/** Far to near. On 4.27 the callback sorts, and MSVC cannot deduce a predicate declared inside it. */
	static void SortFarToNear(TArray<FPanel>& Panels);
#endif
};
