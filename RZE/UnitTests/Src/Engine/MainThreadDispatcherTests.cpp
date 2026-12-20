#include <doctest/doctest.h>

#include <EngineCore/Threading/MainThreadDispatcher.h>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

// The dispatcher is the engine's own (TestMain initializes it on this thread), so these tests use it as it is and leave
// it empty and running.

namespace
{
	// Starts and ends the test with nothing pending, dropping what earlier tests left rather than running it
	struct ClearDispatcher
	{
		Threading::MainThreadDispatcher& Dispatcher = Threading::MainThreadDispatcher::Get();

		ClearDispatcher() { Clear(); }
		~ClearDispatcher() { Clear(); }

		void Clear()
		{
			Dispatcher.ShutDown();
			Dispatcher.Initialize();
		}
	};
}

TEST_CASE_FIXTURE(ClearDispatcher, "Posted tasks run on Drain, in the order they were posted, once each")
{
	std::vector<int> order;
	for (int taskIndex = 0; taskIndex < 5; ++taskIndex)
	{
		Dispatcher.Post(Threading::Job::Task([&order, taskIndex]() { order.push_back(taskIndex); }));
	}
	CHECK(order.empty());

	Dispatcher.Drain();
	CHECK(order == std::vector<int>{ 0, 1, 2, 3, 4 });

	Dispatcher.Drain();
	CHECK(order.size() == 5);
}

TEST_CASE_FIXTURE(ClearDispatcher, "A task posted while draining runs at the next Drain, not this one")
{
	Threading::MainThreadDispatcher& dispatcher = Dispatcher;
	std::vector<int> order;
	dispatcher.Post(Threading::Job::Task([&order, &dispatcher]()
		{
			order.push_back(1);
			dispatcher.Post(Threading::Job::Task([&order]() { order.push_back(3); }));
		}));
	dispatcher.Post(Threading::Job::Task([&order]() { order.push_back(2); }));

	dispatcher.Drain();
	CHECK(order == std::vector<int>{ 1, 2 });

	dispatcher.Drain();
	CHECK(order == std::vector<int>{ 1, 2, 3 });
}

TEST_CASE_FIXTURE(ClearDispatcher, "Tasks posted from several threads each run once, each thread's in its own order")
{
	constexpr int k_threadCount = 4;
	constexpr int k_postsPerThread = 200;

	// Written only on this thread, by Drain; the mutex is there in case a task runs anywhere else
	std::mutex ranMutex;
	std::vector<std::vector<int>> ranByThread(k_threadCount);
	std::atomic<bool> ranOffMainThread{ false };

	std::vector<std::thread> posters;
	for (int threadIndex = 0; threadIndex < k_threadCount; ++threadIndex)
	{
		posters.emplace_back([&, threadIndex]()
			{
				for (int postIndex = 0; postIndex < k_postsPerThread; ++postIndex)
				{
					Dispatcher.Post(Threading::Job::Task([&, threadIndex, postIndex]()
						{
							if (!Dispatcher.IsMainThread())
							{
								ranOffMainThread = true;
							}
							std::lock_guard<std::mutex> lock(ranMutex);
							ranByThread[threadIndex].push_back(postIndex);
						}));
				}
			});
	}
	for (std::thread& poster : posters)
	{
		poster.join();
	}

	Dispatcher.Drain();

	CHECK_FALSE(ranOffMainThread.load());
	for (const std::vector<int>& ran : ranByThread)
	{
		REQUIRE(ran.size() == static_cast<size_t>(k_postsPerThread));
		for (int postIndex = 0; postIndex < k_postsPerThread; ++postIndex)
		{
			CHECK(ran[postIndex] == postIndex);
		}
	}
}

TEST_CASE_FIXTURE(ClearDispatcher, "ShutDown drops pending tasks and ignores posts until Initialize")
{
	int ranCount = 0;
	Dispatcher.Post(Threading::Job::Task([&ranCount]() { ++ranCount; }));

	Dispatcher.ShutDown();
	Dispatcher.Post(Threading::Job::Task([&ranCount]() { ++ranCount; }));
	Dispatcher.Drain();
	CHECK(ranCount == 0);

	Dispatcher.Initialize();
	Dispatcher.Drain();
	CHECK(ranCount == 0);

	Dispatcher.Post(Threading::Job::Task([&ranCount]() { ++ranCount; }));
	Dispatcher.Drain();
	CHECK(ranCount == 1);
}

TEST_CASE_FIXTURE(ClearDispatcher, "IsMainThread is true only on the thread that initialized the dispatcher")
{
	CHECK(Dispatcher.IsMainThread());

	bool isMainThreadElsewhere = true;
	std::thread other([this, &isMainThreadElsewhere]() { isMainThreadElsewhere = Dispatcher.IsMainThread(); });
	other.join();
	CHECK_FALSE(isMainThreadElsewhere);
}
