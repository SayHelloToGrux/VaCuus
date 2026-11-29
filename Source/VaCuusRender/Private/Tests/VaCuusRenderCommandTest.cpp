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
 * The crash this pins: at the end of a PIE session the editor suspends the render thread around
 * garbage collection (FSuspendRenderingThread), and IsInRenderingThread() is then true on every
 * thread, so ENQUEUE_RENDER_COMMAND from the UI thread ran the view's release inline on the UI
 * thread; FVaCuusReplayRenderer::PublishCensus asserted IsInRenderingThread() once the suspension
 * ended mid-command. Here a worker thread stands for the UI thread, and the suspension is held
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

#endif
