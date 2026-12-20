#include <EngineCore/Threading/MainThreadDispatcher.h>

#include <Utils/DebugUtils/Debug.h>

namespace Threading
{
	void MainThreadDispatcher::Initialize()
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_mainThreadID = std::this_thread::get_id();
		}
		m_tasks.Open();
	}

	void MainThreadDispatcher::ShutDown()
	{
		m_tasks.Close();
	}

	void MainThreadDispatcher::Post(Job::Task&& task)
	{
		// Refused while shut down, as the engine is going away
		m_tasks.Post(std::move(task));
	}

	void MainThreadDispatcher::Drain()
	{
		OPTICK_EVENT();
		AssertExpr(IsMainThread());

		m_tasks.RunAll();
	}

	bool MainThreadDispatcher::IsMainThread() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return std::this_thread::get_id() == m_mainThreadID;
	}
}
