#include <doctest/doctest.h>

#include <EngineCore/Threading/TaskQueue.h>

#include <vector>

TEST_CASE("A task queue runs its tasks on RunAll, in the order they were posted, once each")
{
	Threading::TaskQueue queue;
	std::vector<int> order;
	for (int taskIndex = 0; taskIndex < 3; ++taskIndex)
	{
		queue.Post(Threading::Job::Task([&order, taskIndex]() { order.push_back(taskIndex); }));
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
	queue.Post(Threading::Job::Task([&order, &queue]()
		{
			order.push_back(1);
			queue.Post(Threading::Job::Task([&order]() { order.push_back(2); }));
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
	CHECK(queue.Post(Threading::Job::Task([&ranCount]() { ++ranCount; })));

	queue.Close();
	CHECK_FALSE(queue.Post(Threading::Job::Task([&ranCount]() { ++ranCount; })));
	CHECK(queue.RunAll() == 0);
	CHECK(ranCount == 0);

	queue.Open();
	CHECK(queue.Post(Threading::Job::Task([&ranCount]() { ++ranCount; })));
	CHECK(queue.RunAll() == 1);
	CHECK(ranCount == 1);
}
