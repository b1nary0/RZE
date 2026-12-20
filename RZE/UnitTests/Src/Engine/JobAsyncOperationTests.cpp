#include <doctest/doctest.h>

#include <EngineCore/Async/AsyncOperationManager.h>
#include <EngineCore/Async/JobAsyncOperation.h>
#include <EngineCore/Threading/JobSystem/JobScheduler.h>
#include <EngineCore/Threading/MainThreadDispatcher.h>

#include <TestWait.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
	// An operation manager of the test's own, and the engine's job scheduler running for it
	struct RunningOperations
	{
		AsyncOperationManager Manager;

		RunningOperations()
		{
			Threading::JobScheduler::Get().Initialize();
			Manager.Initialize();
		}

		~RunningOperations()
		{
			Manager.ShutDown();
			Threading::JobScheduler::Get().ShutDown();
		}

		// Ticks until operation has finished, or gives up (false)
		bool TickUntilFinished(const AsyncOperation& operation)
		{
			return WaitUntil([this, &operation]()
				{
					Manager.Tick();
					return operation.IsFinished();
				});
		}
	};

	// A std::function, as a lambda converts to it but not straight to the operation's Functor
	std::shared_ptr<JobAsyncOperation> MakeOperation(const std::function<bool(AsyncWorkerContext&)>& work)
	{
		return std::make_shared<JobAsyncOperation>("Test job", EAsyncOperationFlags::None, work);
	}
}

TEST_CASE_FIXTURE(RunningOperations, "A job operation runs its work on a worker, which reports progress the main thread sees, and succeeds when it returns true")
{
	std::atomic<bool> release{ false };
	std::atomic<bool> ranOnMainThread{ true };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			ranOnMainThread = Threading::MainThreadDispatcher::Get().IsMainThread();
			context.SetProgress(0.4f);
			context.SetStatusText("Working");
			return WaitUntil([&release]() { return release.load(); });
		});
	Manager.Start(operation);

	CHECK(WaitUntil([this, &operation]()
		{
			Manager.Tick();
			return operation->GetProgress() == 0.4f && operation->GetStatusText() == "Working";
		}));
	CHECK(operation->GetState() == EAsyncOperationState::Running);

	release = true;
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Succeeded);
	CHECK(operation->GetProgress() == 1.0f);
	CHECK_FALSE(ranOnMainThread.load());
}

TEST_CASE_FIXTURE(RunningOperations, "A job operation whose work returns false fails with the error text the work set, or a general one")
{
	const std::shared_ptr<JobAsyncOperation> described = MakeOperation([](AsyncWorkerContext& context)
		{
			context.SetErrorText("The file was locked");
			return false;
		});
	const std::shared_ptr<JobAsyncOperation> undescribed = MakeOperation([](AsyncWorkerContext&) { return false; });
	Manager.Start(described);
	Manager.Start(undescribed);

	REQUIRE(TickUntilFinished(*described));
	REQUIRE(TickUntilFinished(*undescribed));
	CHECK(described->GetState() == EAsyncOperationState::Failed);
	CHECK(described->GetErrorText() == "The file was locked");
	CHECK(undescribed->GetState() == EAsyncOperationState::Failed);
	CHECK(undescribed->GetErrorText() == "Operation failed.");
}

TEST_CASE("A job operation fails without running its work when the job scheduler isn't running, as its job is abandoned")
{
	AsyncOperationManager manager;
	manager.Initialize();

	std::atomic<bool> workRan{ false };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&workRan](AsyncWorkerContext&)
		{
			workRan = true;
			return true;
		});
	manager.Start(operation);
	for (int tick = 0; tick < 10 && !operation->IsFinished(); ++tick)
	{
		manager.Tick();
	}

	CHECK(operation->GetState() == EAsyncOperationState::Failed);
	CHECK(operation->GetErrorText().find("abandoned") != std::string::npos);
	CHECK_FALSE(workRan.load());

	manager.ShutDown();
}

TEST_CASE_FIXTURE(RunningOperations, "A cancel requested on the main thread reaches the running work, and the operation ends cancelled")
{
	std::atomic<bool> workStarted{ false };
	std::atomic<bool> workSawCancel{ false };
	std::atomic<bool> tokenSawCancel{ false };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			workStarted = true;
			workSawCancel = WaitUntil([&context]() { return context.IsCancellationRequested(); });
			tokenSawCancel = context.GetCancellationToken().IsCancellationRequested();
			return false;
		});
	Manager.Start(operation);
	CHECK(WaitUntil([this, &workStarted]()
		{
			Manager.Tick();
			return workStarted.load();
		}));

	operation->RequestCancel();
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Cancelled);
	CHECK(workSawCancel.load());
	CHECK(tokenSawCancel.load());
}

TEST_CASE_FIXTURE(RunningOperations, "Tasks the work posts run on the main thread, in order, before the completion callback, even when the work ends straight after posting")
{
	// Written on the main thread only: by the posted tasks and the callback
	std::vector<std::string> events;
	std::atomic<bool> ranOffMainThread{ false };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			for (int taskIndex = 0; taskIndex < 3; ++taskIndex)
			{
				context.PostToMainThread(Threading::Job::Task([&, taskIndex]()
					{
						if (!Threading::MainThreadDispatcher::Get().IsMainThread())
						{
							ranOffMainThread = true;
						}
						events.push_back("posted " + std::to_string(taskIndex));
					}));
			}
			return true;
		});
	operation->SetOnCompleted(AsyncOperation::CompletionCallback([&events](const AsyncOperation&) { events.push_back("completed"); }));
	Manager.Start(operation);

	// No dispatcher Drain: the posted tasks are the operation's own
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Succeeded);
	CHECK(events == std::vector<std::string>{ "posted 0", "posted 1", "posted 2", "completed" });
	CHECK_FALSE(ranOffMainThread.load());
}

TEST_CASE_FIXTURE(RunningOperations, "A failed operation runs what its work posted before its completion callback")
{
	std::vector<std::string> events;
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&events](AsyncWorkerContext& context)
		{
			context.PostToMainThread(Threading::Job::Task([&events]() { events.push_back("last output"); }));
			context.SetErrorText("The build failed");
			return false;
		});
	operation->SetOnCompleted(AsyncOperation::CompletionCallback([&events](const AsyncOperation&) { events.push_back("completed"); }));
	Manager.Start(operation);

	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Failed);
	CHECK(events == std::vector<std::string>{ "last output", "completed" });
}

TEST_CASE_FIXTURE(RunningOperations, "A cancelled operation runs what its work posted, before and after the cancel, before its completion callback")
{
	std::vector<std::string> events;
	std::atomic<bool> posted{ false };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			context.PostToMainThread(Threading::Job::Task([&events]() { events.push_back("before cancel"); }));
			posted = true;
			WaitUntil([&context]() { return context.IsCancellationRequested(); });
			context.PostToMainThread(Threading::Job::Task([&events]() { events.push_back("after cancel"); }));
			return false;
		});
	operation->SetOnCompleted(AsyncOperation::CompletionCallback([&events](const AsyncOperation&) { events.push_back("completed"); }));
	Manager.Start(operation);
	REQUIRE(WaitUntil([&posted]() { return posted.load(); }));

	operation->RequestCancel();
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Cancelled);
	CHECK(events == std::vector<std::string>{ "before cancel", "after cancel", "completed" });
}

TEST_CASE_FIXTURE(RunningOperations, "Posted tasks run at each tick while the work goes on, and while a cancelled operation waits for it")
{
	std::atomic<int> ranCount{ 0 };
	std::atomic<bool> workSawEachTask{ true };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			// Each post waits for its task to run, which only a tick does while the work is still going
			context.PostToMainThread(Threading::Job::Task([&ranCount]() { ++ranCount; }));
			workSawEachTask = WaitUntil([&ranCount]() { return ranCount.load() == 1; });

			WaitUntil([&context]() { return context.IsCancellationRequested(); });
			context.PostToMainThread(Threading::Job::Task([&ranCount]() { ++ranCount; }));
			workSawEachTask = workSawEachTask && WaitUntil([&ranCount]() { return ranCount.load() == 2; });
			return false;
		});
	Manager.Start(operation);

	CHECK(WaitUntil([this, &ranCount]()
		{
			Manager.Tick();
			return ranCount.load() == 1;
		}));
	CHECK(operation->GetState() == EAsyncOperationState::Running);

	operation->RequestCancel();
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Cancelled);
	CHECK(ranCount.load() == 2);
	CHECK(workSawEachTask.load());
}

TEST_CASE_FIXTURE(RunningOperations, "Idle ticks run posted tasks too")
{
	std::atomic<bool> posted{ false };
	std::atomic<bool> ran{ false };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			context.PostToMainThread(Threading::Job::Task([&ran]() { ran = true; }));
			posted = true;
			return WaitUntil([&ran]() { return ran.load(); });
		});
	Manager.Start(operation);
	REQUIRE(WaitUntil([&posted]() { return posted.load(); }));

	Manager.TickIdle(1.0);
	CHECK(ran.load());
	CHECK_FALSE(operation->IsFinished());

	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Succeeded);
}

TEST_CASE_FIXTURE(RunningOperations, "At shutdown, tasks an operation's work posted are dropped, not run, and its completion callback doesn't fire")
{
	std::atomic<bool> posted{ false };
	bool ran = false;
	bool completed = false;
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			context.PostToMainThread(Threading::Job::Task([&ran]() { ran = true; }));
			posted = true;
			WaitUntil([&context]() { return context.IsCancellationRequested(); });
			return false;
		});
	operation->SetOnCompleted(AsyncOperation::CompletionCallback([&completed](const AsyncOperation&) { completed = true; }));
	Manager.Start(operation);
	REQUIRE(WaitUntil([&posted]() { return posted.load(); }));

	Manager.ShutDown();
	CHECK_FALSE(ran);
	CHECK_FALSE(completed);
}
