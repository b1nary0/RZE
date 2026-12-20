#include <doctest/doctest.h>

#include <EngineCore/Threading/CancellationToken.h>

#include <TestWait.h>

#include <atomic>
#include <thread>

TEST_CASE("A cancellation token starts uncancelled, and its copies share one flag")
{
	Threading::CancellationToken token;
	const Threading::CancellationToken copy = token;
	Threading::CancellationToken other;
	CHECK_FALSE(token.IsCancellationRequested());
	CHECK_FALSE(copy.IsCancellationRequested());

	token.RequestCancel();
	CHECK(token.IsCancellationRequested());
	CHECK(copy.IsCancellationRequested());
	CHECK_FALSE(other.IsCancellationRequested());

	// Either side can cancel
	Threading::CancellationToken otherCopy = other;
	otherCopy.RequestCancel();
	CHECK(other.IsCancellationRequested());
}

TEST_CASE("A cancel requested on one thread is seen by a copy polled on another")
{
	Threading::CancellationToken token;
	std::atomic<bool> isPolling{ false };
	std::atomic<bool> sawCancel{ false };

	std::thread worker([token, &isPolling, &sawCancel]()
		{
			isPolling = true;
			sawCancel = WaitUntil([&token]() { return token.IsCancellationRequested(); });
		});

	CHECK(WaitUntil([&isPolling]() { return isPolling.load(); }));
	token.RequestCancel();
	worker.join();
	CHECK(sawCancel.load());
}
