// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#include "VaCuusLegacyBlake3.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
namespace
{
// BLAKE3 unkeyed mode, https://c2sp.org/BLAKE3. All words in a block are little-endian.
using FChainingValue = TStaticArray<uint32, 8>;
constexpr uint32 IV[] = {0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A,
	0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19};
constexpr uint8 Permute[] = {2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8};
constexpr uint32 Blake3ChunkStart = 1, Blake3ChunkEnd = 2, Blake3Parent = 4, Blake3Root = 8;
constexpr int32 Blake3BlockBytes = 64;

FChainingValue InitialValue()
{
	FChainingValue Value;
	FMemory::Memcpy(Value.GetData(), IV, sizeof(IV));
	return Value;
}

uint32 RotateRight(uint32 Word, int32 Bits)
{
	return (Word >> Bits) | (Word << (32 - Bits));
}

void Mix(uint32& A, uint32& B, uint32& C, uint32& D, uint32 X, uint32 Y)
{
	A += B + X;
	D = RotateRight(D ^ A, 16);
	C += D;
	B = RotateRight(B ^ C, 12);
	A += B + Y;
	D = RotateRight(D ^ A, 8);
	C += D;
	B = RotateRight(B ^ C, 7);
}

struct FBlockOutput
{
	FChainingValue Input;
	uint32 Words[16] = {};
	uint64 Counter;
	uint32 Length;
	uint32 Flags;

	FChainingValue Compress(bool bRoot = false) const
	{
		const uint64 BlockCounter = bRoot ? 0 : Counter;
		uint32 S[16];
		FMemory::Memcpy(S, Input.GetData(), sizeof(uint32) * 8);
		FMemory::Memcpy(S + 8, IV, sizeof(uint32) * 4);
		S[12] = uint32(BlockCounter);
		S[13] = uint32(BlockCounter >> 32);
		S[14] = Length;
		S[15] = Flags | (bRoot ? Blake3Root : 0);
		uint32 M[16];
		FMemory::Memcpy(M, Words, sizeof(M));
		for (int32 Round = 0; Round < 7; ++Round)
		{
			Mix(S[0], S[4], S[8], S[12], M[0], M[1]);
			Mix(S[1], S[5], S[9], S[13], M[2], M[3]);
			Mix(S[2], S[6], S[10], S[14], M[4], M[5]);
			Mix(S[3], S[7], S[11], S[15], M[6], M[7]);
			Mix(S[0], S[5], S[10], S[15], M[8], M[9]);
			Mix(S[1], S[6], S[11], S[12], M[10], M[11]);
			Mix(S[2], S[7], S[8], S[13], M[12], M[13]);
			Mix(S[3], S[4], S[9], S[14], M[14], M[15]);
			uint32 Next[16];
			for (int32 Index = 0; Index < 16; ++Index)
			{
				Next[Index] = M[Permute[Index]];
			}
			FMemory::Memcpy(M, Next, sizeof(M));
		}
		FChainingValue Output;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Output[Index] = S[Index] ^ S[Index + 8];
		}
		return Output;
	}
};

FBlockOutput ChunkOutput(const uint8* Bytes, int32 ChunkLength, uint64 ChunkIndex)
{
	FChainingValue Value = InitialValue();
	for (int32 Offset = 0;; Offset += Blake3BlockBytes)
	{
		const int32 Length = FMath::Min(Blake3BlockBytes, ChunkLength - Offset);
		const bool bLast = Offset + Length == ChunkLength;
		FBlockOutput Output{Value, {}, ChunkIndex, uint32(Length),
			(Offset == 0 ? Blake3ChunkStart : 0) | (bLast ? Blake3ChunkEnd : 0)};
		for (int32 Index = 0; Index < Length; ++Index)
		{
			Output.Words[Index / 4] |= uint32(Bytes[Offset + Index]) << ((Index % 4) * 8);
		}
		if (bLast)
		{
			return Output;
		}
		Value = Output.Compress();
	}
}

FBlockOutput ParentOutput(const FChainingValue& Left, const FChainingValue& Right)
{
	FBlockOutput Output{InitialValue(), {}, 0, Blake3BlockBytes, Blake3Parent};
	FMemory::Memcpy(Output.Words, Left.GetData(), sizeof(uint32) * 8);
	FMemory::Memcpy(Output.Words + 8, Right.GetData(), sizeof(uint32) * 8);
	return Output;
}
}

void FBlake3::Update(const void* Data, uint64 Size)
{
	const uint8* Bytes = static_cast<const uint8*>(Data);
	while (Size > 0)
	{
		if (ChunkLength == sizeof(Chunk))
		{
			FChainingValue Value = ChunkOutput(Chunk, ChunkLength, CompletedChunks).Compress();
			// Each trailing zero in the updated chunk count completes a parent at the next level.
			for (uint64 Count = ++CompletedChunks; (Count & 1) == 0; Count >>= 1)
			{
				Value = ParentOutput(Stack[--StackLength], Value).Compress();
			}
			Stack[StackLength++] = Value;
			ChunkLength = 0;
		}
		const int32 CopyLength = int32(FMath::Min<uint64>(Size, sizeof(Chunk) - ChunkLength));
		FMemory::Memcpy(Chunk + ChunkLength, Bytes, CopyLength);
		ChunkLength += CopyLength;
		Bytes += CopyLength;
		Size -= CopyLength;
	}
}

FBlake3Hash FBlake3::Finalize() const
{
	FBlockOutput Output = ChunkOutput(Chunk, ChunkLength, CompletedChunks);
	for (int32 Index = StackLength - 1; Index >= 0; --Index)
	{
		Output = ParentOutput(Stack[Index], Output.Compress());
	}
	const FChainingValue Words = Output.Compress(/*bRoot=*/true);
	FBlake3Hash Hash;
	for (int32 Index = 0; Index < 32; ++Index)
	{
		Hash.Bytes[Index] = uint8(Words[Index / 4] >> ((Index % 4) * 8));
	}
	return Hash;
}

FBlake3Hash FBlake3::HashBuffer(const void* Data, uint64 Size)
{
	FBlake3 Hasher;
	Hasher.Update(Data, Size);
	return Hasher.Finalize();
}
#endif
