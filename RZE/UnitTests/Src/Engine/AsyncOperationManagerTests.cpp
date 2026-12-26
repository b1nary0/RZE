#include <doctest/doctest.h>

#include <EngineCore/Async/AsyncFrameBudget.h>
#include <EngineCore/Async/AsyncOperation.h>
#include <EngineCore/Async/AsyncOperationManager.h>

#include <Utils/Memory/MemoryUtils.h>

#include <TestOperation.h>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{
	std::vector<std::string> GetNames(const std::vector<std::shared_ptr<AsyncOperation>>& operations)
	{
		std::vector<std::string> names;
		for (const std::shared_ptr<AsyncOperation>& operation : operations)
		{
			names.push_back(operation->GetName());
		}
		return names;
	}
}

TEST_CASE("Running operations the filter matches are visible, oldest first, and every running one is reported")
{
	AsyncOperationManager manager;
	manager.Initialize();

	std::shared_ptr<TestOperation> shown = std::make_shared<TestOperation>("Shown", EAsyncOperationFlags::None);
	std::shared_ptr<TestOperation> subStep = std::make_shared<TestOperation>("SubStep", EAsyncOperationFlags::SubStep);
	std::shared_ptr<TestOperation> background = std::make_shared<TestOperation>("Background", EAsyncOperationFlags::Background);
	manager.Start(shown);
	manager.Start(subStep);
	manager.Start(background);
	manager.Tick();

	// Everything shows until the filter says otherwise
	CHECK(GetNames(manager.GetVisibleOperations()) == std::vector<std::string>{ "Shown", "SubStep", "Background" });

	AsyncOperationFilter filter;
	filter.ShowSubSteps = false;
	manager.SetVisibilityFilter(filter);
	CHECK(GetNames(manager.GetVisibleOperations()) == std::vector<std::string>{ "Shown", "Background" });
	CHECK(GetNames(manager.GetRunningOperations()) == std::vector<std::string>{ "Shown", "SubStep", "Background" });

	shown->Succeed();
	manager.Tick();
	CHECK(GetNames(manager.GetVisibleOperations()) == std::vector<std::string>{ "Background" });
	CHECK(GetNames(manager.GetRunningOperations()) == std::vector<std::string>{ "SubStep", "Background" });

	manager.ShutDown();
}

TEST_CASE("Foreground operations are ticked before background ones, whichever started first")
{
	AsyncOperationManager manager;
	manager.Initialize();

	std::vector<std::string> tickOrder;
	manager.Start(std::make_shared<TestOperation>("Background", EAsyncOperationFlags::Background,
		[&tickOrder](AsyncFrameBudget&) { tickOrder.push_back("Background"); }));
	manager.Start(std::make_shared<TestOperation>("Foreground", EAsyncOperationFlags::None,
		[&tickOrder](AsyncFrameBudget&) { tickOrder.push_back("Foreground"); }));

	manager.Tick();
	CHECK(tickOrder == std::vector<std::string>{ "Foreground", "Background" });

	manager.ShutDown();
}

TEST_CASE("A foreground operation that spends its whole budget doesn't stop background ones moving")
{
	AsyncOperationManager manager;
	manager.Initialize();
	manager.SetFrameBudget(1.0, 1024);

	bool foregroundRanOut = false;
	bool backgroundCouldWork = false;
	manager.Start(std::make_shared<TestOperation>("Foreground", EAsyncOperationFlags::None,
		[&foregroundRanOut](AsyncFrameBudget& budget)
		{
			while (budget.TryConsume(ResourceFinalizeCost()))
			{
			}
			foregroundRanOut = budget.IsExhausted();
		}));
	manager.Start(std::make_shared<TestOperation>("Background", EAsyncOperationFlags::Background,
		[&backgroundCouldWork](AsyncFrameBudget& budget)
		{
			backgroundCouldWork = !budget.IsExhausted() && budget.TryConsume(ResourceFinalizeCost());
		}));

	manager.Tick();
	CHECK(foregroundRanOut);
	CHECK(backgroundCouldWork);

	manager.ShutDown();
}

TEST_CASE("Idle ticks give running operations more time, foreground first, with an idle budget")
{
	AsyncOperationManager manager;
	manager.Initialize();

	std::vector<std::string> ticks;
	const auto recordTick = [&ticks](const char* name)
	{
		return [&ticks, name](AsyncFrameBudget& budget) { ticks.push_back(std::string(name) + (budget.IsIdle() ? " idle" : "")); };
	};
	manager.Start(std::make_shared<TestOperation>("Background", EAsyncOperationFlags::Background, recordTick("Background")));
	manager.Start(std::make_shared<TestOperation>("Foreground", EAsyncOperationFlags::None, recordTick("Foreground")));

	manager.Tick();
	manager.TickIdle(5.0);
	CHECK(ticks == std::vector<std::string>{ "Foreground", "Background", "Foreground idle", "Background idle" });

	manager.ShutDown();
}

TEST_CASE("Idle ticks don't finish operations; the next frame's tick does")
{
	AsyncOperationManager manager;
	manager.Initialize();

	int idleTicks = 0;
	std::shared_ptr<TestOperation> operation = std::make_shared<TestOperation>("Done", EAsyncOperationFlags::None,
		[&idleTicks](AsyncFrameBudget& budget) { idleTicks += budget.IsIdle() ? 1 : 0; });
	bool completed = false;
	operation->SetOnCompleted(AsyncOperation::CompletionCallback([&completed](const AsyncOperation&) { completed = true; }));
	manager.Start(operation);
	manager.Tick();

	operation->Succeed();
	manager.TickIdle(5.0);
	CHECK(idleTicks == 0);
	CHECK_FALSE(completed);

	manager.Tick();
	CHECK(completed);

	manager.ShutDown();
}

TEST_CASE("An operation is finishing from when it asks to finish or is cancelled, before it has finished")
{
	AsyncOperationManager manager;
	manager.Initialize();

	std::shared_ptr<TestOperation> succeeds = std::make_shared<TestOperation>("Succeeds", EAsyncOperationFlags::None);
	std::shared_ptr<TestOperation> fails = std::make_shared<TestOperation>("Fails", EAsyncOperationFlags::None);
	std::shared_ptr<TestOperation> cancelled = std::make_shared<TestOperation>("Cancelled", EAsyncOperationFlags::None);
	const std::vector<std::shared_ptr<TestOperation>> operations = { succeeds, fails, cancelled };
	for (const std::shared_ptr<TestOperation>& operation : operations)
	{
		CHECK_FALSE(operation->IsFinishing());
		manager.Start(operation);
	}
	manager.Tick();
	for (const std::shared_ptr<TestOperation>& operation : operations)
	{
		CHECK_FALSE(operation->IsFinishing());
	}

	succeeds->Succeed();
	fails->FailWith("the file is missing");
	cancelled->RequestCancel();
	// An idle tick doesn't finish them
	manager.TickIdle(5.0);
	for (const std::shared_ptr<TestOperation>& operation : operations)
	{
		CHECK(operation->IsFinishing());
		CHECK_FALSE(operation->IsFinished());
	}

	manager.Tick();
	for (const std::shared_ptr<TestOperation>& operation : operations)
	{
		CHECK(operation->IsFinishing());
		CHECK(operation->IsFinished());
	}

	manager.ShutDown();
}

TEST_CASE("An upload bigger than the whole budget runs as its frame's first unit, and only then")
{
	AsyncFrameBudget budget(100.0, 1024);

	ResourceFinalizeCost hugeUpload;
	hugeUpload.UploadBytes = MemoryUtils::Gigabytes(1);
	CHECK(budget.TryConsume(hugeUpload));
	CHECK(budget.IsExhausted());
	CHECK_FALSE(budget.TryConsume(hugeUpload));
}

TEST_CASE("What idle ticks upload comes out of the next frame's allowance, and the frame after starts afresh")
{
	AsyncOperationManager manager;
	manager.Initialize();
	manager.SetFrameBudget(100.0, 1024);

	ResourceFinalizeCost bigUpload;
	bigUpload.UploadBytes = 1000;
	ResourceFinalizeCost smallUpload;
	smallUpload.UploadBytes = 100;

	// The first unit of a budget is always allowed, so the second one shows whether the allowance is left
	bool secondUploadFitted = false;
	manager.Start(std::make_shared<TestOperation>("Uploads", EAsyncOperationFlags::None,
		[&](AsyncFrameBudget& budget)
		{
			if (budget.IsIdle())
			{
				budget.TryConsume(bigUpload);
				return;
			}
			budget.TryConsume(smallUpload);
			secondUploadFitted = budget.TryConsume(smallUpload);
		}));

	manager.Tick();
	CHECK(secondUploadFitted);

	manager.TickIdle(5.0);
	manager.Tick();
	CHECK_FALSE(secondUploadFitted);

	manager.Tick();
	CHECK(secondUploadFitted);

	manager.ShutDown();
}

TEST_CASE("Time left is estimated from the rate so far, once an operation has gone on long enough to tell")
{
	CHECK_FALSE(AsyncOperation::EstimateSecondsLeft(10.0, 0.0f).has_value());
	CHECK_FALSE(AsyncOperation::EstimateSecondsLeft(10.0, AsyncOperation::k_minProgressToEstimate * 0.5f).has_value());
	CHECK_FALSE(AsyncOperation::EstimateSecondsLeft(0.5, 0.5f).has_value());

	REQUIRE(AsyncOperation::EstimateSecondsLeft(10.0, 0.25f).has_value());
	CHECK(*AsyncOperation::EstimateSecondsLeft(10.0, 0.25f) == doctest::Approx(30.0));
	CHECK(*AsyncOperation::EstimateSecondsLeft(10.0, 1.0f) == doctest::Approx(0.0));
}

TEST_CASE("An operation's running time starts when the manager starts it and stops when it finishes")
{
	AsyncOperationManager manager;
	manager.Initialize();

	std::shared_ptr<TestOperation> operation = std::make_shared<TestOperation>("Timed", EAsyncOperationFlags::None);
	CHECK(operation->GetSecondsRunning() == 0.0);
	CHECK_FALSE(operation->EstimateSecondsLeft().has_value());

	manager.Start(operation);
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	manager.Tick();
	const double whileRunning = operation->GetSecondsRunning();
	CHECK(whileRunning >= 0.02);

	operation->Succeed();
	manager.Tick();
	REQUIRE(operation->IsFinished());
	const double atFinish = operation->GetSecondsRunning();
	CHECK(atFinish >= whileRunning);

	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	CHECK(operation->GetSecondsRunning() == atFinish);

	manager.ShutDown();
}

TEST_CASE("What's posted to an operation in the tick it finishes runs before its completion callback, tasks those tasks post included")
{
	// The race a job makes when it posts and ends between the tick's first run of posted tasks and the finish check
	AsyncOperationManager manager;
	manager.Initialize();
	std::vector<std::string> events;
	TestOperation* operationPointer = nullptr;
	const std::shared_ptr<TestOperation> operation = std::make_shared<TestOperation>("Posts then finishes", EAsyncOperationFlags::None,
		[&events, &operationPointer](AsyncFrameBudget&)
		{
			TestOperation* const posting = operationPointer;
			posting->PostToMainThread(Threading::Job::Task([&events, posting]()
				{
					events.push_back("posted");
					posting->PostToMainThread(Threading::Job::Task([&events]() { events.push_back("posted by a task"); }));
				}));
			posting->Succeed();
		});
	operationPointer = operation.get();
	operation->SetOnCompleted(AsyncOperation::CompletionCallback([&events](const AsyncOperation&) { events.push_back("completed"); }));
	manager.Start(operation);

	manager.Tick();
	CHECK(operation->GetState() == EAsyncOperationState::Succeeded);
	CHECK(events == std::vector<std::string>{ "posted", "posted by a task", "completed" });
	manager.ShutDown();
}

TEST_CASE("Posted tasks run before the frame's budgets start timing, so they don't take the operations' time")
{
	AsyncOperationManager manager;
	manager.Initialize();
	manager.SetFrameBudget(20.0, 1024);

	// Whether the operation's budget was spent after one unit of work, at each tick
	std::vector<bool> exhausted;
	const std::shared_ptr<TestOperation> operation = std::make_shared<TestOperation>("Budgeted", EAsyncOperationFlags::None,
		[&exhausted](AsyncFrameBudget& budget)
		{
			budget.TryConsume(ResourceFinalizeCost());
			exhausted.push_back(budget.IsExhausted());
		});
	manager.Start(operation);
	const auto postSlowTask = [&operation]()
	{
		// Twice the budget
		operation->PostToMainThread(Threading::Job::Task([]() { std::this_thread::sleep_for(std::chrono::milliseconds(40)); }));
	};

	postSlowTask();
	manager.Tick();
	postSlowTask();
	manager.TickIdle(20.0);
	CHECK(exhausted == std::vector<bool>{ false, false });

	manager.ShutDown();
}
