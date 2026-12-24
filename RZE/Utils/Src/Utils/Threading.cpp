#include <Utils/Threading.h>

#include <Utils/DebugUtils/Debug.h>

#include <atomic>
#include <thread>

namespace
{
	// A default id names no thread, so IsMainThread is false everywhere until it's set
	std::atomic<std::thread::id> s_mainThreadID;
	static_assert(std::atomic<std::thread::id>::is_always_lock_free, "The main-thread check must not take a lock");
}

namespace Threading
{
	void SetMainThread()
	{
		const std::thread::id current = std::this_thread::get_id();
		std::thread::id recorded;
		// Release, so a thread that sees the id also sees what the main thread did before setting it
		if (!s_mainThreadID.compare_exchange_strong(recorded, current, std::memory_order_acq_rel))
		{
			AssertMsg(recorded == current, "SetMainThread: the main thread is already another thread");
		}
	}

	bool IsMainThread()
	{
		return s_mainThreadID.load(std::memory_order_acquire) == std::this_thread::get_id();
	}
}
