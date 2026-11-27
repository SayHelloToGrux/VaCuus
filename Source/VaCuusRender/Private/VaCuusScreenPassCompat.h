// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "Misc/EngineVersionComparison.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
#include "CommonRenderResources.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RenderGraphUtils.h"
#include "RenderTargetPool.h"
#include "RHIStaticStates.h"
#include "ShaderParameterStruct.h"
#include "VaCuusLegacyRHICompat.h"

// The 4.27 renderer's private screen-pass helper requires a renderer FViewInfo.
// Slate's custom drawer has only the window texture and the rectangle to draw.
class FVaCuusLegacyScreenVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVaCuusLegacyScreenVS);
	SHADER_USE_PARAMETER_STRUCT(FVaCuusLegacyScreenVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FVector4, ScreenRectUVScaleBias)
	END_SHADER_PARAMETER_STRUCT()
};

namespace VaCuusScreenPass
{
inline FRDGTextureRef RegisterExternalTexture(FRDGBuilder& GraphBuilder, FRHITexture* Texture, const TCHAR* Name)
{
	return GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Texture, Name));
}

struct FScreenPassViewInfo {};
using FScreenPassVS = FVaCuusLegacyScreenVS;

struct FScreenPassTextureViewport
{
	FScreenPassTextureViewport(FRDGTextureRef Texture, FIntRect InRect)
		: Extent(Texture->Desc.Extent), Rect(InRect) {}

	explicit FScreenPassTextureViewport(FRDGTextureRef Texture)
		: FScreenPassTextureViewport(Texture, FIntRect(FIntPoint::ZeroValue, Texture->Desc.Extent)) {}

	FIntPoint Extent;
	FIntRect Rect;
};

struct FScreenPassTextureViewportParameters
{
	FVector2D ExtentInverse;
	FVector2D UVViewportBilinearMin;
	FVector2D UVViewportBilinearMax;
};

inline FScreenPassTextureViewportParameters GetScreenPassTextureViewportParameters(const FScreenPassTextureViewport& View)
{
	const FVector2D Inv(1.0f / View.Extent.X, 1.0f / View.Extent.Y);
	return {Inv, (FVector2D(View.Rect.Min) + FVector2D(0.5f, 0.5f)) * Inv,
		(FVector2D(View.Rect.Max) - FVector2D(0.5f, 0.5f)) * Inv};
}

template <typename TPixelShader>
void AddDrawScreenPass(FRDGBuilder& GraphBuilder, FRDGEventName&& Name, FScreenPassViewInfo,
	const FScreenPassTextureViewport& Output, const FScreenPassTextureViewport& Input,
	const TShaderMapRef<FScreenPassVS>& VertexShader, const TShaderMapRef<TPixelShader>& PixelShader,
	FRHIBlendState* BlendState, typename TPixelShader::FParameters* Parameters,
	const TOptional<FIntRect>& OutputClipRect = {})
{
	FIntRect DrawRect = Output.Rect;
	DrawRect.Clip(FIntRect(FIntPoint::ZeroValue, Output.Extent));
	if (OutputClipRect.IsSet())
	{
		DrawRect.Clip(OutputClipRect.GetValue());
	}
	if (DrawRect.Area() <= 0)
	{
		return;
	}

	// Keep the original input-to-output mapping when only part of the output is visible.
	const FVector2D InputStep(float(Input.Rect.Width()) / Output.Rect.Width(), float(Input.Rect.Height()) / Output.Rect.Height());
	const FVector2D InputInvExtent(1.0f / Input.Extent.X, 1.0f / Input.Extent.Y);
	const FVector2D UVScale = FVector2D(DrawRect.Size()) * InputStep * InputInvExtent;
	const FVector2D UVBias = (FVector2D(Input.Rect.Min) + FVector2D(DrawRect.Min - Output.Rect.Min) * InputStep) * InputInvExtent;

	ClearUnusedGraphResources(PixelShader, Parameters);
	FScreenPassVS::FParameters VSParameters;
	VSParameters.ScreenRectUVScaleBias = FVector4(UVScale.X, UVScale.Y, UVBias.X, UVBias.Y);

	GraphBuilder.AddPass(Forward<FRDGEventName>(Name), Parameters, ERDGPassFlags::Raster,
		[DrawRect, VertexShader, PixelShader, BlendState, Parameters, VSParameters](FRHICommandListImmediate& RHICmdList)
		{
			RHICmdList.SetViewport(DrawRect.Min.X, DrawRect.Min.Y, 0.0f, DrawRect.Max.X, DrawRect.Max.Y, 1.0f);
			FGraphicsPipelineStateInitializer Pipeline;
			RHICmdList.ApplyCachedRenderTargets(Pipeline);
			Pipeline.BlendState = BlendState;
			Pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			Pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			Pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			Pipeline.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			Pipeline.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			Pipeline.PrimitiveType = PT_TriangleList;
			SetGraphicsPipelineState(RHICmdList, Pipeline);
			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), VSParameters);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Parameters);
			RHICmdList.DrawPrimitive(0, 1, 1);
		});
}

template <typename TPixelShader>
void AddDrawScreenPass(FRDGBuilder& GraphBuilder, FRDGEventName&& Name, FScreenPassViewInfo View,
	const FScreenPassTextureViewport& Output, const FScreenPassTextureViewport& Input,
	const TShaderMapRef<FScreenPassVS>& VertexShader, const TShaderMapRef<TPixelShader>& PixelShader,
	typename TPixelShader::FParameters* Parameters)
{
	AddDrawScreenPass(GraphBuilder, Forward<FRDGEventName>(Name), View, Output, Input, VertexShader,
		PixelShader, TStaticBlendState<>::GetRHI(), Parameters);
}

} // namespace VaCuusScreenPass
#else
#include "ScreenPass.h"

namespace VaCuusScreenPass
{
using ::AddDrawScreenPass;
using ::FScreenPassTextureViewport;
using ::FScreenPassTextureViewportParameters;
using ::FScreenPassViewInfo;
using ::FScreenPassVS;
using ::GetScreenPassTextureViewportParameters;
using ::RegisterExternalTexture;
} // namespace VaCuusScreenPass
#endif
