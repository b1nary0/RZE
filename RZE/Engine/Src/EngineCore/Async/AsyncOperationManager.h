#pragma once

#include <memory>
#include <vector>

#include <EngineCore/Async/AsyncOperation.h>
#include <EngineCore/Async/AsyncOperationFilter.h>

#include <Utils/PrimitiveDefs.h>

class AsyncFrameBudget;

// Owns and drives every in-flight AsyncOperation. Main thread only.
//
// Each frame, foreground operations are ticked first, oldest first, sharing one budget. Background operations
// (EAsyncOperationFlags::Background) are ticked after them with a smaller budget of their own and whatever render
// command memory the foreground left, so they always make some progress but never take much of a frame.
//
// When a frame has spare time before the next one is due, TickIdle() gives the running operations some of it, foreground
// first. It runs after the frame is handed to the renderer, so what it records goes out with the next frame, and that
// frame's Tick() gets what's left of its allowance.
//
// Lifecycle of an operation:
//   Start() -> OnStart()
//   Tick()  -> every operation's posted tasks (AsyncOperation::PostToMainThread) first, before the frame's budgets start
//              timing, finishing operations' too
//           -> OnTick(budget) each frame until the operation calls Complete()/Fail() or is cancelled
//           -> once no worker jobs are outstanding: the tasks they posted last, OnFinished(state), completion callback,
//              OnCleanup(), operation released
//   TickIdle() runs every operation's posted tasks too, before its budget starts timing.
class AsyncOperationManager
{
public:
	static constexpr double k_defaultFrameBudgetMS = 8.0;
	// Background operations' main-thread time each frame, on top of the foreground's
	static constexpr double k_backgroundFrameBudgetMS = 2.0;
	// Background operations get this fraction of the upload allowance, on top of the foreground's
	static constexpr size_t k_backgroundUploadBudgetDivisor = 4;

public:
	AsyncOperationManager();
	~AsyncOperationManager();

public:
	void Initialize();

	// Cancels all operations and blocks until their worker jobs have finished. Completion callbacks are not fired.
	void ShutDown();

	// Once per frame, before the frame is built
	void Tick();
	// With the frame's spare time, after it's handed to the renderer: runs every operation's posted tasks and ticks the
	// running ones again with an idle budget of timeMS (AsyncFrameBudget::IsIdle). Operations only get more time here;
	// finishing them, their callbacks and starting new ones stay in Tick().
	void TickIdle(double timeMS);

public:
	void Start(const std::shared_ptr<AsyncOperation>& operation);

	bool HasBlockingOperation() const;
	// The oldest running operation flagged as Blocking, or nullptr.
	const AsyncOperation* GetBlockingOperation() const;
	// The running operations the visibility filter matches, oldest first, e.g. for a progress display. Shared so the
	// caller can keep watching one after it finishes, or cancel it.
	std::vector<std::shared_ptr<AsyncOperation>> GetVisibleOperations() const;
	// Every running operation, oldest first, whatever the filter
	std::vector<std::shared_ptr<AsyncOperation>> GetRunningOperations() const;

	// Which operations GetVisibleOperations gives; the engine sets it from Engine.ini's [BackgroundTasks] at start-up
	const AsyncOperationFilter& GetVisibilityFilter() const { return m_visibilityFilter; }
	void SetVisibilityFilter(const AsyncOperationFilter& filter) { m_visibilityFilter = filter; }

	// Main-thread time and GPU upload allowance shared by the foreground operations each frame. Background operations
	// get k_backgroundFrameBudgetMS and a share of the uploads on top.
	void SetFrameBudget(double timeBudgetMS, size_t uploadBudgetBytes);
	double GetFrameBudgetMS() const { return m_frameBudgetMS; }
	size_t GetUploadBudgetBytes() const { return m_uploadBudgetBytes; }

private:
	// The render command arena and uploads left for this frame, less what idle ticks before it used
	AsyncFrameBudget CreateFrameBudget(double timeBudgetMS, bool isIdle) const;
	// Runs every operation's posted tasks, before a budget is created, so their time isn't the operations' budget
	void RunPostedTasks();
	// Ticks the foreground or the background operations, removing those that are done
	void TickOperations(bool background, AsyncFrameBudget& budget);
	// Ticks the foreground or the background operations that are still running, and nothing else
	void TickRunningOperations(bool background, AsyncFrameBudget& budget);
	void StartInternal(const std::shared_ptr<AsyncOperation>& operation);
	// Returns true once the operation has finished and been cleaned up, so it can be removed
	bool TickOperation(AsyncOperation& operation, AsyncFrameBudget& budget);

private:
	// Started and not yet finished
	std::vector<std::shared_ptr<AsyncOperation>> m_operations;
	std::vector<std::shared_ptr<AsyncOperation>> m_pendingStarts;

	AsyncOperationFilter m_visibilityFilter;

	double m_frameBudgetMS;
	size_t m_uploadBudgetBytes;
	size_t m_arenaBytesConsumedLastFrame = 0;
	// What idle ticks used since the last Tick(), all of it part of the frame that Tick() starts
	size_t m_idleArenaBytesConsumed = 0;
	size_t m_idleUploadBytesConsumed = 0;

	bool m_isTicking = false;
	bool m_isShutDown = false;
};
