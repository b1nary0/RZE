#include <EngineCore/Threading/TaskQueue.h>

namespace Threading
{
	bool TaskQueue::Post(Job::Task&& task)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_isClosed)
		{
			return false;
		}

		m_pendingTasks.emplace_back(std::move(task));
		return true;
	}

	size_t TaskQueue::RunAll()
	{
		std::vector<Job::Task> tasksToRun;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			tasksToRun.swap(m_pendingTasks);
		}

		for (Job::Task& task : tasksToRun)
		{
			task.Call();
		}
		return tasksToRun.size();
	}

	void TaskQueue::Close()
	{
		std::vector<Job::Task> tasksToDrop;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_isClosed = true;
			tasksToDrop.swap(m_pendingTasks);
		}
		// Destroyed outside the lock, so a capture whose destructor posts is refused rather than deadlocking
	}

	void TaskQueue::Open()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_isClosed = false;
	}
}
