// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#include "VaCuusLegacyBundleCook.h"

#if WITH_EDITOR && UE_VERSION_OLDER_THAN(5, 0, 0)
#include "VaCuusDefines.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Commandlets/Commandlet.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "UObject/Package.h"

namespace VaCuusLegacyBundleCook
{
namespace
{
struct FPackageIdentity
{
	FGuid Source;
	FGuid Cook;
};

struct FReceipt
{
	FString Path;
	FString Contents;
};

struct FPendingExport
{
	FReceipt Receipt;
	TArray<TWeakObjectPtr<UVaCuusBundle>> Bundles;
	const ITargetPlatform* Target = nullptr;
};

TMap<FName, FPackageIdentity> Identities;
TMap<FString, FPendingExport> PendingExports;
TArray<FReceipt> SavedExports;
FCriticalSection ExportLock;
TSharedPtr<const FPackedTree, ESPMode::ThreadSafe> CommandletTree;
bool bCommandlet = false;
FDelegateHandle InitHandle, SaveHandle, ExitHandle;

FSnapshot ReadTree()
{
	auto Tree = MakeShared<FPackedTree, ESPMode::ThreadSafe>();
	FString Error;
	if (!VaCuusBundlePack::Pack(VaCuusBundlePack::EnumerateShippedTree(), Tree->Index, Tree->Payload, &Error))
	{
		// Neither 4.27 saver propagates a per-export serialization error to the cook result.
		UE_LOG(LogVaCuus, Fatal, TEXT("Cannot cook the DevUI bundle: %s"), *Error);
	}
	UE_LOG(LogVaCuus, Display, TEXT("DevUI cook snapshot: %d files, %lld bytes, hash %s"),
		Tree->Index.Entries.Num(), Tree->Index.PayloadSize, *VaCuusBundleFormat::HashToHex(Tree->Index.ContentHash));
	return Tree;
}

FString ReceiptPath(FName Package, const ITargetPlatform* Platform)
{
	FString OutputDir, Dlc;
	FParse::Value(FCommandLine::Get(), TEXT("OutputDir="), OutputDir);
	FParse::Value(FCommandLine::Get(), TEXT("DLCName="), Dlc);
	const FString Key = Package.ToString() + TEXT("\n") + OutputDir + TEXT("\n") + Dlc;
	const FTCHARToUTF8 Utf8(*Key);
	const FString File = VaCuusBundleFormat::HashToHex(FBlake3::HashBuffer(Utf8.Get(), Utf8.Length())) + TEXT(".txt");
	return FPaths::ProjectSavedDir() / TEXT("VaCuus/BundleCook") / Platform->PlatformName() / File;
}

FGuid ChooseCookGuid(FName Package, const FGuid& Source)
{
	FGuid CommonGuid;
	if (FParse::Param(FCommandLine::Get(), TEXT("iterate")) || FParse::Param(FCommandLine::Get(), TEXT("IterateSharedCookedBuild")))
	{
		for (const ITargetPlatform* Target : GetTargetPlatformManagerRef().GetActiveTargetPlatforms())
		{
			TArray<FString> Lines;
			FGuid Previous;
			if (!FFileHelper::LoadFileToStringArray(Lines, *ReceiptPath(Package, Target)) || Lines.Num() != 5 ||
				Lines[0] != FString::FromInt(VaCuusBundleFormat::Version) || Lines[1] != Source.ToString() ||
				!FGuid::ParseExact(Lines[2], EGuidFormats::Digits, Previous) || !Previous.IsValid() ||
				(CommonGuid.IsValid() && CommonGuid != Previous) || !FPaths::FileExists(Lines[4]) ||
				Lines[3] != VaCuusBundleFormat::HashToHex(GetSnapshot()->Index.ContentHash))
			{
				return FGuid::NewGuid();
			}
			CommonGuid = Previous;
		}
	}
	if (CommonGuid.IsValid())
	{
		return CommonGuid;
	}
	// A cook GUID identifies a single source asset revision and a successfully saved snapshot.
	// A missing receipt (including migration) cannot match any earlier registry's GUID.
	return FGuid::NewGuid();
}

void PrepareCook()
{
	bCommandlet = true;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	Registry.SearchAllAssets(true);
	TArray<FAssetData> Bundles;
	Registry.GetAssetsByClass(UVaCuusBundle::StaticClass()->GetFName(), Bundles, true);
	FAssetRegistryState Changes;
	for (const FAssetData& Bundle : Bundles)
	{
		if (Identities.Contains(Bundle.PackageName))
		{
			continue;
		}
		const FAssetPackageData* Source = Registry.GetAssetPackageData(Bundle.PackageName);
		if (!Source)
		{
			UE_LOG(LogVaCuus, Fatal, TEXT("Missing cook registry identity for bundle package %s"), *Bundle.PackageName.ToString());
		}
		// ComputePackageDifferences compares these GUIDs even with ini checks disabled.
		// Append just the package data to the in-memory registry before the cooker copies it.
		// The source package and the rest of its registry data retain their original values.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		FPackageIdentity Identity{Source->PackageGuid, ChooseCookGuid(Bundle.PackageName, Source->PackageGuid)};
		FAssetPackageData* Data = Changes.CreateOrGetAssetPackageData(Bundle.PackageName);
		*Data = *Source;
		Data->PackageGuid = Identity.Cook;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		Identities.Add(Bundle.PackageName, Identity);
	}
	Registry.AppendState(Changes);
}

void OnSaved(const FString& Filename, UObject*)
{
	FScopeLock Lock(&ExportLock);
	FPendingExport Export;
	if (PendingExports.RemoveAndCopyValue(Filename, Export))
	{
		// FullLoadAndSave with concurrent saves skips the per-export release pump.
		for (const auto& WeakBundle : Export.Bundles)
		{
			if (UVaCuusBundle* Bundle = WeakBundle.Get())
			{
				Bundle->ClearCachedCookedPlatformData(Export.Target);
			}
		}
		SavedExports.Add(MoveTemp(Export.Receipt));
	}
}

void FlushReceipts()
{
	UPackage::WaitForAsyncFileWrites();
	for (const FReceipt& Receipt : SavedExports)
	{
		if (!FFileHelper::SaveStringToFile(Receipt.Contents, *Receipt.Path))
		{
			UE_LOG(LogVaCuus, Warning, TEXT("Could not save bundle cook fingerprint %s; next iteration will rebuild"), *Receipt.Path);
		}
	}
	SavedExports.Empty();
}
}

bool IsCookCommandlet(const TCHAR* CommandLine)
{
	const auto IsCookClass = [](FString Name)
	{
		if (!Name.EndsWith(TEXT("Commandlet")))
		{
			Name += TEXT("Commandlet");
		}
		return Name.Equals(TEXT("CookCommandlet"), ESearchCase::IgnoreCase) ||
			Name.Equals(TEXT("/Script/UnrealEd.CookCommandlet"), ESearchCase::IgnoreCase) ||
			Name.Equals(TEXT("UnrealEd.CookCommandlet"), ESearchCase::IgnoreCase);
	};

	TArray<FString> Tokens, Switches;
	UCommandlet::ParseCommandLine(CommandLine, Tokens, Switches);
	for (const FString& Token : Tokens)
	{
		if (Token.EndsWith(TEXT("Commandlet")))
		{
			return IsCookClass(Token);
		}
	}
	for (const FString& Switch : Switches)
	{
		if (Switch.StartsWith(TEXT("run=")))
		{
			return IsCookClass(Switch.Mid(4));
		}
	}
	const int32 First = Tokens.Num() && Tokens[0].EndsWith(TEXT(".uproject")) ? 1 : 0;
	return Tokens.IsValidIndex(First) && IsCookClass(Tokens[First]);
}

bool HasCommandletSnapshotScope()
{
	return bCommandlet;
}

FSnapshot GetSnapshot()
{
	if (!bCommandlet)
	{
		return ReadTree();
	}
	static FCriticalSection SnapshotLock;
	FScopeLock Lock(&SnapshotLock);
	if (!CommandletTree)
	{
		CommandletTree = ReadTree();
	}
	return CommandletTree.ToSharedRef();
}

void NoteExport(UVaCuusBundle* Bundle, const TCHAR* Filename, const ITargetPlatform* Target, const FBlake3Hash& Hash)
{
	const FName Package = Bundle->GetOutermost()->GetFName();
	const FPackageIdentity* Identity = Identities.Find(Package);
	if (!Identity || FParse::Param(FCommandLine::Get(), TEXT("DIFFONLY")))
	{
		return;
	}
	const FString Contents = FString::Printf(TEXT("%u\n%s\n%s\n%s\n%s"), VaCuusBundleFormat::Version,
		*Identity->Source.ToString(), *Identity->Cook.ToString(), *VaCuusBundleFormat::HashToHex(Hash),
		*FPaths::ConvertRelativePathToFull(Filename));
	FScopeLock Lock(&ExportLock);
	FPendingExport& Export = PendingExports.FindOrAdd(Filename);
	Export.Receipt = {ReceiptPath(Package, Target), Contents};
	Export.Bundles.AddUnique(Bundle);
	Export.Target = Target;
}
}

void VaCuusBundlePack::StartLegacyCook()
{
	using namespace VaCuusLegacyBundleCook;
	if (IsRunningCommandlet() && IsCookCommandlet(FCommandLine::Get()))
	{
		InitHandle = FCoreDelegates::OnPostEngineInit.AddStatic(PrepareCook);
		SaveHandle = UPackage::PackageSavedEvent.AddStatic(OnSaved);
		ExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(FlushReceipts);
	}
}

void VaCuusBundlePack::StopLegacyCook()
{
	using namespace VaCuusLegacyBundleCook;
	FCoreDelegates::OnPostEngineInit.Remove(InitHandle);
	UPackage::PackageSavedEvent.Remove(SaveHandle);
	FCoreDelegates::OnEnginePreExit.Remove(ExitHandle);
	CommandletTree.Reset();
}
#endif
