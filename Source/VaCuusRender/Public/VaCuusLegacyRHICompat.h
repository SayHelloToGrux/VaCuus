// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHIResources.h"

#if !UE_VERSION_OLDER_THAN(5, 0, 0)
#include "RHIResourceUtils.h"
#endif

/**
 * THE UE 4.27 RHI SEAM for the replay path (docs/ue4.27-port.md).
 *
 * Each helper keeps one signature on both engines. The UE5 branch is the upstream call,
 * unchanged; the UE 4.x branch spells the same operation with 4.27's RHI, which differs in
 * three places the replayer touches:
 *   - textures are created from loose arguments (RHICreateTexture2D + FRHIResourceCreateInfo),
 *     not from an FRHITextureCreateDesc -- so 4.x gets a small builder with the setters the
 *     plugin calls, and CreateTexture() turns it into the 4.27 call;
 *   - vertex and index buffers are distinct types (no FRHIBuffer), created empty and filled
 *     through a lock;
 *   - a texture exposes its format/size/samples through getters, not GetDesc().
 */
#if UE_VERSION_OLDER_THAN(5, 0, 0)
struct FRHITextureCreateDesc
{
	const TCHAR* DebugName = TEXT("VaCuusTexture");
	FIntPoint Extent = FIntPoint::ZeroValue;
	EPixelFormat Format = PF_Unknown;
	ETextureCreateFlags Flags = TexCreate_None;
	FClearValueBinding ClearValue;
	uint8 NumSamples = 1;
	uint8 NumMips = 1;
	ERHIAccess InitialState = ERHIAccess::Unknown;

	static FRHITextureCreateDesc Create2D(const TCHAR* InDebugName, FIntPoint InExtent, EPixelFormat InFormat)
	{
		FRHITextureCreateDesc Desc;
		Desc.DebugName = InDebugName;
		Desc.Extent = InExtent;
		Desc.Format = InFormat;
		return Desc;
	}

	FRHITextureCreateDesc& SetFlags(ETextureCreateFlags InFlags)
	{
		Flags = InFlags;
		return *this;
	}
	FRHITextureCreateDesc& SetClearValue(FClearValueBinding InClearValue)
	{
		ClearValue = InClearValue;
		return *this;
	}
	FRHITextureCreateDesc& SetNumSamples(uint8 InNumSamples)
	{
		NumSamples = InNumSamples;
		return *this;
	}
	FRHITextureCreateDesc& SetNumMips(uint8 InNumMips)
	{
		NumMips = InNumMips;
		return *this;
	}
	FRHITextureCreateDesc& SetInitialState(ERHIAccess InState)
	{
		InitialState = InState;
		return *this;
	}
};
#endif // UE_VERSION_OLDER_THAN(5, 0, 0)

namespace VaCuusRHI
{
inline void WaitForGPU(FRHICommandListImmediate& RHICmdList)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	RHICmdList.BlockUntilGPUIdle();
#else
	RHICmdList.SubmitAndBlockUntilGPUIdle();
#endif
}

inline const void* LockTextureReadback(FRHICommandListImmediate& RHICmdList, FRHIGPUTextureReadback& Readback, int32& RowPitch)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// A synchronous 4.27 D3D11 readback cannot poll the generic fence in the
	// frame that wrote it. MapStagingSurface flushes pending work before mapping.
	void* Pixels = nullptr;
	Readback.LockTexture(RHICmdList, Pixels, RowPitch);
	return Pixels;
#else
	return Readback.IsReady() ? Readback.Lock(RowPitch) : nullptr;
#endif
}

#if UE_VERSION_OLDER_THAN(5, 0, 0)
using FVertexBuffer = FRHIVertexBuffer;
using FIndexBuffer = FRHIIndexBuffer;
using FVertexBufferRef = FVertexBufferRHIRef;
using FIndexBufferRef = FIndexBufferRHIRef;

/** The FRHITextureDesc fields the plugin reads, gathered from 4.27's getters. */
struct FTextureDescView
{
	EPixelFormat Format = PF_Unknown;
	FIntPoint Extent = FIntPoint::ZeroValue;
	uint8 NumMips = 1;
	uint8 NumSamples = 1;
};

inline FIntPoint GetSizeXY(const FRHITexture* Texture)
{
	const FIntVector Size = Texture->GetSizeXYZ();
	return FIntPoint(Size.X, Size.Y);
}

inline FTextureDescView GetTextureDesc(const FRHITexture* Texture)
{
	FTextureDescView Desc;
	Desc.Format = Texture->GetFormat();
	Desc.Extent = FIntPoint(Texture->GetSizeXYZ().X, Texture->GetSizeXYZ().Y);
	Desc.NumMips = uint8(Texture->GetNumMips());
	Desc.NumSamples = uint8(Texture->GetNumSamples());
	return Desc;
}

inline uint64 CalcTexturePlatformSize(FRHITexture* Texture)
{
	FRHIResourceCreateInfo CreateInfo(TEXT("VaCuusSizeQuery"));
	uint32 Align = 0;
	const FIntVector Size = Texture->GetSizeXYZ();
	return RHICalcTexture2DPlatformSize(uint32(Size.X), uint32(Size.Y), uint8(Texture->GetFormat()), Texture->GetNumMips(),
		Texture->GetNumSamples(), Texture->GetFlags(), CreateInfo, Align);
}

inline FTextureRHIRef CreateTexture(FRHICommandList& RHICmdList, const FRHITextureCreateDesc& Desc)
{
	FRHIResourceCreateInfo CreateInfo(Desc.DebugName);
	CreateInfo.ClearValueBinding = Desc.ClearValue;
	FTexture2DRHIRef Texture = RHICreateTexture2D(uint32(Desc.Extent.X), uint32(Desc.Extent.Y), uint8(Desc.Format), Desc.NumMips,
		Desc.NumSamples, Desc.Flags, Desc.InitialState, CreateInfo);
	return FTextureRHIRef(Texture.GetReference());
}

template <typename TElement>
FVertexBufferRef CreateVertexBufferFromArray(FRHICommandList& RHICmdList, const TCHAR* DebugName, TArrayView<const TElement> Data)
{
	const uint32 Size = uint32(Data.Num() * sizeof(TElement));
	FRHIResourceCreateInfo CreateInfo(DebugName);
	FVertexBufferRHIRef Buffer = RHICreateVertexBuffer(Size, BUF_Static, CreateInfo);
	void* Dest = RHILockVertexBuffer(Buffer, 0, Size, RLM_WriteOnly);
	FMemory::Memcpy(Dest, Data.GetData(), Size);
	RHIUnlockVertexBuffer(Buffer);
	return Buffer;
}

template <typename TElement>
FIndexBufferRef CreateIndexBufferFromArray(FRHICommandList& RHICmdList, const TCHAR* DebugName, TArrayView<const TElement> Data)
{
	const uint32 Size = uint32(Data.Num() * sizeof(TElement));
	FRHIResourceCreateInfo CreateInfo(DebugName);
	FIndexBufferRHIRef Buffer = RHICreateIndexBuffer(uint32(sizeof(TElement)), Size, BUF_Static, CreateInfo);
	void* Dest = RHILockIndexBuffer(Buffer, 0, Size, RLM_WriteOnly);
	FMemory::Memcpy(Dest, Data.GetData(), Size);
	RHIUnlockIndexBuffer(Buffer);
	return Buffer;
}
#else
using FVertexBuffer = FRHIBuffer;
using FIndexBuffer = FRHIBuffer;
using FVertexBufferRef = FBufferRHIRef;
using FIndexBufferRef = FBufferRHIRef;

inline FIntPoint GetSizeXY(const FRHITexture* Texture)
{
	return Texture->GetSizeXY();
}

inline const FRHITextureDesc& GetTextureDesc(const FRHITexture* Texture)
{
	return Texture->GetDesc();
}

inline uint64 CalcTexturePlatformSize(FRHITexture* Texture)
{
	return RHICalcTexturePlatformSize(Texture->GetDesc(), 0).Size;
}

inline FTextureRHIRef CreateTexture(FRHICommandList& RHICmdList, const FRHITextureCreateDesc& Desc)
{
	return RHICmdList.CreateTexture(Desc);
}

template <typename TElement>
FVertexBufferRef CreateVertexBufferFromArray(FRHICommandList& RHICmdList, const TCHAR* DebugName, TConstArrayView<TElement> Data)
{
	return UE::RHIResourceUtils::CreateVertexBufferFromArray<TElement>(RHICmdList, DebugName, EBufferUsageFlags::Static, Data);
}

template <typename TElement>
FIndexBufferRef CreateIndexBufferFromArray(FRHICommandList& RHICmdList, const TCHAR* DebugName, TConstArrayView<TElement> Data)
{
	return UE::RHIResourceUtils::CreateIndexBufferFromArray<TElement>(RHICmdList, DebugName, EBufferUsageFlags::Static, Data);
}
#endif
} // namespace VaCuusRHI

/** Texture-create flag names that compile on both engines (4.27 has only the TexCreate_ spellings). */
namespace VaCuusTexCreate
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
constexpr ETextureCreateFlags ShaderResource = TexCreate_ShaderResource;
constexpr ETextureCreateFlags RenderTargetable = TexCreate_RenderTargetable;
constexpr ETextureCreateFlags DepthStencilTargetable = TexCreate_DepthStencilTargetable;
#else
constexpr ETextureCreateFlags ShaderResource = ETextureCreateFlags::ShaderResource;
constexpr ETextureCreateFlags RenderTargetable = ETextureCreateFlags::RenderTargetable;
constexpr ETextureCreateFlags DepthStencilTargetable = ETextureCreateFlags::DepthStencilTargetable;
#endif
} // namespace VaCuusTexCreate
