// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "VaCuusBundle.h"

#if WITH_EDITOR && UE_VERSION_OLDER_THAN(5, 0, 0)
namespace VaCuusLegacyBundleCook
{
struct FPackedTree
{
	VaCuusBundleFormat::FCookedIndex Index;
	TArray64<uint8> Payload;
};
using FSnapshot = TSharedRef<const FPackedTree, ESPMode::ThreadSafe>;

FSnapshot GetSnapshot();
bool HasCommandletSnapshotScope();
bool IsCookCommandlet(const TCHAR* CommandLine);
void NoteExport(UVaCuusBundle* Bundle, const TCHAR* Filename, const ITargetPlatform* Target, const FBlake3Hash& Hash);
}
#endif
