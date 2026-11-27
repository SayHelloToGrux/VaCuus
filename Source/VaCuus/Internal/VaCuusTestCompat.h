// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"

#if WITH_DEV_AUTOMATION_TESTS
inline void VaCuusExpectMessage(FAutomationTestBase& Test, const FString& Message, ELogVerbosity::Type Verbosity, int32 Count)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// 4.27 matches a regex against the complete log line and has no verbosity filter.
	FString Pattern;
	for (TCHAR Character : Message)
	{
		if (FCString::Strchr(TEXT("\\.^$|()[]{}*+?"), Character))
		{
			Pattern.AppendChar(TEXT('\\'));
		}
		Pattern.AppendChar(Character);
	}
	Test.AddExpectedError(Pattern, EAutomationExpectedErrorFlags::Contains, Count);
#else
	Test.AddExpectedMessagePlain(Message, Verbosity, EAutomationExpectedMessageFlags::Contains, Count);
#endif
}
#endif
