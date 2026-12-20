// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT
#include "Misc/AutomationTest.h"

#include "Modules/ModuleManager.h"
#include "VaCuus.h"
#include "VaCuusUIThread.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Every test starts without an idle UI thread.
 *
 * A game session that shows a panel starts the process-wide UI thread, and the thread outlives
 * the session: it stops at engine exit, not when its last view goes. The tests that boot RmlUi on
 * the game thread require it down ("RmlUi is down before the test"), and a live UI thread holds
 * it up, so a project's own PIE panel test, run in the same editor just before them, failed them
 * by order alone. The framework broadcasts PreTestingEvent before each test
 * (FAutomationTestFramework::StartTestByName -> PrepForAutomationTests). A thread with no views
 * has nothing to lose: the next panel starts a fresh one and the font registry replays its faces
 * into it. A thread that still has views is left alone.
 */
namespace VaCuusTestIsolation
{
	static void StopIdleUIThread()
	{
		FVaCuusModule* Module = FModuleManager::GetModulePtr<FVaCuusModule>(TEXT("VaCuus"));
		FVaCuusUIThread* UIThread = Module ? Module->GetUIThread() : nullptr;
		if (UIThread && UIThread->GetNumViews() == 0)
		{
			Module->StopUIThread();
		}
	}

	struct FRegistration
	{
		FDelegateHandle Handle;

		FRegistration()
		{
			Handle = FAutomationTestFramework::Get().PreTestingEvent.AddStatic(&StopIdleUIThread);
		}

		~FRegistration()
		{
			FAutomationTestFramework::Get().PreTestingEvent.Remove(Handle);
		}
	};

	static FRegistration GRegistration;
}	 // namespace VaCuusTestIsolation

#endif	  // WITH_DEV_AUTOMATION_TESTS
