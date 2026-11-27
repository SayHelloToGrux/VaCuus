// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
#include "Containers/StaticArray.h"

struct FBlake3Hash
{
	uint8 Bytes[32] = {};
	uint8 (&GetBytes())[32] { return Bytes; }
	const uint8 (&GetBytes() const)[32] { return Bytes; }
};

/** Unkeyed BLAKE3 with 32-byte output, used by the 4.27 bundle cook. */
class VACUUS_API FBlake3
{
public:
	void Update(const void* Data, uint64 Size);
	FBlake3Hash Finalize() const;
	static FBlake3Hash HashBuffer(const void* Data, uint64 Size);

private:
	// One pending chunk plus one chaining value per level of the completed left subtree.
	uint8 Chunk[1024];
	int32 ChunkLength = 0;
	uint64 CompletedChunks = 0;
	TStaticArray<uint32, 8> Stack[54];
	int32 StackLength = 0;
};
#endif
