// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

#include "VaCuusWorldTonemap.h"

#include "VaCuusUIShaders.h"
#include "VaCuusWorldSink.h"

#include "CommonRenderResources.h"
#include "GlobalShader.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ScopeLock.h"
#include "PipelineStateCache.h"
#if UE_VERSION_OLDER_THAN(5, 0, 0)
// UE 4.27 keeps the post-process inputs in the renderer's private headers.
#include "PostProcess/PostProcessMaterial.h"
#include "VaCuusLegacyRHICompat.h"
#else
#include "PostProcess/PostProcessMaterialInputs.h"
#endif
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "StereoRendering.h"
#include "ShaderParameterStruct.h"

class FVaCuusPanelVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVaCuusPanelVS);
	SHADER_USE_PARAMETER_STRUCT(FVaCuusPanelVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FVector4f, ClipOrigin)
		SHADER_PARAMETER(FVector4f, ClipAcross)
		SHADER_PARAMETER(FVector4f, ClipDown)
	END_SHADER_PARAMETER_STRUCT()

#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// Same platforms as the pixel shader. The define keeps MainPS, which reads View, out of this stage:
	// 4.27 declares View only for shaders whose parameters reference it.
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("VACUUS_LEGACY_VIEW_RECT"), 1);
	}
#endif
};

class FVaCuusPanelPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVaCuusPanelPS);
	SHADER_USE_PARAMETER_STRUCT(FVaCuusPanelPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PanelTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PanelSceneDepth)
		SHADER_PARAMETER_SAMPLER(SamplerState, PanelSampler)
		SHADER_PARAMETER(FVector4f, OutputMinAndInvSize)
		SHADER_PARAMETER(uint32, DecodeToLinear)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// Only the deferred post chain composites panels; 4.27's view uniform has no ViewRectMinAndSize.
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("VACUUS_LEGACY_VIEW_RECT"), 1);
	}
#endif
};

IMPLEMENT_GLOBAL_SHADER(FVaCuusPanelVS, "/Plugin/VaCuus/Private/VaCuusWorldPanel.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FVaCuusPanelPS, "/Plugin/VaCuus/Private/VaCuusWorldPanel.usf", "MainPS", SF_Pixel);

FVaCuusPanelQuad FVaCuusPanelQuad::Project(const FMatrix& LocalToClip, FIntPoint Size, FVector2D Pivot)
{
	// Preserve W through rasterization for near-plane clipping and perspective
	// interpolation. Local -Y is screen right and -Z is down on the panel.
	return {
		FVector4f(LocalToClip.TransformFVector4(FVector4(0, Size.X * Pivot.X, Size.Y * Pivot.Y, 1))),
		FVector4f(LocalToClip.TransformFVector4(FVector4(0, -Size.X, 0, 0))),
		FVector4f(LocalToClip.TransformFVector4(FVector4(0, 0, -Size.Y, 0)))
	};
}

namespace VaCuusPanelPrivate
{
static void AddPanel(FRDGBuilder& Graph, const FScreenPassTexture& Output, FRDGTextureRef Depth, FRDGTextureRef Texture,
	const FVaCuusPanelQuad& Quad, const TUniformBufferRef<FViewUniformShaderParameters>& ViewUB)
{
	const FIntRect Rect = Output.ViewRect;
	FVaCuusPanelPS::FParameters* Params = Graph.AllocParameters<FVaCuusPanelPS::FParameters>();
	Params->View = ViewUB;
	Params->PanelTexture = Texture;
	Params->PanelSceneDepth = Depth;
	Params->PanelSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Params->OutputMinAndInvSize = FVector4f(Rect.Min.X, Rect.Min.Y, 1.0f / Rect.Width(), 1.0f / Rect.Height());
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	Params->DecodeToLinear = VaCuusCompositeWantsLinearOutput(Output.Texture->Desc.Format) ||
		EnumHasAnyFlags(Output.Texture->Desc.Flags, TexCreate_SRGB);
#else
	Params->DecodeToLinear = VaCuusCompositeWantsLinearOutput(Output.Texture->Desc.Format) ||
		EnumHasAnyFlags(Output.Texture->Desc.Flags, ETextureCreateFlags::SRGB);
#endif
	Params->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ELoad);

	Graph.AddPass(RDG_EVENT_NAME("VaCuusWorldAfterTonemap"), Params, ERDGPassFlags::Raster,
		[Params, Quad, Rect](FRHICommandList& Cmd)
		{
			FGlobalShaderMap* Map = GetGlobalShaderMap(GMaxRHIFeatureLevel);
			TShaderMapRef<FVaCuusPanelVS> VS(Map);
			TShaderMapRef<FVaCuusPanelPS> PS(Map);
			FGraphicsPipelineStateInitializer Pipeline;
			Cmd.ApplyCachedRenderTargets(Pipeline);
			Pipeline.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
				BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
			Pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			Pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			Pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			Pipeline.BoundShaderState.VertexShaderRHI = VS.GetVertexShader();
			Pipeline.BoundShaderState.PixelShaderRHI = PS.GetPixelShader();
			Pipeline.PrimitiveType = PT_TriangleStrip;
#if UE_VERSION_OLDER_THAN(5, 0, 0)
			// 4.27: no stencil argument (this pass leaves the stencil alone) and unbatched parameters.
			SetGraphicsPipelineState(Cmd, Pipeline);
#else
			SetGraphicsPipelineState(Cmd, Pipeline, 0);
#endif
			Cmd.SetViewport(float(Rect.Min.X), float(Rect.Min.Y), 0, float(Rect.Max.X), float(Rect.Max.Y), 1);

			FVaCuusPanelVS::FParameters Transform;
			Transform.ClipOrigin = Quad.Origin;
			Transform.ClipAcross = Quad.Across;
			Transform.ClipDown = Quad.Down;
#if UE_VERSION_OLDER_THAN(5, 0, 0)
			SetShaderParameters(Cmd, VS, VS.GetVertexShader(), Transform);
			SetShaderParameters(Cmd, PS, PS.GetPixelShader(), *Params);
#else
			FRHIBatchedShaderParameters& VSBatch = Cmd.GetScratchShaderParameters();
			SetShaderParameters(VSBatch, VS, Transform);
			Cmd.SetBatchedShaderParameters(VS.GetVertexShader(), VSBatch);
			FRHIBatchedShaderParameters& PSBatch = Cmd.GetScratchShaderParameters();
			SetShaderParameters(PSBatch, PS, *Params);
			Cmd.SetBatchedShaderParameters(PS.GetPixelShader(), PSBatch);
#endif
			Cmd.DrawPrimitive(0, 2, 1);
		});
}

static bool HasTonemapPass(const FSceneView& View)
{
	// The renderer only subscribes extensions on the post-processing branch
	// (PostProcessing.cpp:280-296, :845-875). Keep the ordinary mesh elsewhere.
	if (!View.Family || !View.bIsGameView || View.bIsSceneCapture || View.bIsReflectionCapture ||
		View.bIsPlanarReflection || View.GetFeatureLevel() < ERHIFeatureLevel::SM5 || IStereoRendering::IsStereoEyeView(View))
	{
		return false;
	}
	const FEngineShowFlags& Flags = View.Family->EngineShowFlags;
	return Flags.PostProcessing && Flags.Tonemapper && !Flags.ShaderComplexity && !Flags.VisualizeMotionBlur &&
		!Flags.VisualizeDistanceFieldAO && !Flags.VisualizeShadingModels &&
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		// 4.27 has no empty-space-skipping visualization, and its post-processing branch also skips
		// the two distance field visualizers (PostProcessing.cpp:115-128).
		!Flags.VisualizeVolumetricCloudConservativeDensity && !Flags.VisualizeMeshDistanceFields &&
		!Flags.VisualizeGlobalDistanceField;
#else
		!Flags.VisualizeVolumetricCloudConservativeDensity && !Flags.VisualizeVolumetricCloudEmptySpaceSkipping;
#endif
}

#if UE_VERSION_OLDER_THAN(5, 0, 0)
/**
 * UE 4.27 has no ReturnUntouchedSceneColorForPostProcessing. When this callback is the last pass,
 * the renderer hands it the final target in OverrideOutput: copy the scene colour there, with
 * format conversion, and blend into it. Otherwise blend into the scene colour itself.
 */
static FScreenPassTexture UntouchedSceneColor(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
	const FScreenPassTexture SceneColor = Inputs.GetInput(EPostProcessMaterialInput::SceneColor);
	if (!Inputs.OverrideOutput.IsValid())
	{
		return SceneColor;
	}
	// The renderer runs after-pass callbacks with its FViewInfo (PostProcessing.cpp:391-407), which
	// derives from FSceneView alone; the cast only names the type the exported helper takes.
	AddDrawTexturePass(Graph, static_cast<const FViewInfo&>(View), SceneColor, Inputs.OverrideOutput);
	return FScreenPassTexture(Inputs.OverrideOutput);
}
#endif
} // namespace VaCuusPanelPrivate

TSharedRef<FVaCuusWorldTonemap, ESPMode::ThreadSafe> FVaCuusWorldTonemap::Acquire_GameThread()
{
	check(IsInGameThread());
	// The view family and proxies retain the extension while rendering. With
	// no opted-in components the engine can let its weak registration expire.
	static TWeakPtr<FVaCuusWorldTonemap, ESPMode::ThreadSafe> Weak;
	TSharedPtr<FVaCuusWorldTonemap, ESPMode::ThreadSafe> Extension = Weak.Pin();
	if (!Extension)
	{
		Extension = FSceneViewExtensions::NewExtension<FVaCuusWorldTonemap>();
		Weak = Extension;
	}
	return Extension.ToSharedRef();
}

bool FVaCuusWorldTonemap::Collect(const FSceneView& View, const FMatrix& LocalToWorld, FIntPoint Size,
	FVector2D Pivot, bool bTwoSided, const TSharedPtr<FVaCuusWorldSink, ESPMode::ThreadSafe>& Sink)
{
	check(IsInParallelRenderingThread());
	// Registration can follow the collection of this frame's view extensions.
	// Keep the material draw until the current family actually has our hook.
	if (!Sink || !VaCuusPanelPrivate::HasTonemapPass(View) ||
		!View.Family->ViewExtensions.ContainsByPredicate([this](const auto& Entry) { return &Entry.Get() == this; }))
	{
		return false;
	}
	const FVector Origin = LocalToWorld.GetOrigin();
	const FVector EyeVector = View.ViewMatrices.GetViewOrigin() - Origin;
	const FVector Facing = View.IsPerspectiveProjection() ? EyeVector : -View.GetViewDirection();
	if (!bTwoSided && FVector::DotProduct(LocalToWorld.GetScaledAxis(EAxis::X), Facing) <= 0.0)
	{
		return true;
	}

#if UE_VERSION_OLDER_THAN(5, 8, 0)
	const FMatrix LocalToClip = LocalToWorld * View.ViewMatrices.GetViewMatrix() * View.ViewMatrices.GetProjectionNoAAMatrix();
#else
	const FMatrix LocalToClip = LocalToWorld * View.ViewMatrices.GetWorldToView() * View.ViewMatrices.GetViewToClipNoAA();
#endif
	const FPanel Panel{Sink, FVaCuusPanelQuad::Project(LocalToClip, Size, Pivot), EyeVector.SizeSquared()};
	FScopeLock Guard(&Lock);
	FViewPanels& Batch = Visible.FindOrAdd(&View);
	Batch.Family = View.Family;
	Batch.Panels.Add(Panel);
	return true;
}

#if UE_VERSION_OLDER_THAN(5, 0, 0)
void FVaCuusWorldTonemap::SortFarToNear(TArray<FPanel>& Panels)
{
	Panels.Sort([](const FPanel& A, const FPanel& B) { return A.DistanceSquared > B.DistanceSquared; });
}

void FVaCuusWorldTonemap::SubscribeToPostProcessingPass(EPostProcessingPass Pass,
	FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	if (Pass != EPostProcessingPass::Tonemap || !bIsPassEnabled)
	{
		return;
	}
	check(IsInRenderingThread());
	{
		// The scene proxies collected this family's views before post processing starts. With
		// nothing collected there is no callback, so the chain stays exactly as without VaCuus.
		FScopeLock Guard(&Lock);
		if (Visible.Num() == 0)
		{
			return;
		}
	}
	// 4.27 names no view here: the callback takes the panels of the view it runs for. The view
	// family holds this extension until its rendering ends, so the callback may use it.
	InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateLambda(
		[this](FRDGBuilder& Graph, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
		{
			const FScreenPassTexture Output = VaCuusPanelPrivate::UntouchedSceneColor(Graph, View, Inputs);
			FViewPanels Batch;
			{
				FScopeLock Guard(&Lock);
				if (!Visible.RemoveAndCopyValue(&View, Batch))
				{
					return Output;
				}
			}
			SortFarToNear(Batch.Panels);
			const auto Scene = Inputs.SceneTextures.SceneTextures;
			FRDGTextureRef Depth = Scene ? Scene->GetParameters().GetContents()->SceneDepthTexture : nullptr;
			if (!Depth || Depth->Desc.NumSamples != 1 || !View.ViewUniformBuffer.IsValid() ||
				!Output.IsValid() || Output.ViewRect.IsEmpty())
			{
				return Output;
			}
			for (const FPanel& Panel : Batch.Panels)
			{
				if (FRHITexture* Target = Panel.Sink->GetDestination_RenderThread())
				{
					FRDGTextureRef Texture = Graph.RegisterExternalTexture(CreateRenderTarget(Target, TEXT("VaCuusWorldPanel")));
					VaCuusPanelPrivate::AddPanel(Graph, Output, Depth, Texture, Panel.Quad, View.ViewUniformBuffer);
				}
			}
			return Output;
		}));
}
#else
void FVaCuusWorldTonemap::SubscribeToPostProcessingPass(EPostProcessingPass Pass, const FSceneView& InView,
	FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	if (Pass != EPostProcessingPass::Tonemap || !bIsPassEnabled)
	{
		return;
	}
	check(IsInRenderingThread());
	FViewPanels Batch;
	{
		FScopeLock Guard(&Lock);
		if (!Visible.RemoveAndCopyValue(&InView, Batch))
		{
			return;
		}
	}
	Batch.Panels.Sort([](const FPanel& A, const FPanel& B) { return A.DistanceSquared > B.DistanceSquared; });
	InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateLambda(
		[Panels = MoveTemp(Batch.Panels)](FRDGBuilder& Graph, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
		{
			// This handles the last-pass override and any required format conversion
			// (PostProcessMaterial.cpp:1513-1528). Blend only into that returned target.
			const FScreenPassTexture Output = Inputs.ReturnUntouchedSceneColorForPostProcessing(Graph);
			const auto Scene = Inputs.SceneTextures.SceneTextures;
			FRDGTextureRef Depth = Scene ? Scene->GetContents()->SceneDepthTexture : nullptr;
			if (!Depth || Depth->Desc.NumSamples != 1 || !View.ViewUniformBuffer.IsValid() ||
				!Output.IsValid() || Output.ViewRect.IsEmpty())
			{
				return Output;
			}
			for (const FPanel& Panel : Panels)
			{
				if (FRHITexture* Target = Panel.Sink->GetDestination_RenderThread())
				{
					FRDGTextureRef Texture = RegisterExternalTexture(Graph, Target, TEXT("VaCuusWorldPanel"));
					VaCuusPanelPrivate::AddPanel(Graph, Output, Depth, Texture, Panel.Quad, View.ViewUniformBuffer);
				}
			}
			return Output;
		}));
}
#endif

#if UE_VERSION_OLDER_THAN(5, 0, 0)
void FVaCuusWorldTonemap::PostRenderViewFamily_RenderThread(FRHICommandListImmediate&, FSceneViewFamily& Family)
#else
void FVaCuusWorldTonemap::PostRenderViewFamily_RenderThread(FRDGBuilder&, FSceneViewFamily& Family)
#endif
{
	check(IsInRenderingThread());
	// A suppressed post chain has no subscription callback. Discard its
	// references before the view pointers can be recycled.
	FScopeLock Guard(&Lock);
	for (auto It = Visible.CreateIterator(); It; ++It)
	{
		if (It.Value().Family == &Family)
		{
			It.RemoveCurrent();
		}
	}
}
