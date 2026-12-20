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

TEST_CASE_FIXTURE(RunningOperations, "A task the work posts to the main thread runs there, at a Drain")
{
	Threading::MainThreadDispatcher& dispatcher = Threading::MainThreadDispatcher::Get();
	// Drops what earlier tests left rather than running it
	dispatcher.ShutDown();
	dispatcher.Initialize();

	std::atomic<bool> postedRan{ false };
	std::atomic<bool> postedRanOnMainThread{ false };
	const std::shared_ptr<JobAsyncOperation> operation = MakeOperation([&](AsyncWorkerContext& context)
		{
			context.PostToMainThread(Threading::Job::Task([&]()
				{
					postedRanOnMainThread = Threading::MainThreadDispatcher::Get().IsMainThread();
					postedRan = true;
				}));
			return true;
		});
	Manager.Start(operation);
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Succeeded);

	dispatcher.Drain();
	CHECK(postedRan.load());
	CHECK(postedRanOnMainThread.load());
}
