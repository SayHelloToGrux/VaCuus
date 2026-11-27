// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"

#if WITH_DEV_AUTOMATION_TESTS
#if UE_VERSION_OLDER_THAN(5, 0, 0)
#include "VaCuusTestLogCapture.h"
#endif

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

/** Counts informational messages in a synchronous test scope on older automation runners. */
class FVaCuusExpectedLog
{
public:
	explicit FVaCuusExpectedLog(FAutomationTestBase& InTest) : Test(InTest) {}

	void Expect(const TCHAR* Message, ELogVerbosity::Type Verbosity, int32 Count)
	{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		Expectations.Add({Message, Verbosity, Count});
#else
		VaCuusExpectMessage(Test, Message, Verbosity, Count);
#endif
	}

	~FVaCuusExpectedLog()
	{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
		const TArray<FVaCuusTestLogCapture::FEntry> Entries = Log.Snapshot();
		for (const FExpectation& Expectation : Expectations)
		{
			const int32 Actual = Entries.FilterByPredicate([&Expectation](const FVaCuusTestLogCapture::FEntry& Entry)
			{
				return Entry.Verbosity <= Expectation.Verbosity && Entry.Text.Contains(Expectation.Message, ESearchCase::CaseSensitive);
			}).Num();
			Test.TestEqual(*FString::Printf(TEXT("Log occurrences of '%s'"), *Expectation.Message), Actual, Expectation.Count);
		}
#endif
	}

private:
	FAutomationTestBase& Test;
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	struct FExpectation
	{
		FString Message;
		ELogVerbosity::Type Verbosity;
		int32 Count;
	};
	FVaCuusTestLogCapture Log;
	TArray<FExpectation> Expectations;
#endif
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
