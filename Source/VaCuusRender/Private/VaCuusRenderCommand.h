// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"
#include "RenderingThread.h"
#include "Templates/Function.h"

#if UE_VERSION_OLDER_THAN(5, 0, 0)
/**
 * The way render commands of the VaCuus UI thread (or any thread that is neither the game thread nor the render thread)
 * reach the render thread on UE 4.27. See VaCuusEnqueueRenderCommandFromWorker.
 */
namespace VaCuusWorkerRenderCommands
{
	/** Game thread, VaCuusRender's StartupModule: starts following the render thread's lifetime. */
	void Startup();

	/**
	 * Game thread, VaCuusRender's ShutdownModule (after VaCuus has stopped the UI thread): runs the commands still
	 * waiting for a render thread (at engine exit the render thread has already stopped and the RHI is still up),
	 * then stops following the render thread.
	 */
	void Shutdown();

	/** Any thread but the game thread: queues Command for the render thread. */
	void Enqueue(TUniqueFunction<void(FRHICommandListImmediate&)>&& Command);
}
#endif

/**
 * ENQUEUE_RENDER_COMMAND for the VaCuus UI thread, or any thread that is neither the game thread nor the render thread.
 * On UE 4.27 the command runs on the render thread (or, with no rendering thread, on the game thread), in order with the
 * other commands the calling thread queued; it never runs on the calling thread.
 *
 * Why not ENQUEUE_RENDER_COMMAND there. 4.27 lets only the game thread queue render commands, because the game thread
 * changes what "the render thread" is:
 * - It SUSPENDS it (FSuspendRenderingThread(false), GIsRenderingThreadSuspended). IsInRenderingThread() is then true on
 *   every thread, and EnqueueUniqueRenderCommand runs the command inline on the calling thread. A UI-thread command ran
 *   beside the game thread's rendering work and failed its render-thread checks once the suspension ended
 *   (FVaCuusReplayRenderer::PublishCensus asserted IsInRenderingThread() when a view was removed).
 * - It STOPS and RECREATES it (SCOPED_SUSPEND_RENDERING_THREAD(true)) whenever a viewport's RHI is created, resized or
 *   released (FViewport::InitRHI/ReleaseRHI, FSceneViewport::UpdateViewportRHI), so at the start and the end of every
 *   PIE session. While it is stopped the game thread is the render thread (ENamedThreads::GetRenderThread()), and a
 *   command queued then ran on the game thread. In StartRenderingThread, GIsThreadedRendering is already true before
 *   the new thread has taken the render thread's name, and a command queued in that window asserts in
 *   FRenderCommand::GetDesiredThread: it killed a Hellplacer test run in FVaCuusRmlDocumentHost::Shutdown at the end of
 *   PIE. The first assert also sets GIsCriticalError, so the game thread's GC then deleted a render target whose
 *   release had been skipped ("Tried to delete on non-render thread, PooledRT MipGeneration").
 *
 * So the render thread itself says when it may take commands: from its PostRenderingThreadCreated broadcast, made after
 * it has taken the render thread's name, until its PreRenderingThreadDestroyed broadcast. In between, a command goes
 * straight into the render thread's own task queue, and a suspension only makes it wait. Outside, the command waits in
 * VaCuus's own queue: the next render thread queues the waiting commands behind whatever is still in its task queue, so
 * their order holds. When rendering stays on the game thread (no rendering thread at all), the game thread runs the
 * waiting commands once a frame (a FlushRenderingCommands does not run them), where render commands run then.
 *
 * What this cannot close: the engine gives no signal when StopRenderingThread BEGINS, only when the old thread is done.
 * A command queued after StopRenderingThread's last flush and before PreRenderingThreadDestroyed still enters the old
 * thread's task queue. It either runs there before the thread quits (the game thread is blocked in StopRenderingThread
 * then; with an RHI thread, its RHI work may come after the RHI thread has handed back its ownership), or it stays in
 * the queue and is the first thing the next render thread runs. With no next render thread (engine exit, rendering
 * switched to the game thread) it never runs, and the commands waiting behind it then wait for good unless Shutdown
 * runs them.
 *
 * On the game thread (the UI thread's inline fallback, FVaCuusUIThread::StartInline) this is ENQUEUE_RENDER_COMMAND:
 * the game thread queuing render commands is the engine's own design. UE 5 reworked the render command path; there this
 * is ENQUEUE_RENDER_COMMAND until that path is checked the same way.
 */
template<typename TSTR, typename LAMBDA>
FORCEINLINE void VaCuusEnqueueRenderCommandFromWorker(LAMBDA&& Lambda)
{
#if UE_VERSION_OLDER_THAN(5, 0, 0)
	if (!IsInGameThread())
	{
		VaCuusWorkerRenderCommands::Enqueue(TUniqueFunction<void(FRHICommandListImmediate&)>(Forward<LAMBDA>(Lambda)));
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
