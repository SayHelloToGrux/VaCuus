// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "VaCuusContentPaths.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace VaCuusJsDomTest
{
/** Owns the inputs for one test. Keep the fixture alive until the UI thread has stopped. */
class FJsTestFixture
{
public:
	FJsTestFixture()
	{
		const TArray<FString>& Roots = VaCuusContentPaths::GetDocumentRoots();
		if (Roots.Num() > 0 && IFileManager::Get().DirectoryExists(*Roots[0]))
		{
			Root = Roots[0];
		}
	}

	explicit FJsTestFixture(const FString& WritableRoot) : Root(WritableRoot) {}

	FJsTestFixture(const FJsTestFixture&) = delete;
	FJsTestFixture& operator=(const FJsTestFixture&) = delete;

	~FJsTestFixture()
	{
		for (const FString& File : Files)
		{
			IFileManager::Get().Delete(*File);
		}
		for (int32 Index = Directories.Num() - 1; Index >= 0; --Index)
		{
			IFileManager::Get().DeleteDirectory(*Directories[Index]);
		}
	}

	bool HasDocumentRoot() const { return !Root.IsEmpty(); }
	bool Create(FAutomationTestBase& Test)
	{
		Name = TEXT("js-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
		const FString TestsPath = Root / TEXT("Tests");
		Directory = IFileManager::Get().DirectoryExists(*TestsPath) ? FString(TEXT("Tests")) / Name : Name;
		return MakeDirectory(Test, Root / Directory);
	}

	bool MakeSubdirectory(FAutomationTestBase& Test, const TCHAR* RelativePath)
	{
		return MakeDirectory(Test, Root / Directory / RelativePath);
	}

	const FString& GetName() const { return Name; }
	FString VfsPath(const TCHAR* RelativePath) const { return Directory / RelativePath; }
	FString AbsolutePath(const TCHAR* RelativePath) const
	{
		return FPaths::ConvertRelativePathToFull(Root / VfsPath(RelativePath));
	}
	FString Expand(const TCHAR* Text) const { return FString(Text).Replace(TEXT("@fixture@"), *Directory); }

	bool Plant(FAutomationTestBase& Test, const TCHAR* RelativePath, const TCHAR* Source)
	{
		const FString FullPath = Root / VfsPath(RelativePath);
		if (IFileManager::Get().FileExists(*FullPath) ||
			!FFileHelper::SaveStringToFile(Source, *FullPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
				&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			Test.AddError(FString::Printf(TEXT("Could not write JS test input '%s'"), *FullPath));
			return false;
		}
		Files.Add(FullPath);
		return true;
	}

private:
	bool MakeDirectory(FAutomationTestBase& Test, const FString& FullPath)
	{
		if (IFileManager::Get().DirectoryExists(*FullPath) || !IFileManager::Get().MakeDirectory(*FullPath))
		{
			Test.AddError(FString::Printf(TEXT("Could not create JS test directory '%s'"), *FullPath));
			return false;
		}
		Directories.Add(FullPath);
		return true;
	}

	FString Root;
	FString Name;
	FString Directory;
	TArray<FString> Files;
	TArray<FString> Directories;
};
}	 // namespace VaCuusJsDomTest

#endif
