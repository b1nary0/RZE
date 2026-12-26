#include <doctest/doctest.h>

#include <Utils/Threading/TaskQueue.h>

#include <memory>
#include <vector>

TEST_CASE("A task queue runs its tasks on RunAll, in the order they were posted, once each")
{
	Threading::TaskQueue queue;
	std::vector<int> order;
	for (int taskIndex = 0; taskIndex < 3; ++taskIndex)
	{
		queue.Post(Threading::TaskQueue::Task([&order, taskIndex]() { order.push_back(taskIndex); }));
	}
	CHECK(order.empty());

	CHECK(queue.RunAll() == 3);
	CHECK(order == std::vector<int>{ 0, 1, 2 });

	CHECK(queue.RunAll() == 0);
	CHECK(order.size() == 3);
}

TEST_CASE("A task posted while a task queue runs waits for the next RunAll")
{
	Threading::TaskQueue queue;
	std::vector<int> order;
	queue.Post(Threading::TaskQueue::Task([&order, &queue]()
		{
			order.push_back(1);
			queue.Post(Threading::TaskQueue::Task([&order]() { order.push_back(2); }));
		}));

	CHECK(queue.RunAll() == 1);
	CHECK(order == std::vector<int>{ 1 });

	CHECK(queue.RunAll() == 1);
	CHECK(order == std::vector<int>{ 1, 2 });
}

TEST_CASE("Closing a task queue drops its tasks and refuses posts until it's opened again")
{
	Threading::TaskQueue queue;
	int ranCount = 0;
	CHECK(queue.Post(Threading::TaskQueue::Task([&ranCount]() { ++ranCount; })));

	queue.Close();
	CHECK_FALSE(queue.Post(Threading::TaskQueue::Task([&ranCount]() { ++ranCount; })));
	CHECK(queue.RunAll() == 0);
	CHECK(ranCount == 0);

	queue.Open();
	CHECK(queue.Post(Threading::TaskQueue::Task([&ranCount]() { ++ranCount; })));
	CHECK(queue.RunAll() == 1);
	CHECK(ranCount == 1);
}

TEST_CASE("A task queue never copies its tasks, however many are waiting, and destroys them once run")
{
	Threading::TaskQueue queue;
	const std::shared_ptr<int> alive = std::make_shared<int>(0);
	constexpr int k_taskCount = 100;
	int sum = 0;
	for (int taskIndex = 0; taskIndex < k_taskCount; ++taskIndex)
	{
		// Doesn't compile if a task has to be copyable
		std::unique_ptr<int> amount = std::make_unique<int>(taskIndex);
		CHECK(queue.Post([&sum, alive, amount = std::move(amount)]() { sum += *amount; }));
	}
	CHECK(alive.use_count() == k_taskCount + 1);

	CHECK(queue.RunAll() == k_taskCount);
	CHECK(sum == k_taskCount * (k_taskCount - 1) / 2);
	CHECK(alive.use_count() == 1);
}

TEST_CASE("Closing a task queue lets a dropped task's captures post from their destructors: the post is refused")
{
	Threading::TaskQueue queue;
	bool wasRefused = false;
	bool ran = false;
	const auto postOnDestroy = [&](int*)
		{
			wasRefused = !queue.Post([&ran]() { ran = true; });
		};
	int captured = 0;
	queue.Post([held = std::unique_ptr<int, decltype(postOnDestroy)>(&captured, postOnDestroy)]() {});

	queue.Close();
	CHECK(wasRefused);
	queue.Open();
	CHECK(queue.RunAll() == 0);
	CHECK_FALSE(ran);
}
