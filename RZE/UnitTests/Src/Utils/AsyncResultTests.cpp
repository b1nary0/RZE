#include <doctest/doctest.h>

#include <Utils/Threading.h>
#include <Utils/Threading/AsyncResult.h>

#include <TestAsserts.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

using Threading::AsyncContinuation;
using Threading::AsyncResult;
using Threading::AsyncResultWriter;
using Threading::EAsyncOutcome;
using Threading::TaskQueue;

static_assert(!std::is_copy_constructible_v<AsyncResultWriter<int>>);
static_assert(!std::is_copy_constructible_v<AsyncContinuation>);

namespace
{
	// Calls function when it's destroyed. For a capture whose destructor does something.
	struct CallOnDestroy
	{
		UniqueFunction<void()> Function;

		explicit CallOnDestroy(UniqueFunction<void()>&& function)
			: Function(std::move(function))
		{
		}

		CallOnDestroy(CallOnDestroy&&) = default;

		~CallOnDestroy()
		{
			if (Function)
			{
				Function();
			}
		}
	};

	// Runs function on another thread, and waits for it
	void RunOnWorker(const std::function<void()>& function)
	{
		std::thread worker(function);
		worker.join();
	}
}

TEST_CASE("A result is pending until its writer resolves it, and says how")
{
	AsyncResultWriter<int> succeeding;
	AsyncResultWriter<int> failing;
	AsyncResultWriter<int> cancelling;
	const AsyncResult<int> succeeded = succeeding.GetResult();
	const AsyncResult<int> failed = failing.GetResult();
	const AsyncResult<int> cancelled = cancelling.GetResult();
	CHECK(succeeded.IsValid());
	CHECK_FALSE(succeeded.IsResolved());
	CHECK(succeeded.GetOutcome() == EAsyncOutcome::Pending);
	CHECK(failed.GetError().empty());

	succeeding.Succeed(42);
	failing.Fail("No such file");
	cancelling.Cancel();

	CHECK(succeeded.IsResolved());
	CHECK(succeeded.Succeeded());
	CHECK(succeeded.GetValue() == 42);
	CHECK(succeeded.GetError().empty());

	CHECK(failed.IsResolved());
	CHECK_FALSE(failed.Succeeded());
	CHECK(failed.GetOutcome() == EAsyncOutcome::Failed);
	CHECK(failed.GetError() == "No such file");

	CHECK(cancelled.IsResolved());
	CHECK_FALSE(cancelled.Succeeded());
	CHECK(cancelled.GetOutcome() == EAsyncOutcome::Cancelled);
	CHECK(cancelled.GetError().empty());
}

TEST_CASE("A result without a value resolves too")
{
	AsyncResultWriter<void> writer;
	const AsyncResult<void> result = writer.GetResult();
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	bool ran = false;
	const AsyncContinuation continuation = result.Then(queue, [&ran](AsyncResult<void>& resolved) { ran = resolved.Succeeded(); });

	writer.Succeed();
	CHECK(result.Succeeded());
	queue->RunAll();
	CHECK(ran);
}

TEST_CASE("A writer that's destroyed or assigned over without resolving cancels its result")
{
	AsyncResult<int> dropped;
	{
		AsyncResultWriter<int> writer;
		dropped = writer.GetResult();
		// The moved-to writer has the result now: destroying the moved-from one does nothing
		AsyncResultWriter<int> movedTo;
		{
			AsyncResultWriter<int> movedFrom = std::move(writer);
			movedTo = std::move(movedFrom);
		}
		CHECK_FALSE(dropped.IsResolved());
	}
	CHECK(dropped.GetOutcome() == EAsyncOutcome::Cancelled);

	AsyncResultWriter<int> writer;
	const AsyncResult<int> replaced = writer.GetResult();
	writer = AsyncResultWriter<int>();
	CHECK(replaced.GetOutcome() == EAsyncOutcome::Cancelled);
	CHECK_FALSE(writer.GetResult().IsResolved());

	// Once resolved, it stays as it was
	AsyncResult<int> resolved;
	{
		AsyncResultWriter<int> resolving;
		resolved = resolving.GetResult();
		resolving.Succeed(1);
	}
	CHECK(resolved.GetOutcome() == EAsyncOutcome::Succeeded);
}

TEST_CASE("An empty result is never resolved")
{
	const AsyncResult<int> empty;
	CHECK_FALSE(empty.IsValid());
	CHECK_FALSE(empty.IsResolved());
	CHECK_FALSE(empty.Succeeded());
	CHECK(empty.GetOutcome() == EAsyncOutcome::Pending);
	CHECK(empty.GetError().empty());
}

TEST_CASE("TakeValue moves a value out, even one that can't be copied")
{
	AsyncResultWriter<std::unique_ptr<int>> writer;
	AsyncResult<std::unique_ptr<int>> result = writer.GetResult();
	writer.Succeed(std::make_unique<int>(5));

	const std::unique_ptr<int> value = result.TakeValue();
	REQUIRE(value != nullptr);
	CHECK(*value == 5);
	CHECK(result.Succeeded());
}

#ifdef RZE_ASSERTS_ENABLED
TEST_CASE("Resolving a second time asserts and changes nothing")
{
	AsyncResultWriter<int> writer;
	const AsyncResult<int> result = writer.GetResult();
	writer.Succeed(1);

	CHECK(TestAsserts::CountAsserts([&writer]() { writer.Succeed(2); }) == 1);
	CHECK(TestAsserts::CountAsserts([&writer]() { writer.Fail("Too late"); }) == 1);
	CHECK(TestAsserts::CountAsserts([&writer]() { writer.Cancel(); }) == 1);
	CHECK(result.GetOutcome() == EAsyncOutcome::Succeeded);
	CHECK(result.GetValue() == 1);
	CHECK(result.GetError().empty());

	const AsyncResultWriter<int> movedTo = std::move(writer);
	CHECK(TestAsserts::CountAsserts([&writer]() { writer.Cancel(); }) == 1);
}

TEST_CASE("Reading a value that isn't there asserts and throws: once it was taken, or if the result failed")
{
	AsyncResultWriter<int> succeeding;
	AsyncResult<int> taken = succeeding.GetResult();
	succeeding.Succeed(1);
	CHECK(taken.TakeValue() == 1);
	CHECK(TestAsserts::CountAsserts([&taken]() { CHECK_THROWS_AS(taken.TakeValue(), std::bad_optional_access); }) == 1);
	CHECK(TestAsserts::CountAsserts([&taken]() { CHECK_THROWS_AS(taken.GetValue(), std::bad_optional_access); }) == 1);

	AsyncResultWriter<int> failing;
	const AsyncResult<int> failed = failing.GetResult();
	failing.Fail("Broken");
	CHECK(TestAsserts::CountAsserts([&failed]() { CHECK_THROWS_AS(failed.GetValue(), std::bad_optional_access); }) == 1);
}

TEST_CASE("Attaching, detaching or running a continuation off the main thread asserts")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> writer;
	const AsyncResult<int> result = writer.GetResult();
	const auto doNothing = [](AsyncResult<int>&) {};
	const auto countOnWorker = [](const std::function<void()>& function)
		{
			return TestAsserts::CountAsserts([&function]() { RunOnWorker(function); });
		};

	AsyncContinuation attached;
	CHECK(countOnWorker([&]() { attached = result.Then(queue, doNothing); }) == 1);
	CHECK(countOnWorker([&]() { attached.Reset(); }) == 1);

	AsyncContinuation assignedOver = result.Then(queue, doNothing);
	CHECK(countOnWorker([&]() { assignedOver = AsyncContinuation(); }) == 1);

	// On a queue of its own, as the detached ones' tasks are still in the other and would assert too
	const std::shared_ptr<TaskQueue> runOnWorker = std::make_shared<TaskQueue>();
	const AsyncContinuation queued = result.Then(runOnWorker, doNothing);
	writer.Succeed(0);
	CHECK(countOnWorker([&]() { runOnWorker->RunAll(); }) == 1);

	// Holding nothing, a handle can go anywhere
	CHECK(countOnWorker([]() { AsyncContinuation empty; empty.Reset(); }) == 0);
}

TEST_CASE("Waiting on an empty result asserts and attaches nothing")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	const AsyncResult<int> empty;
	bool ran = false;
	CHECK(TestAsserts::CountAsserts([&]()
		{
			const AsyncContinuation continuation = empty.Then(queue, [&ran](AsyncResult<int>&) { ran = true; });
			queue->RunAll();
		}) == 1);
	CHECK_FALSE(ran);
}
#endif

TEST_CASE("Continuations run when their queue does, never inside the call that resolves the result")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> writer;
	std::vector<int> values;
	const AsyncContinuation continuation = writer.GetResult().Then(queue, [&values](AsyncResult<int>& result) { values.push_back(result.GetValue()); });
	queue->RunAll();
	CHECK(values.empty());

	writer.Succeed(3);
	CHECK(values.empty());

	CHECK(queue->RunAll() == 1);
	CHECK(values == std::vector<int>{ 3 });

	// Once only
	CHECK(queue->RunAll() == 0);
	CHECK(values.size() == 1);
}

TEST_CASE("A continuation runs whatever the outcome, including when the writer is dropped")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	std::vector<EAsyncOutcome> outcomes;
	const auto addOutcome = [&outcomes](const AsyncResult<int>& result) { outcomes.push_back(result.GetOutcome()); };

	AsyncResultWriter<int> failing;
	AsyncResultWriter<int> cancelling;
	const AsyncContinuation onFailed = failing.GetResult().Then(queue, addOutcome);
	const AsyncContinuation onCancelled = cancelling.GetResult().Then(queue, addOutcome);
	AsyncContinuation onDropped;
	{
		AsyncResultWriter<int> dropped;
		onDropped = dropped.GetResult().Then(queue, addOutcome);
	}
	failing.Fail("Broken");
	cancelling.Cancel();

	queue->RunAll();
	CHECK(outcomes == std::vector<EAsyncOutcome>{ EAsyncOutcome::Cancelled, EAsyncOutcome::Failed, EAsyncOutcome::Cancelled });
}

TEST_CASE("Attaching to a resolved result queues the continuation, and doesn't call it straight away")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> writer;
	writer.Succeed(9);

	int value = 0;
	const AsyncContinuation continuation = writer.GetResult().Then(queue, [&value](AsyncResult<int>& result) { value = result.GetValue(); });
	CHECK(value == 0);
	queue->RunAll();
	CHECK(value == 9);
}

TEST_CASE("Continuations attached before a result resolves run in the order they were attached")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> writer;
	std::vector<int> order;
	std::vector<AsyncContinuation> continuations;
	for (int index = 0; index < 5; ++index)
	{
		continuations.push_back(writer.GetResult().Then(queue, [&order, index](AsyncResult<int>&) { order.push_back(index); }));
	}

	RunOnWorker([&writer]() { writer.Succeed(0); });
	queue->RunAll();
	CHECK(order == std::vector<int>{ 0, 1, 2, 3, 4 });
}

TEST_CASE("A detached continuation never runs, even if it was queued, and lets go of its captures at once")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	const std::shared_ptr<int> captured = std::make_shared<int>(0);
	AsyncResultWriter<int> writer;
	const AsyncResult<int> result = writer.GetResult();
	const auto count = [captured](AsyncResult<int>&) { ++*captured; };
	const long unattachedCount = captured.use_count();

	AsyncContinuation beforeResolving = result.Then(queue, count);
	AsyncContinuation onceQueued = result.Then(queue, count);
	AsyncContinuation assignedOver = result.Then(queue, count);
	{
		const AsyncContinuation destroyed = result.Then(queue, count);
		CHECK(captured.use_count() == unattachedCount + 4);
	}
	beforeResolving.Reset();
	CHECK(captured.use_count() == unattachedCount + 2);

	writer.Succeed(0);
	onceQueued.Reset();
	assignedOver = AsyncContinuation();
	CHECK(captured.use_count() == unattachedCount);

	queue->RunAll();
	CHECK(*captured == 0);
}

TEST_CASE("A continuation lets go of its captures once it has run, while its handle is still held")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	const std::shared_ptr<int> captured = std::make_shared<int>(0);
	AsyncResultWriter<int> writer;
	const AsyncContinuation continuation = writer.GetResult().Then(queue, [captured](AsyncResult<int>&) { ++*captured; });
	CHECK(captured.use_count() == 2);

	writer.Succeed(0);
	queue->RunAll();
	CHECK(*captured == 1);
	CHECK(captured.use_count() == 1);
}

TEST_CASE("A continuation may reset or replace its own handle while it runs")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> first;
	AsyncResultWriter<int> second;
	const AsyncResult<int> secondResult = second.GetResult();
	// Owned by the function, so it's gone if the function is destroyed while it runs
	std::unique_ptr<int> captured = std::make_unique<int>(10);
	std::vector<int> values;

	AsyncContinuation continuation;
	continuation = first.GetResult().Then(queue, [&, captured = std::move(captured)](AsyncResult<int>& result)
		{
			continuation = secondResult.Then(queue, [&](AsyncResult<int>& next)
				{
					continuation.Reset();
					values.push_back(next.GetValue());
				});
			values.push_back(result.GetValue() + *captured);
		});

	first.Succeed(1);
	second.Succeed(2);
	queue->RunAll();
	CHECK(values == std::vector<int>{ 11 });
	queue->RunAll();
	CHECK(values == std::vector<int>{ 11, 2 });
}

TEST_CASE("A continuation may detach another that's queued behind it")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> writer;
	bool secondRan = false;
	AsyncContinuation second;
	const AsyncContinuation first = writer.GetResult().Then(queue, [&second](AsyncResult<int>&) { second.Reset(); });
	second = writer.GetResult().Then(queue, [&secondRan](AsyncResult<int>&) { secondRan = true; });

	writer.Succeed(0);
	queue->RunAll();
	CHECK_FALSE(secondRan);
}

TEST_CASE("A capture's destructor may detach another continuation, or resolve another result")
{
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	AsyncResultWriter<int> writer;
	AsyncResultWriter<int> resolvedByDestructor;
	const AsyncResult<int> resolvedResult = resolvedByDestructor.GetResult();
	bool otherRan = false;
	AsyncContinuation other = writer.GetResult().Then(queue, [&otherRan](AsyncResult<int>&) { otherRan = true; });

	AsyncContinuation continuation = writer.GetResult().Then(queue,
		[onDestroy = CallOnDestroy([&other, &resolvedByDestructor]()
			{
				other.Reset();
				resolvedByDestructor.Succeed(1);
			})](AsyncResult<int>&) {});
	CHECK_FALSE(resolvedResult.IsResolved());

	continuation.Reset();
	CHECK(resolvedResult.IsResolved());
	writer.Succeed(0);
	queue->RunAll();
	CHECK_FALSE(otherRan);
}

TEST_CASE("A continuation whose queue is closed or gone never runs, and its captures stay until its handle goes, on the main thread")
{
	std::shared_ptr<TaskQueue> closedFirst = std::make_shared<TaskQueue>();
	std::shared_ptr<TaskQueue> goneFirst = std::make_shared<TaskQueue>();
	std::shared_ptr<TaskQueue> closedOnceQueued = std::make_shared<TaskQueue>();
	int ranCount = 0;
	int destroyedCount = 0;
	bool wasDestroyedOffMainThread = false;
	const auto makeCapture = [&]()
		{
			return CallOnDestroy([&]()
				{
					++destroyedCount;
					wasDestroyedOffMainThread |= !Threading::IsMainThread();
				});
		};

	AsyncResultWriter<int> writer;
	const AsyncResult<int> result = writer.GetResult();
	std::vector<AsyncContinuation> continuations;
	for (const std::shared_ptr<TaskQueue>& queue : { closedFirst, goneFirst, closedOnceQueued })
	{
		continuations.push_back(result.Then(queue, [&ranCount, capture = makeCapture()](AsyncResult<int>&) { ++ranCount; }));
	}

	closedFirst->Close();
	const std::weak_ptr<TaskQueue> gone = goneFirst;
	goneFirst.reset();
	// The result doesn't keep the queue
	CHECK(gone.expired());
	RunOnWorker([&]()
		{
			writer.Succeed(0);
			closedOnceQueued->Close();
		});

	CHECK(closedFirst->RunAll() == 0);
	CHECK(closedOnceQueued->RunAll() == 0);
	CHECK(ranCount == 0);
	CHECK(destroyedCount == 0);

	continuations.clear();
	CHECK(destroyedCount == 3);
	CHECK_FALSE(wasDestroyedOffMainThread);
}

TEST_CASE("Code that polls a result resolved on a worker reads its whole value or error once it says it's resolved")
{
	constexpr int k_resultCount = 2000;
	const auto makeText = [](size_t index) { return "Too long to be stored inside the string: " + std::to_string(index); };
	std::vector<AsyncResultWriter<std::string>> writers(k_resultCount);
	std::vector<AsyncResult<std::string>> results;
	for (const AsyncResultWriter<std::string>& writer : writers)
	{
		results.push_back(writer.GetResult());
	}

	std::thread worker([&writers, &makeText]()
		{
			for (size_t index = 0; index < writers.size(); ++index)
			{
				if (index % 2 == 0)
				{
					writers[index].Succeed(makeText(index));
				}
				else
				{
					writers[index].Fail(makeText(index));
				}
			}
		});

	int wrongCount = 0;
	for (size_t index = 0; index < results.size(); ++index)
	{
		while (!results[index].IsResolved())
		{
		}
		const std::string text = index % 2 == 0 ? results[index].GetValue() : results[index].GetError();
		wrongCount += text != makeText(index);
	}
	worker.join();
	CHECK(wrongCount == 0);
}

TEST_CASE("No continuation is lost when a result resolves while it's being attached")
{
	// static, as MSVC wants a local one captured to be used in a lambda, and clang rejects the capture as unused
	static constexpr int k_resultCount = 20000;
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	std::vector<AsyncResultWriter<int>> writers(k_resultCount);

	// Both threads start on each result together, so the two calls overlap often enough to catch a gap between them
	std::atomic<int> current{ -1 };
	std::thread worker([&writers, &current]()
		{
			for (int index = 0; index < k_resultCount; ++index)
			{
				while (current.load() < index)
				{
				}
				writers[index].Succeed(0);
			}
		});

	int ranCount = 0;
	std::vector<AsyncContinuation> continuations;
	continuations.reserve(k_resultCount);
	for (int index = 0; index < k_resultCount; ++index)
	{
		const AsyncResult<int> result = writers[index].GetResult();
		current = index;
		continuations.push_back(result.Then(queue, [&ranCount](AsyncResult<int>&) { ++ranCount; }));
		while (!result.IsResolved())
		{
		}
	}
	worker.join();

	queue->RunAll();
	CHECK(ranCount == k_resultCount);
}

TEST_CASE("Many threads resolve results while the main thread attaches and detaches: each attached continuation runs once, with its own value")
{
	// static for the lambdas, as in the test above
	static constexpr int k_threadCount = 4;
	static constexpr int k_resultCount = 4000;

	struct Entry
	{
		AsyncResultWriter<std::string> Writer;
		AsyncResult<std::string> Result;
		AsyncContinuation Continuation;
		bool IsDetached = false;
		int RanCount = 0;
	};
	const std::shared_ptr<TaskQueue> queue = std::make_shared<TaskQueue>();
	std::vector<Entry> entries(k_resultCount);
	for (Entry& entry : entries)
	{
		entry.Result = entry.Writer.GetResult();
	}

	std::atomic<bool> isStarted{ false };
	std::vector<std::thread> workers;
	for (int threadIndex = 0; threadIndex < k_threadCount; ++threadIndex)
	{
		workers.emplace_back([&entries, &isStarted, threadIndex]()
			{
				while (!isStarted)
				{
				}
				for (int index = threadIndex; index < k_resultCount; index += k_threadCount)
				{
					entries[index].Writer.Succeed(std::to_string(index));
				}
			});
	}

	// Written only on this thread, as continuations run here
	int wrongValueCount = 0;
	int ranDetachedCount = 0;
	isStarted = true;
	for (int index = 0; index < k_resultCount; ++index)
	{
		Entry& entry = entries[index];
		entry.Continuation = entry.Result.Then(queue, [&, index](AsyncResult<std::string>& result)
			{
				++entries[index].RanCount;
				wrongValueCount += result.GetValue() != std::to_string(index);
				ranDetachedCount += entries[index].IsDetached;
			});
		if (index % 3 == 0)
		{
			entry.IsDetached = true;
			entry.Continuation.Reset();
		}
		if (index % 16 == 0)
		{
			queue->RunAll();
		}
	}
	for (std::thread& worker : workers)
	{
		worker.join();
	}
	queue->RunAll();

	int wrongRunCount = 0;
	for (const Entry& entry : entries)
	{
		wrongRunCount += entry.RanCount != (entry.IsDetached ? 0 : 1);
	}
	CHECK(wrongRunCount == 0);
	CHECK(wrongValueCount == 0);
	CHECK(ranDetachedCount == 0);
}
