// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Misc/CoreDelegates.h"
#include "VaCuusDefines.h"

/**
 * Every ticker the demo commands schedule, so module shutdown can remove the ones still
 * pending. FTSTicker keeps a delegate until it fires or is removed (Ticker.cpp:18), and the
 * module manager may release this DLL after ShutdownModule (ModuleManager.cpp:601-616), so a
 * pending lambda would otherwise outlive the code it points into. Game thread only.
 */
namespace VaCuusDemoTickers
{
using FHandle = decltype(FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate()));

inline TArray<FHandle>& Handles()
{
	static TArray<FHandle> Pending;
	return Pending;
}

inline FHandle Add(FTickerDelegate Delegate, float DelaySeconds = 0.0f)
{
	FHandle Handle = FTSTicker::GetCoreTicker().AddTicker(MoveTemp(Delegate), DelaySeconds);
	Handles().Add(Handle);
	return Handle;
}

/** Removing a handle that already fired is a no-op, so the list needs no pruning for correctness. */
inline void RemoveAll()
{
	for (const FHandle& Handle : Handles())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Handle);
	}
	Handles().Reset();
}

/**
 * The shot demos keep their FCoreDelegates::OnBeginFrame hooks in function-local statics;
 * registering the handle's address lets module shutdown remove whatever is still bound.
 */
inline TArray<FDelegateHandle*>& BeginFrameHooks()
{
	static TArray<FDelegateHandle*> Hooks;
	return Hooks;
}

inline void TrackBeginFrame(FDelegateHandle& Handle)
{
	BeginFrameHooks().AddUnique(&Handle);
}

inline void RemoveBeginFrameHooks()
{
	for (FDelegateHandle* Handle : BeginFrameHooks())
	{
		if (Handle->IsValid())
		{
			FCoreDelegates::OnBeginFrame.Remove(*Handle);
			Handle->Reset();
		}
	}
	BeginFrameHooks().Reset();
}
}
