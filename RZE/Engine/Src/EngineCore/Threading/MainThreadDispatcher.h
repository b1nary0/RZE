#pragma once

#include <EngineCore/Threading/Threading.h>
#include <EngineCore/Threading/TaskQueue.h>
#include <EngineCore/Threading/JobSystem/Job.h>

namespace Threading
{
	// Lets any thread schedule work to run on the main thread. Posted tasks are executed in
	// submission order at the start of the next frame (see RZE_Engine::PreUpdate). Work for an AsyncOperation is posted
	// to the operation instead (AsyncOperation::PostToMainThread), so it runs before the operation finishes.
	class MainThreadDispatcher
	{
	public:
		static MainThreadDispatcher& Get()
		{
			static MainThreadDispatcher dispatcher;
			return dispatcher;
		}

	public:
		// Must be called from the main thread; records its thread id.
		void Initialize();

		// Discards anything still pending and rejects further posts, until Initialize().
		void ShutDown();

	public:
		// Safe to call from any thread.
		void Post(Job::Task&& task);

		// Main thread only. Runs every task that was posted before this call. Tasks posted while
		// draining (including by the tasks themselves) run on the next Drain().
		void Drain();

		bool IsMainThread() const;

	private:
		MainThreadDispatcher() = default;

	private:
		// Closed while shut down
		TaskQueue m_tasks;
		// Guards the thread id
		mutable std::mutex m_mutex;
		std::thread::id m_mainThreadID;
	};
}
