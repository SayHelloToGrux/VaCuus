// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "VaCuusBundleMount.h"

#if WITH_DEV_AUTOMATION_TESTS
/** Saves both mounted order and retained payload owners across a test exercising the process table. */
class VACUUS_API FVaCuusTestMountTable
{
public:
	FVaCuusTestMountTable();
	~FVaCuusTestMountTable();
	FVaCuusTestMountTable(const FVaCuusTestMountTable&) = delete;
	FVaCuusTestMountTable& operator=(const FVaCuusTestMountTable&) = delete;
private:
	TSharedPtr<const FVaCuusBundleLookup, ESPMode::ThreadSafe> Lookup;
	TArray<TSharedRef<FVaCuusBundleMount, ESPMode::ThreadSafe>> Records;
};

/** Relative loose reads on the fixture thread resolve inside a unique writable Saved directory. */
class VACUUS_API FVaCuusTestDocumentRoot
{
public:
	FVaCuusTestDocumentRoot();
	~FVaCuusTestDocumentRoot();
	FVaCuusTestDocumentRoot(const FVaCuusTestDocumentRoot&) = delete;
	FVaCuusTestDocumentRoot& operator=(const FVaCuusTestDocumentRoot&) = delete;
	bool IsValid() const { return bOwnsDirectory; }
	const FString& Path() const { return Roots[0]; }
private:
	TArray<FString> Roots;
	const TArray<FString>* Previous;
	bool bOwnsDirectory;
};
#endif
