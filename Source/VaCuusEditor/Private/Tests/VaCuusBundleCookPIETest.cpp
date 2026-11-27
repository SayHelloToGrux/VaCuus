// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#include "Misc/EngineVersionComparison.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_VERSION_OLDER_THAN(5, 0, 0)
#include "VaCuusBundle.h"
#include "VaCuus.h"
#include "VaCuusEngine.h"
#include "VaCuusSubsystem.h"
#include "VaCuusTestCompat.h"
#include "VaCuusBundleTestScope.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace VaCuusCookPIETest
{
struct FFixture
{
	const double Deadline = FPlatformTime::Seconds() + 60.0;
	const bool bHadUI = FVaCuusEngine::Get().IsInitialized();
	const FString Id = FGuid::NewGuid().ToString();
	const FString Output = FPaths::ProjectSavedDir() / TEXT("VaCuusTest") / Id / TEXT("Bundle.uasset");
	TStrongObjectPtr<UVaCuusBundle> Bundle{NewObject<UVaCuusBundle>(
		CreatePackage(*(TEXT("/Temp/VaCuusBundle") + Id)), TEXT("Bundle"), RF_Public | RF_Standalone)};

	const ITargetPlatform* Target = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("WindowsNoEditor"));

	bool Save()
	{
		FVaCuusTestDocumentRoot Scratch;
		const FString Input = Scratch.Path() / TEXT("probe.js");
		if (!Target || !Scratch.IsValid() || !FFileHelper::SaveStringToFile(TEXT("/* CookThenMountPIE */"), *Input,
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			return false;
		}
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*Input); };
		return UPackage::SavePackage(Bundle->GetOutermost(), Bundle.Get(), RF_Public, *Output,
			GError, nullptr, false, false, SAVE_KeepDirty, Target, FDateTime::MinValue(), false);
	}

	~FFixture()
	{
		Bundle->ClearFlags(RF_Standalone);
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Output), false, true);
	}
};

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FMountAfterSave, FAutomationTestBase*, Test, TSharedPtr<FFixture>, Fixture);
bool FMountAfterSave::Update()
{
	UGameInstance* Game = GEditor->PlayWorld ? GEditor->PlayWorld->GetGameInstance() : nullptr;
	UVaCuusSubsystem* Subsystem = Game ? Game->GetSubsystem<UVaCuusSubsystem>() : nullptr;
	if (!Subsystem && FPlatformTime::Seconds() < Fixture->Deadline)
	{
		return false;
	}
	if (Test->TestNotNull(TEXT("Running PIE game-instance subsystem"), Subsystem))
	{
		VaCuusExpectMessage(*Test, TEXT("requires a successful cooked load"), ELogVerbosity::Error, 1);
		if (Test->TestFalse(TEXT("PIE refuses the live editor asset"), Subsystem->MountBundle(Fixture->Bundle.Get())))
		{
			Test->TestTrue(TEXT("A second native cook saves the same live asset"), Fixture->Save());
			Test->TestNull(TEXT("Second save released its target staging"), Fixture->Bundle->GetStagedIndexForTest(Fixture->Target));
		}
	}
	return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FWaitForPIEEnd, FAutomationTestBase*, Test, TSharedPtr<FFixture>, Fixture);
bool FWaitForPIEEnd::Update()
{
	if (GEditor->IsPlaySessionInProgress() && FPlatformTime::Seconds() < Fixture->Deadline)
	{
		return false;
	}
	if (Test->TestFalse(TEXT("Fixture PIE session ended"), GEditor->IsPlaySessionInProgress()) && !Fixture->bHadUI)
	{
		FVaCuusModule::Get().StopUIThread();
	}
	return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusCookPIETest, "VaCuus.Bundle.CookThenMountPIE",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusCookPIETest::RunTest(const FString& Parameters)
{
	using namespace VaCuusCookPIETest;
	if (!TestFalse(TEXT("An editor session is available for PIE"), GEditor->IsPlaySessionInProgress()))
	{
		return false;
	}
	auto Fixture = MakeShared<FFixture>();
	if (!TestTrue(TEXT("Native package cook succeeded"), Fixture->Save()))
	{
		return false;
	}
	TestNull(TEXT("Native save released its target staging"), Fixture->Bundle->GetStagedIndexForTest(Fixture->Target));
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FMountAfterSave(this, Fixture));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForPIEEnd(this, Fixture));
	return true;
}
#endif
