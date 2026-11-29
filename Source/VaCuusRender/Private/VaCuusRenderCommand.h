// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"
#include "RenderingThread.h"

/**
 * ENQUEUE_RENDER_COMMAND for the VaCuus UI thread, or any thread that is neither the game
 * thread nor the render thread. On UE 4.27 the command always goes to the render thread's own
 * task queue, in order with the other commands the calling thread queued; it never runs on the
 * calling thread.
 *
 * Why not ENQUEUE_RENDER_COMMAND there: 4.27's EnqueueUniqueRenderCommand runs the command
 * inline on the calling thread whenever IsInRenderingThread() is true, and IsInRenderingThread()
 * is true on EVERY thread while the game thread holds the render thread suspended
 * (GIsRenderingThreadSuspended, FSuspendRenderingThread; the editor does it around garbage
 * collection, e.g. in EndPlayMap) and while there is no rendering thread at all
 * (Core/Private/HAL/ThreadingBase.cpp, IsInRenderingThread). A UI-thread command then ran on the
 * UI thread, concurrently with the game thread's own rendering work, and its render-thread checks
 * fired once the suspension ended mid-command: FVaCuusReplayRenderer::PublishCensus asserted
 * IsInRenderingThread() when a view was removed at the end of a PIE session. Queued here, a
 * command waits out the suspension and runs on the render thread when it resumes. Without a
 * rendering thread the render thread's queue is the game thread's (ENamedThreads::GetRenderThread),
 * so the command runs where render commands run then, instead of beside them on the UI thread.
 *
 * On the game thread (the UI thread's inline fallback, FVaCuusUIThread::StartInline) this is
 * ENQUEUE_RENDER_COMMAND: running inline there while the render thread is suspended is the
 * engine's own design. UE 5 reworked the render command path; there this is ENQUEUE_RENDER_COMMAND
 * until that path is checked the same way.
 */
template<typename TSTR, typename LAMBDA>
FORCEINLINE void VaCuusEnqueueRenderCommandFromWorker(LAMBDA&& Lambda)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	if (!IsInGameThread())
	{
		TGraphTask<TEnqueueUniqueRenderCommandType<TSTR, LAMBDA>>::CreateTask().ConstructAndDispatchWhenReady(Forward<LAMBDA>(Lambda));
		return;
	}
#endif
	EnqueueUniqueRenderCommand<TSTR>(Forward<LAMBDA>(Lambda));
}

/** Used like ENQUEUE_RENDER_COMMAND(Type)(Lambda), from the UI thread; see VaCuusEnqueueRenderCommandFromWorker. */
#define VACUUS_ENQUEUE_RENDER_COMMAND_FROM_WORKER(Type) \
	struct Type##Name \
	{ \
		static const char* CStr() { return #Type; } \
		static const TCHAR* TStr() { return TEXT(#Type); } \
	}; \
	VaCuusEnqueueRenderCommandFromWorker<Type##Name>
