// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#include "VaCuusRenderCommand.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)

#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace VaCuusWorkerRenderCommands
{
namespace
{
	using FCommand = TUniqueFunction<void(FRHICommandListImmediate&)>;

	struct FVaCuusWorkerRenderCommandName
	{
		static const char* CStr() { return "VaCuusWorkerRenderCommand"; }
		static const TCHAR* TStr() { return TEXT("VaCuusWorkerRenderCommand"); }
	};

	/** Guards bRenderThreadUp and Waiting, and keeps every hand-over to the render thread's task queue in order. */
	FCriticalSection Mutex;
	/** From the render thread's PostRenderingThreadCreated broadcast to its PreRenderingThreadDestroyed broadcast. */
	bool bRenderThreadUp = false;
	/** Commands queued while no render thread took them, oldest first. */
	TArray<FCommand> Waiting;
	/** Commands handed to the render thread's task queue that have not run yet. */
	std::atomic<int32> InTaskQueue{0};

	FDelegateHandle CreatedHandle;
	FDelegateHandle DestroyedHandle;
	FDelegateHandle TickerHandle;

	/** Caller holds Mutex, with a render thread up: the command goes into the render thread's own task queue. */
	void HandToRenderThread(FCommand&& Command)
	{
		++InTaskQueue;
		auto Task = [Command = MoveTemp(Command)](FRHICommandListImmediate& RHICmdList) mutable
		{
			Command(RHICmdList);
			--InTaskQueue;
		};
		TGraphTask<TEnqueueUniqueRenderCommandType<FVaCuusWorkerRenderCommandName, decltype(Task)>>::CreateTask()
			.ConstructAndDispatchWhenReady(MoveTemp(Task));
	}

	/** The render thread, once it has taken the render thread's name (RenderingThreadMain), before it runs any task. */
	void OnRenderThreadCreated()
	{
		FScopeLock Lock(&Mutex);
		bRenderThreadUp = true;
		// Behind whatever an earlier render thread left in the task queue, which this one runs first
		for (FCommand& Command : Waiting)
		{
			HandToRenderThread(MoveTemp(Command));
		}
		Waiting.Reset();
	}

	/** The render thread, after it stopped taking tasks and before it gives the render thread's name back. */
	void OnRenderThreadDestroyed()
	{
		FScopeLock Lock(&Mutex);
		bRenderThreadUp = false;
	}

	/**
	 * Game thread, while there is no rendering thread: runs the waiting commands here, where render commands run then.
	 * Unless bEvenBehindTaskQueue, not while commands handed to an earlier render thread still wait in its task queue
	 * for the next one, since they were queued first.
	 */
	void RunWaitingOnGameThread(bool bEvenBehindTaskQueue)
	{
		check(IsInGameThread());
		TArray<FCommand> Commands;
		{
			FScopeLock Lock(&Mutex);
			if (Waiting.Num() == 0 || bRenderThreadUp || GIsThreadedRendering || (InTaskQueue.load() != 0 && !bEvenBehindTaskQueue))
			{
				return;
			}
			Commands = MoveTemp(Waiting);
		}
		// Runs inline: the game thread queues render commands for itself while there is no rendering thread
		ENQUEUE_RENDER_COMMAND(VaCuusWaitingWorkerRenderCommands)([Commands = MoveTemp(Commands)](FRHICommandListImmediate& RHICmdList) mutable
		{
			for (FCommand& Command : Commands)
			{
				Command(RHICmdList);
			}
		});
	}

	bool Tick(float DeltaTime)
	{
		RunWaitingOnGameThread(/*bEvenBehindTaskQueue=*/false);
		return true;
	}
}

void Startup()
{
	check(IsInGameThread());
	{
		FScopeLock Lock(&Mutex);
		// Only the game thread starts and stops the render thread, so here a rendering thread is either absent or has
		// already taken its name (VaCuusRender loads at PostConfigInit, before the engine starts it)
		bRenderThreadUp = GIsThreadedRendering;
	}
	CreatedHandle = FCoreDelegates::PostRenderingThreadCreated.AddStatic(&OnRenderThreadCreated);
	DestroyedHandle = FCoreDelegates::PreRenderingThreadDestroyed.AddStatic(&OnRenderThreadDestroyed);
	TickerHandle = FTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
}

void Shutdown()
{
	check(IsInGameThread());
	FTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	FCoreDelegates::PostRenderingThreadCreated.Remove(CreatedHandle);
	FCoreDelegates::PreRenderingThreadDestroyed.Remove(DestroyedHandle);
	// No later render thread will take them, and a command still in a stopped render thread's task queue never runs
	RunWaitingOnGameThread(/*bEvenBehindTaskQueue=*/true);
	// Nothing reaches the task graph unwatched from here on (the UI thread stopped before this module shut down)
	FScopeLock Lock(&Mutex);
	bRenderThreadUp = false;
}

void Enqueue(FCommand&& Command)
{
	FScopeLock Lock(&Mutex);
	if (bRenderThreadUp)
	{
		HandToRenderThread(MoveTemp(Command));
	}
	else
	{
		Waiting.Add(MoveTemp(Command));
	}
}
}

#endif
