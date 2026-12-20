// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"

/**
 * THE UE 4.27 SEAM. Everything here exists only when the plugin is built against UE 4.x, and
 * is empty on UE5, so the UE5 build sees exactly the upstream code.
 *
 * It holds the UE5 names that the plugin's code uses as plain C++ (never in reflected
 * declarations -- UnrealHeaderTool cannot be given version-conditional declarations, see the
 * port note docs/ue4.27-port.md), spelled in terms of what 4.27 already has:
 *
 *   - FVector2f / FVector3f / FVector4f / FMatrix44f / FQuat4f: UE5 split each math type into a double
 *     default (FVector) and a float twin (FVector3f). In 4.27 the plain types ARE the float
 *     ones, so the float names alias them exactly -- same layout, same shader-parameter size.
 *   - TObjectPtr<T>: UE5's object handle. 4.27 has none; this is a thin raw-pointer wrapper
 *     with the members the plugin calls (Get, ->, *, bool, comparison). Reflected members are
 *     declared as raw pointers instead (both header tools accept those).
 *   - UE_INLINE_GENERATED_CPP_BY_NAME: resolves to an empty header (4.27 builds each .gen.cpp itself).
 *   - FXxHash64Builder: a stand-in stream hash (CityHash) for the frame-change check.
 *   - EAllowShrinking::No/Yes: plain bools, which is what 4.27's TArray takes there.
 *   - UE::Tasks (Launch/FTask/Wait) and UE_SOURCE_LOCATION, on the 4.27 task graph.
 *   - TSpscQueue/TMpscQueue over TQueue, and UE_JOIN over PREPROCESSOR_JOIN.
 *   - UE_SMALL_NUMBER / UE_KINDA_SMALL_NUMBER / UE_PI over the 4.27 names, and UE_DOUBLE_PI.
 *   - FTSTicker: UE5's thread-safe core ticker.
 * Below the 4.x block, for both engines: VaCuusGetElementSize (FProperty element size) and
 * TVaCuusThreadSafeStrongPtr (the model layer's struct reference, taken on the UI thread). 4.27 has FTicker (game thread only); every
 *     plugin call site that ticks runs on the game thread.
 */
#if UE_VERSION_OLDER_THAN(5, 0, 0)

#include "Containers/Ticker.h"
#include "Hash/CityHash.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Timespan.h"
#include "Containers/Queue.h"

using FVector2f = FVector2D;
using FVector3f = FVector;
using FVector4f = FVector4;
using FMatrix44f = FMatrix;
using FQuat4f = FQuat;

/** UE 4.27 app clocks sampled as a unit on the game thread. */
struct FVaCuusLegacyAppTime
{
	float WorldTime = 0.0f;
	float DeltaTime = 0.0f;
	float RealTime = 0.0f;
};

namespace UE
{
namespace Slate
{
using FDeprecateVector2DResult = FVector2D;
}
}

template <typename T>
class TObjectPtr
{
public:
	TObjectPtr() = default;
	TObjectPtr(TYPE_OF_NULLPTR) {}
	TObjectPtr(T* InObject) : Object(InObject) {}
	template <typename U, typename = decltype(static_cast<T*>((U*)nullptr))>
	TObjectPtr(const TObjectPtr<U>& Other) : Object(Other.Get()) {}

	T* Get() const { return Object; }
	operator T*() const { return Object; }
	T* operator->() const { return Object; }
	T& operator*() const { return *Object; }
	explicit operator bool() const { return Object != nullptr; }

	TObjectPtr& operator=(T* InObject)
	{
		Object = InObject;
		return *this;
	}

	friend bool operator==(const TObjectPtr& A, const TObjectPtr& B) { return A.Object == B.Object; }
	friend bool operator!=(const TObjectPtr& A, const TObjectPtr& B) { return A.Object != B.Object; }
	friend bool operator==(const TObjectPtr& A, const T* B) { return A.Object == B; }
	friend bool operator!=(const TObjectPtr& A, const T* B) { return A.Object != B; }
	friend uint32 GetTypeHash(const TObjectPtr& Ptr) { return ::GetTypeHash(Ptr.Object); }

private:
	T* Object = nullptr;
};

/** UE5's FTSTicker surface, routed to 4.27's FTicker (game thread only -- all plugin callers are). */
class FTSTicker
{
public:
	using FDelegateHandle = ::FDelegateHandle;

	static FTSTicker& GetCoreTicker()
	{
		static FTSTicker Instance;
		return Instance;
	}

	FDelegateHandle AddTicker(const FTickerDelegate& InDelegate, float InDelay = 0.0f)
	{
		return FTicker::GetCoreTicker().AddTicker(InDelegate, InDelay);
	}

	FDelegateHandle AddTicker(const TCHAR* InName, float InDelay, TFunction<bool(float)> InFunction)
	{
		return FTicker::GetCoreTicker().AddTicker(InName, InDelay, MoveTemp(InFunction));
	}

	static void RemoveTicker(FDelegateHandle Handle)
	{
		FTicker::GetCoreTicker().RemoveTicker(Handle);
	}
};

/**
 * UE5's streaming XXH3 builder (Hash/xxhash.h), which 4.27 lacks. The plugin uses it for one thing:
 * telling whether a frame's command stream changed (VaCuusCommandBuffer.h). Any deterministic 64-bit
 * stream hash serves that, so this chains CityHash64WithSeed over the updates. Values differ from
 * XXH3 and are never stored or compared across processes.
 */
struct FXxHash64
{
	uint64 Hash = 0;
};

class FXxHash64Builder
{
public:
	void Update(const void* Data, uint64 Size)
	{
		const char* Bytes = static_cast<const char*>(Data);
		while (Size > 0)
		{
			const uint32 Chunk = Size > MAX_uint32 ? MAX_uint32 : uint32(Size);
			State = CityHash64WithSeed(Bytes, Chunk, State);
			Bytes += Chunk;
			Size -= Chunk;
		}
	}

	FXxHash64 Finalize() const { return FXxHash64{State}; }

private:
	uint64 State = 0x9E3779B97F4A7C15ull;
};

/** UE5's shrink policy for TArray removals; 4.27 takes a bool (bAllowShrinking) in the same position. */
namespace EAllowShrinking
{
constexpr bool No = false;
constexpr bool Yes = true;
constexpr bool Default = true;
} // namespace EAllowShrinking

#ifndef UE_SOURCE_LOCATION
#define UE_SOURCE_LOCATION TEXT(__FILE__)
#endif

/**
 * The slice of UE5's UE::Tasks the plugin uses (Launch with a priority, IsCompleted, a timed Wait over
 * a list), on 4.27's task graph. The recorder decodes images on it.
 */
namespace UE
{
namespace Tasks
{
enum class ETaskPriority : uint8
{
	High,
	Normal,
	BackgroundHigh,
	BackgroundNormal,
	BackgroundLow
};

class FTask
{
public:
	FTask() = default;
	explicit FTask(FGraphEventRef InEvent) : Event(MoveTemp(InEvent)) {}

	bool IsValid() const { return Event.IsValid(); }
	bool IsCompleted() const { return !Event.IsValid() || Event->IsComplete(); }
	void Wait() const
	{
		if (Event.IsValid())
		{
			FTaskGraphInterface::Get().WaitUntilTaskCompletes(Event);
		}
	}

private:
	FGraphEventRef Event;
};

inline ENamedThreads::Type ToNamedThread(ETaskPriority Priority)
{
	switch (Priority)
	{
		case ETaskPriority::High:
			return ENamedThreads::AnyHiPriThreadHiPriTask;
		case ETaskPriority::BackgroundHigh:
			return ENamedThreads::AnyBackgroundHiPriTask;
		case ETaskPriority::BackgroundNormal:
		case ETaskPriority::BackgroundLow:
			return ENamedThreads::AnyBackgroundThreadNormalTask;
		default:
			return ENamedThreads::AnyThread;
	}
}

template <typename TFunction>
FTask Launch(const TCHAR* DebugName, TFunction&& Function, ETaskPriority Priority = ETaskPriority::Normal)
{
	return FTask(FFunctionGraphTask::CreateAndDispatchWhenReady(
		TUniqueFunction<void()>(Forward<TFunction>(Function)), TStatId(), nullptr, ToNamedThread(Priority)));
}

/** True if every task finished before Timeout ran out. */
inline bool Wait(const TArray<FTask>& Tasks, FTimespan Timeout)
{
	const double Deadline = FPlatformTime::Seconds() + Timeout.GetTotalSeconds();
	for (;;)
	{
		bool bAllDone = true;
		for (const FTask& Task : Tasks)
		{
			if (!Task.IsCompleted())
			{
				bAllDone = false;
				break;
			}
		}
		if (bAllDone)
		{
			return true;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.001f);
	}
}
} // namespace Tasks
} // namespace UE

#ifndef UE_SMALL_NUMBER
#define UE_SMALL_NUMBER SMALL_NUMBER
#endif
#ifndef UE_KINDA_SMALL_NUMBER
#define UE_KINDA_SMALL_NUMBER KINDA_SMALL_NUMBER
#endif
#ifndef UE_PI
#define UE_PI PI
#endif
#ifndef UE_DOUBLE_PI
#define UE_DOUBLE_PI (3.141592653589793238462643383279502884197169399)
#endif

#ifndef UE_JOIN
#define UE_JOIN(TokenA, TokenB) PREPROCESSOR_JOIN(TokenA, TokenB)
#endif

/**
 * UE5's lock-free single/multi-producer queues (Containers/SpscQueue.h, MpscQueue.h), reduced to the
 * calls the plugin makes -- Enqueue, Dequeue() -> TOptional, IsEmpty -- over 4.27's TQueue in the
 * matching mode. Same threading contract: one consumer.
 */
template <typename T, EQueueMode Mode>
class TVaCuusLegacyQueue
{
public:
	template <typename... TArgs>
	void Enqueue(TArgs&&... Args)
	{
		Queue.Enqueue(T(Forward<TArgs>(Args)...));
	}

	TOptional<T> Dequeue()
	{
		T Item;
		if (Queue.Dequeue(Item))
		{
			return TOptional<T>(MoveTemp(Item));
		}
		return TOptional<T>();
	}

	bool IsEmpty() const { return Queue.IsEmpty(); }

private:
	TQueue<T, Mode> Queue;
};

template <typename T>
using TSpscQueue = TVaCuusLegacyQueue<T, EQueueMode::Spsc>;
template <typename T>
using TMpscQueue = TVaCuusLegacyQueue<T, EQueueMode::Mpsc>;

/** UE5 inlines a .gen.cpp into its .cpp through this macro; 4.27 compiles every .gen.cpp separately. */
#ifndef UE_INLINE_GENERATED_CPP_BY_NAME
#define UE_INLINE_GENERATED_CPP_BY_NAME(Name) "VaCuusLegacyNoInlineGenerated.h"
#endif

#endif // UE_VERSION_OLDER_THAN(5, 0, 0)

/**
 * FProperty element size on both engines: a public field on 4.27, an accessor on UE5 (5.5+), where the
 * field is no longer meant to be read directly.
 */
template <typename TProperty>
FORCEINLINE int32 VaCuusGetElementSize(const TProperty* Property)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	return Property->ElementSize;
#else
	return Property->GetElementSize();
#endif
}

/**
 * The strong reference the model layer keeps on a bound UScriptStruct. It is taken and dropped on the
 * VaCuus UI thread. UE5's TStrongObjectPtr allows that; 4.27's is game-thread-only (check(IsInGameThread())
 * in StrongObjectPtr.h), so on 4.x this is a plain pointer with the same Reset/Get/IsValid/move surface.
 * Native USTRUCTs are never collected, so nothing is lost for them; a Blueprint user struct bound as a
 * model on 4.27 must be kept alive by its owner (docs/ue4.27-port.md).
 */
#if UE_VERSION_OLDER_THAN(5, 0, 0)
template <typename T>
class TVaCuusThreadSafeStrongPtr
{
public:
	TVaCuusThreadSafeStrongPtr() = default;
	explicit TVaCuusThreadSafeStrongPtr(T* InObject) : Object(InObject) {}
	TVaCuusThreadSafeStrongPtr(const TVaCuusThreadSafeStrongPtr& Other) = default;
	TVaCuusThreadSafeStrongPtr& operator=(const TVaCuusThreadSafeStrongPtr& Other) = default;
	TVaCuusThreadSafeStrongPtr(TVaCuusThreadSafeStrongPtr&& Other) : Object(Other.Object) { Other.Object = nullptr; }
	TVaCuusThreadSafeStrongPtr& operator=(TVaCuusThreadSafeStrongPtr&& Other)
	{
		if (this != &Other)
		{
			Object = Other.Object;
			Other.Object = nullptr;
		}
		return *this;
	}

	void Reset(T* InObject = nullptr) { Object = InObject; }
	T* Get() const { return Object; }
	T* operator->() const { return Object; }
	T& operator*() const { return *Object; }
	bool IsValid() const { return Object != nullptr; }
	explicit operator bool() const { return Object != nullptr; }

private:
	T* Object = nullptr;
};
#else
#include "UObject/StrongObjectPtr.h"
template <typename T>
using TVaCuusThreadSafeStrongPtr = TStrongObjectPtr<T>;
#endif
