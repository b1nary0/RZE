#pragma once

#include <Utils/UniqueFunction.h>

#include <cstddef>
#include <mutex>
#include <vector>

namespace Threading
{
	// Tasks posted from any thread, run later by one thread in the order they were posted. The owner decides which
	// thread runs them and when (MainThreadDispatcher, an AsyncOperation's posted tasks). Once closed, it drops what's
	// pending and refuses posts until it's opened again.
	class TaskQueue
	{
	public:
		using Task = UniqueFunction<void()>;

	public:
		// Safe to call from any thread. False, and the task is dropped, if the queue is closed.
		bool Post(Task&& task);

		// Runs every task posted before this call, outside the lock, so tasks are free to post more. Tasks posted while
		// running (including by the tasks themselves) wait for the next RunAll(). Returns how many ran.
		size_t RunAll();

		// Drops every pending task without running it, and refuses posts until Open().
		void Close();
		void Open();

	private:
		std::mutex m_mutex;
		std::vector<Task> m_pendingTasks;
		bool m_isClosed = false;
	};
}
