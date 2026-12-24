#include <EngineCore/Threading/MainThreadDispatcher.h>

#include <Utils/DebugUtils/Debug.h>
#include <Utils/Threading.h>

namespace Threading
{
	void MainThreadDispatcher::Initialize()
	{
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
}
