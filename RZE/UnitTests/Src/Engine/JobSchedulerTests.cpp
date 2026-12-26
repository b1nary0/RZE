#include <doctest/doctest.h>

#include <EngineCore/Threading/JobSystem/JobScheduler.h>

#include <TestWait.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

TEST_CASE("Workers get the hardware threads that aren't dedicated or spare (4 to 16 workers)")
{
	using Threading::JobScheduler;

	// One spare for the rest of the system
	constexpr U32 k_reserved = static_cast<U32>(Threading::EDedicatedThread::Count) + 1;
	CHECK(JobScheduler::ComputeWorkerCount(4 + k_reserved) == 4);
	CHECK(JobScheduler::ComputeWorkerCount(6 + k_reserved) == 6);
	CHECK(JobScheduler::ComputeWorkerCount(15 + k_reserved) == 15);
	CHECK(JobScheduler::ComputeWorkerCount(16 + k_reserved) == 16);
	// Few hardware threads, or an unknown number
	CHECK(JobScheduler::ComputeWorkerCount(4) == 4);
	CHECK(JobScheduler::ComputeWorkerCount(1) == 4);
	CHECK(JobScheduler::ComputeWorkerCount(0) == 4);
	// Many
	CHECK(JobScheduler::ComputeWorkerCount(64) == 16);

	JobScheduler& scheduler = JobScheduler::Get();
	scheduler.Initialize();
	CHECK(scheduler.GetWorkerCount() == JobScheduler::ComputeWorkerCount(std::thread::hardware_concurrency()));
	scheduler.ShutDown();
}

TEST_CASE("A given worker count replaces the machine's (2 to 16 workers)")
{
	Threading::JobScheduler& scheduler = Threading::JobScheduler::Get();

	const auto startedWith = [&scheduler](U32 workerCount)
		{
			scheduler.Initialize(workerCount);
			const U32 started = scheduler.GetWorkerCount();
			scheduler.ShutDown();
			return started;
		};
	CHECK(startedWith(5) == 5);
	CHECK(startedWith(2) == 2);
	CHECK(startedWith(1) == 2);
	CHECK(startedWith(100) == 16);
	CHECK(startedWith(0) == Threading::JobScheduler::ComputeWorkerCount(std::thread::hardware_concurrency()));

	// The fewest still leaves a worker for each lane
	scheduler.Initialize(1);
	CHECK(scheduler.GetMaxActiveBackgroundJobs() == 1);
	scheduler.ShutDown();
}

TEST_CASE("Background jobs never take every worker, so a foreground job still runs while they're busy")
{
	Threading::JobScheduler& scheduler = Threading::JobScheduler::Get();
	scheduler.Initialize();

	const U32 maxBackground = scheduler.GetMaxActiveBackgroundJobs();
	CHECK(maxBackground == scheduler.GetWorkerCount() / 2);

	std::atomic<bool> releaseBackground{ false };
	std::atomic<U32> runningBackground{ 0 };
	std::atomic<U32> mostRunningBackground{ 0 };

	// More than the lane can run at once
	const U32 backgroundJobCount = maxBackground + 2;
	for (U32 jobIndex = 0; jobIndex < backgroundJobCount; ++jobIndex)
	{
		scheduler.PushJob(Threading::Job::Task([&]()
			{
				const U32 running = ++runningBackground;
				U32 most = mostRunningBackground.load();
				while (running > most && !mostRunningBackground.compare_exchange_weak(most, running))
				{
				}

				while (!releaseBackground.load())
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				--runningBackground;
			}), Threading::EJobLane::Background);
	}

	CHECK(WaitUntil([&]() { return runningBackground.load() == maxBackground; }));
	// Give any worker that shouldn't take one the chance to
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	CHECK(mostRunningBackground.load() == maxBackground);

	std::atomic<bool> foregroundRan{ false };
	const Threading::JobHandle foreground = scheduler.PushJob(Threading::Job::Task([&]() { foregroundRan = true; }));
	CHECK(WaitUntil([&]() { return foreground.IsComplete(); }));
	CHECK(foregroundRan.load());

	releaseBackground = true;
	scheduler.WaitForIdle();
	CHECK(runningBackground.load() == 0);
	CHECK(mostRunningBackground.load() == maxBackground);

	scheduler.ShutDown();
}

TEST_CASE("ShutDown abandons queued jobs without running them, and returns once the running ones finish")
{
	Threading::JobScheduler& scheduler = Threading::JobScheduler::Get();
	scheduler.Initialize();

	const U32 workerCount = scheduler.GetWorkerCount();

	// Every worker held until released, so whatever is pushed next stays queued
	std::atomic<bool> releaseRunning{ false };
	std::atomic<U32> runningCount{ 0 };
	std::vector<Threading::JobHandle> running;
	for (U32 jobIndex = 0; jobIndex < workerCount; ++jobIndex)
	{
		running.push_back(scheduler.PushJob(Threading::Job::Task([&]()
			{
				++runningCount;
				while (!releaseRunning.load())
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			})));
	}
	CHECK(WaitUntil([&]() { return runningCount.load() == workerCount; }));

	std::atomic<U32> queuedRanCount{ 0 };
	std::vector<Threading::JobHandle> queued;
	for (U32 jobIndex = 0; jobIndex < 3; ++jobIndex)
	{
		queued.push_back(scheduler.PushJob(Threading::Job::Task([&]() { ++queuedRanCount; })));
		queued.push_back(scheduler.PushJob(Threading::Job::Task([&]() { ++queuedRanCount; }), Threading::EJobLane::Background));
	}
	CHECK(scheduler.GetQueueSize() == queued.size());

	// ShutDown waits for the running jobs, so it's called from another thread while they're held
	std::atomic<bool> hasShutDown{ false };
	std::thread shutDownThread([&]()
		{
			scheduler.ShutDown();
			hasShutDown = true;
		});

	// The queues are emptied before it waits
	CHECK(WaitUntil([&]() { return scheduler.GetQueueSize() == 0; }));
	for (const Threading::JobHandle& handle : queued)
	{
		CHECK(handle.IsComplete());
		CHECK(handle.WasAbandoned());
	}
	for (const Threading::JobHandle& handle : running)
	{
		CHECK_FALSE(handle.IsComplete());
	}
	CHECK_FALSE(hasShutDown.load());

	releaseRunning = true;
	shutDownThread.join();

	CHECK(hasShutDown.load());
	for (const Threading::JobHandle& handle : running)
	{
		CHECK(handle.IsComplete());
		CHECK_FALSE(handle.WasAbandoned());
	}
	CHECK(queuedRanCount.load() == 0);

	// Waiting on an abandoned job returns straight away. Wait has no time limit, so only if it was abandoned at all.
	if (queued.front().WasAbandoned())
	{
		scheduler.Wait(queued.front());
	}
}

TEST_CASE("A job pushed while the scheduler isn't running is abandoned, and a restarted scheduler runs jobs again")
{
	Threading::JobScheduler& scheduler = Threading::JobScheduler::Get();

	std::atomic<bool> beforeStartRan{ false };
	const Threading::JobHandle beforeStart = scheduler.PushJob(Threading::Job::Task([&]() { beforeStartRan = true; }));
	CHECK(beforeStart.IsComplete());
	CHECK(beforeStart.WasAbandoned());

	scheduler.Initialize();
	scheduler.ShutDown();
	scheduler.Initialize();

	std::atomic<bool> afterRestartRan{ false };
	const Threading::JobHandle afterRestart = scheduler.PushJob(Threading::Job::Task([&]() { afterRestartRan = true; }));
	CHECK(WaitUntil([&afterRestart]() { return afterRestart.IsComplete(); }));
	CHECK(afterRestartRan.load());
	CHECK_FALSE(afterRestart.WasAbandoned());

	scheduler.ShutDown();

	std::atomic<bool> afterShutDownRan{ false };
	const Threading::JobHandle afterShutDown = scheduler.PushJob(Threading::Job::Task([&]() { afterShutDownRan = true; }));
	CHECK(afterShutDown.WasAbandoned());
	CHECK_FALSE(beforeStartRan.load());
	CHECK_FALSE(afterShutDownRan.load());
}

TEST_CASE("WaitForIdle returns once both lanes are empty and no job is running, jobs pushed by jobs included")
{
	Threading::JobScheduler& scheduler = Threading::JobScheduler::Get();
	scheduler.Initialize();

	constexpr U32 k_jobsPerLane = 6;
	std::atomic<U32> finishedCount{ 0 };
	for (U32 jobIndex = 0; jobIndex < k_jobsPerLane; ++jobIndex)
	{
		scheduler.PushJob(Threading::Job::Task([&]()
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
				++finishedCount;
			}));
		scheduler.PushJob(Threading::Job::Task([&]()
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
				++finishedCount;
			}), Threading::EJobLane::Background);
	}

	// Queues a job in the other lane as it ends, so the scheduler is never idle in between
	std::atomic<bool> followUpRan{ false };
	scheduler.PushJob(Threading::Job::Task([&]()
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			scheduler.PushJob(Threading::Job::Task([&]()
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(5));
					followUpRan = true;
				}), Threading::EJobLane::Background);
		}));

	scheduler.WaitForIdle();
	CHECK(finishedCount.load() == 2 * k_jobsPerLane);
	CHECK(followUpRan.load());
	CHECK(scheduler.GetQueueSize() == 0);

	scheduler.ShutDown();
}
