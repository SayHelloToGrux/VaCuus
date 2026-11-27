// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "VaCuusTestLogCapture.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"

inline void VaCuusExpectMessage(FAutomationTestBase& Test, const FString& Message, ELogVerbosity::Type Verbosity, int32 Count)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	// Legacy automation has no optional match. Its zero count requires at least one log line.
	if (Count < 0)
	{
		return;
	}
	// 4.27 matches a regex against the complete log line and has no verbosity filter.
	FString Pattern(TEXT("(?i)"));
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

#if PLATFORM_MAC && UE_VERSION_OLDER_THAN(5, 0, 0)
/**
 * Whether a 4.27 macOS test should show its IME host window. A hidden window skips the
 * ShowWindow that creates its viewport, and under -RenderOffscreen Slate makes a generic window
 * with no OS handle, so the Cocoa text view the IME activation needs never exists
 * (SWindow.cpp:1379-1388, MetalViewport.cpp:88-111, MacTextInputMethodSystem.cpp:166-189).
 * Windowed runs show the window; offscreen runs expect one or more of that activation error.
 * Not run on this port's machines (no macOS host).
 */
inline bool VaCuusShowMacImeWindow(FAutomationTestBase& Test)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
	{
		VaCuusExpectMessage(Test, TEXT("Activating a context failed when its window"), ELogVerbosity::Error, 0);
		return false;
	}
	return true;
}
#endif

/** Counts logs that arrive after registration, including exact category and level checks. */
class FVaCuusExpectedLog
{
public:
	explicit FVaCuusExpectedLog(FAutomationTestBase& InTest) : Test(InTest) {}

	void Expect(const TCHAR* Message, ELogVerbosity::Type Verbosity, int32 Count)
	{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		Register(Message, Verbosity, Count, NAME_None);
#else
		VaCuusExpectMessage(Test, Message, Verbosity, Count);
#endif
	}

	void ExpectExact(const TCHAR* Message, ELogVerbosity::Type Verbosity, int32 Count, FName Category)
	{
		check(!Category.IsNone());
		Register(Message, Verbosity, Count, Category);
	}

	~FVaCuusExpectedLog()
	{
		if (!Log)
		{
			return;
		}

		const TArray<FVaCuusTestLogCapture::FEntry> Entries = Log->Snapshot();
		for (const FExpectation& Expectation : Expectations)
		{
			int32 Actual = 0;
			for (int32 Index = Expectation.FirstEntry; Index < Entries.Num(); ++Index)
			{
				const FVaCuusTestLogCapture::FEntry& Entry = Entries[Index];
				// The plain matcher groups Error and Warning, and includes all
				// severities for informational expectations.
				const bool bMatchesLevel = Expectation.Category.IsNone()
					? (Expectation.Verbosity > ELogVerbosity::Warning || Entry.Verbosity <= ELogVerbosity::Warning)
					: (Entry.Category == Expectation.Category && Entry.Verbosity == Expectation.Verbosity);
				if (bMatchesLevel && Entry.Text.Contains(Expectation.Message, ESearchCase::IgnoreCase))
				{
					++Actual;
				}
			}
			Test.TestEqual(*FString::Printf(TEXT("Log occurrences of '%s'"), *Expectation.Message), Actual, Expectation.Count);
		}
	}

private:
	void Register(const TCHAR* Message, ELogVerbosity::Type Verbosity, int32 Count, FName Category)
	{
		if (!Log)
		{
			Log = MakeUnique<FVaCuusTestLogCapture>();
		}
		Expectations.Add({Message, Verbosity, Count, Category, Log->GetEntryCount()});
	}

	struct FExpectation
	{
		FString Message;
		ELogVerbosity::Type Verbosity;
		int32 Count;
		FName Category;
		int32 FirstEntry;
	};

	FAutomationTestBase& Test;
	TUniquePtr<FVaCuusTestLogCapture> Log;
	TArray<FExpectation> Expectations;
};

template <typename TActual, typename TExpected>
bool VaCuusTestSamePtr(FAutomationTestBase& Test, const TCHAR* Description, TActual* Actual, TExpected* Expected)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	return Test.TestTrue(Description, Actual == Expected);
#else
	return Test.TestSamePtr(Description, Actual, Expected);
#endif
}
#endif
