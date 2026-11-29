// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.
#include "Misc/EngineVersionComparison.h"
#include "Misc/AutomationTest.h"

#include "VaCuusRenderCommand.h"

#include "Async/Async.h"
#include "HAL/PlatformTLS.h"
#include "RenderingThread.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS && UE_VERSION_OLDER_THAN(5, 0, 0)

/**
 * A render command the UI thread queues while the game thread holds the render thread suspended
 * runs on the render thread once it resumes, never on the queuing thread.
 *
 * The crash this pins: while the game thread holds the render thread suspended
 * (FSuspendRenderingThread(false), e.g. UEngine::ShutdownHMD) or stopped, IsInRenderingThread() is
 * true on every thread, so ENQUEUE_RENDER_COMMAND from the UI thread ran the view's release inline
 * on the UI thread; FVaCuusReplayRenderer::PublishCensus asserted IsInRenderingThread() once the
 * render thread was back mid-command (at the end of a PIE session, where the editor stops and
 * recreates it; see FVaCuusRenderCommandAcrossRestartTest). Here a worker thread stands for the UI
 * thread, and the suspension is held
 * until the worker has queued both commands, so the result does not depend on timing: the plain
 * ENQUEUE_RENDER_COMMAND is shown to run on the worker (the engine behaviour the helper avoids),
 * the helper's command on the render thread after the resume.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusRenderCommandFromWorkerTest, "VaCuus.Render.CommandFromWorker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusRenderCommandFromWorkerTest::RunTest(const FString& Parameters)
{
	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("No rendering thread in this run; render commands run on the game thread and there is nothing to suspend"));
		return true;
	}
	FlushRenderingCommands();

	struct FRan
	{
		std::atomic<uint32> Thread{0};
		/** IsInActualRenderingThread(), which a suspension does not fool, unlike IsInRenderingThread() */
		std::atomic<bool> bOnRenderThread{false};
		std::atomic<bool> bRanWhileSuspended{false};
	};
	const TSharedRef<FRan, ESPMode::ThreadSafe> Helper = MakeShared<FRan, ESPMode::ThreadSafe>();
	const TSharedRef<FRan, ESPMode::ThreadSafe> Engine = MakeShared<FRan, ESPMode::ThreadSafe>();
	uint32 WorkerThread = 0;
	{
		FSuspendRenderingThread Suspend(false);
		TFuture<uint32> Worker = Async(EAsyncExecution::Thread, [Helper, Engine]()
		{
			ENQUEUE_RENDER_COMMAND(VaCuusTestEngineFromWorker)([Engine](FRHICommandListImmediate&)
			{
				Engine->Thread = FPlatformTLS::GetCurrentThreadId();
				Engine->bRanWhileSuspended = GIsRenderingThreadSuspended.Load() != 0;
			});
			VACUUS_ENQUEUE_RENDER_COMMAND_FROM_WORKER(VaCuusTestHelperFromWorker)([Helper](FRHICommandListImmediate&)
			{
				Helper->Thread = FPlatformTLS::GetCurrentThreadId();
				Helper->bOnRenderThread = IsInActualRenderingThread();
				Helper->bRanWhileSuspended = GIsRenderingThreadSuspended.Load() != 0;
			});
			return FPlatformTLS::GetCurrentThreadId();
		});
		WorkerThread = Worker.Get();
		TestEqual(TEXT("The helper's command waits while the render thread is suspended"), int64(Helper->Thread.load()), int64(0));
	}
	FlushRenderingCommands();

	TestTrue(TEXT("The helper's command ran on the render thread"), Helper->bOnRenderThread.load());
	TestFalse(TEXT("The helper's command ran after the suspension ended"), Helper->bRanWhileSuspended.load());
	TestTrue(TEXT("The helper's command did not run on the queuing thread"), Helper->Thread.load() != WorkerThread);
	// The engine behaviour the helper exists for; if a later engine queues this too, the helper is merely redundant
	if (Engine->Thread.load() == WorkerThread)
	{
		AddInfo(TEXT("ENQUEUE_RENDER_COMMAND from a worker ran inline on the worker while the render thread was suspended"));
	}
	else
	{
		AddWarning(TEXT("ENQUEUE_RENDER_COMMAND from a worker no longer runs inline during a suspension; VaCuusRenderCommand.h may be redundant"));
	}
	return true;
}

namespace VaCuusRenderCommandTest
{
	/** What the commands a worker queued did when they ran: how many, where, and in which order. */
	struct FRuns
	{
		std::atomic<int32> Ran{0};
		std::atomic<int32> NotOnRenderThread{0};
		std::atomic<int32> NotOnGameThread{0};
		std::atomic<int32> OutOfOrder{0};
		std::atomic<int32> Last{-1};

		/** Called by command Index (0, 1, 2... in the order they were queued) when it runs. */
		void Record(int32 Index)
		{
			if (!IsInActualRenderingThread())
			{
				++NotOnRenderThread;
			}
			if (!IsInGameThread())
			{
				++NotOnGameThread;
			}
			if (Last.exchange(Index) != Index - 1)
			{
				++OutOfOrder;
			}
			++Ran;
		}
	};

	/** Queues command Index from the calling (worker) thread. */
	void QueueFromWorker(const TSharedRef<FRuns, ESPMode::ThreadSafe>& Runs, int32 Index)
	{
		VACUUS_ENQUEUE_RENDER_COMMAND_FROM_WORKER(VaCuusTestAcrossRestart)([Runs, Index](FRHICommandListImmediate&)
		{
			Runs->Record(Index);
		});
	}

	/** Flushes until Expected commands have run, or about a second has passed. */
	void WaitForRuns(const FRuns& Runs, int32 Expected)
	{
		for (int32 Try = 0; Try < 1000 && Runs.Ran.load() < Expected; ++Try)
		{
			FlushRenderingCommands();
			FPlatformProcess::Sleep(0.001f);
		}
	}
}

/**
 * Commands the UI thread queues while the engine has stopped the render thread run on the new render thread once it
 * is back, in the order they were queued.
 *
 * The crash this pins: the editor stops and recreates the render thread when it creates, resizes or destroys a viewport
 * (FViewport/FSceneViewport RHI updates, SCOPED_SUSPEND_RENDERING_THREAD(true)), so at the start and the end of every PIE
 * session. A render command the UI thread queued while the new render thread had not yet taken the render thread's name
 * asserted in FRenderCommand::GetDesiredThread (seen at the end of a Hellplacer PIE run, in FVaCuusRmlDocumentHost::Shutdown),
 * and one queued while there was no render thread went to the game thread's queue and ran there. Here a worker stands
 * for the UI thread, and the game thread keeps the render thread stopped until the worker has queued everything.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusRenderCommandAcrossRestartTest, "VaCuus.Render.CommandFromWorkerAcrossRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusRenderCommandAcrossRestartTest::RunTest(const FString& Parameters)
{
	using namespace VaCuusRenderCommandTest;
	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("No rendering thread in this run; render commands run on the game thread and there is nothing to restart"));
		return true;
	}
	FlushRenderingCommands();

	static constexpr int32 Count = 16;
	const TSharedRef<FRuns, ESPMode::ThreadSafe> Runs = MakeShared<FRuns, ESPMode::ThreadSafe>();
	{
		FSuspendRenderingThread Restart(/*bRecreateThread=*/true);
		TestFalse(TEXT("The render thread is stopped"), GIsThreadedRendering);
		Async(EAsyncExecution::Thread, [Runs]()
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				QueueFromWorker(Runs, Index);
			}
		}).Get();
		TestEqual(TEXT("No command runs while the render thread is stopped"), Runs->Ran.load(), 0);
	}
	TestTrue(TEXT("The render thread is back"), GIsThreadedRendering);
	WaitForRuns(*Runs, Count);

	TestEqual(TEXT("Every command ran"), Runs->Ran.load(), Count);
	TestEqual(TEXT("Every command ran on the render thread"), Runs->NotOnRenderThread.load(), 0);
	TestEqual(TEXT("The commands ran in the order they were queued"), Runs->OutOfOrder.load(), 0);
	return true;
}

/**
 * A worker queues commands without pause while the game thread stops and restarts the render thread again and again:
 * no assert, every command runs on the render thread, in order. Without the gate this hits the restart's window in which
 * GIsThreadedRendering is already true and the render thread's name is still the game thread's.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusRenderCommandRestartStressTest, "VaCuus.Render.CommandFromWorkerRestartStress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusRenderCommandRestartStressTest::RunTest(const FString& Parameters)
{
	using namespace VaCuusRenderCommandTest;
	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("No rendering thread in this run; render commands run on the game thread and there is nothing to restart"));
		return true;
	}
	FlushRenderingCommands();

	constexpr int32 Restarts = 25;
	const TSharedRef<FRuns, ESPMode::ThreadSafe> Runs = MakeShared<FRuns, ESPMode::ThreadSafe>();
	const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> bStop = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	TFuture<int32> Worker = Async(EAsyncExecution::Thread, [Runs, bStop]()
	{
		int32 Queued = 0;
		while (!bStop->load())
		{
			QueueFromWorker(Runs, Queued++);
			FPlatformProcess::Sleep(0.f);
		}
		return Queued;
	});
	// Every restart below happens with the worker already queuing
	WaitForRuns(*Runs, 1);
	for (int32 Restart = 0; Restart < Restarts; ++Restart)
	{
		FSuspendRenderingThread StopAndStart(/*bRecreateThread=*/true);
	}
	bStop->store(true);
	const int32 Queued = Worker.Get();
	WaitForRuns(*Runs, Queued);

	AddInfo(FString::Printf(TEXT("%d commands queued across %d render thread restarts"), Queued, Restarts));
	TestTrue(TEXT("The worker queued commands"), Queued > 0);
	TestEqual(TEXT("Every command ran"), Runs->Ran.load(), Queued);
	TestEqual(TEXT("Every command ran on the render thread"), Runs->NotOnRenderThread.load(), 0);
	TestEqual(TEXT("The commands ran in the order they were queued"), Runs->OutOfOrder.load(), 0);
	return true;
}

/**
 * While rendering stays on the game thread over several frames (the render thread stopped, as the engine does for a
 * frame to capture the composition graph, or no rendering thread at all), commands a worker queues run on the game
 * thread, in order, within a few frames; and the ones queued before the render thread is back still run in order.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusRenderCommandWithoutRenderThreadTest, "VaCuus.Render.CommandFromWorkerWithoutRenderThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusRenderCommandWithoutRenderThreadTest::RunTest(const FString& Parameters)
{
	using namespace VaCuusRenderCommandTest;
	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("No rendering thread in this run; the editor's own frames run every render command on the game thread"));
		return true;
	}
	FlushRenderingCommands();

	struct FState
	{
		TUniquePtr<FSuspendRenderingThread> Stopped;
		TSharedRef<VaCuusRenderCommandTest::FRuns, ESPMode::ThreadSafe> Runs = MakeShared<VaCuusRenderCommandTest::FRuns, ESPMode::ThreadSafe>();
		int32 Frames = 0;
	};
	static constexpr int32 Count = 8;
	const TSharedRef<FState> State = MakeShared<FState>();
	State->Stopped = MakeUnique<FSuspendRenderingThread>(/*bRecreateThread=*/true);
	const TSharedRef<FRuns, ESPMode::ThreadSafe> Runs = State->Runs;
	Async(EAsyncExecution::Thread, [Runs]()
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			QueueFromWorker(Runs, Index);
		}
	}).Get();

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		// The editor's frames go on, rendering on the game thread, until the commands have run (or 120 frames)
		if (State->Runs->Ran.load() < Count && ++State->Frames < 120)
		{
			return false;
		}
		TestEqual(TEXT("Every command ran within a few frames"), State->Runs->Ran.load(), Count);
		TestEqual(TEXT("Every command ran on the game thread, where render commands run then"), State->Runs->NotOnGameThread.load(), 0);
		TestEqual(TEXT("The commands ran in the order they were queued"), State->Runs->OutOfOrder.load(), 0);
		State->Stopped.Reset();
		TestTrue(TEXT("The render thread is back"), GIsThreadedRendering);
		return true;
	}));
	return true;
}

#endif
