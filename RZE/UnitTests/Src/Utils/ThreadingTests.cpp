#include <doctest/doctest.h>

#include <Utils/Threading.h>

#include <TestAsserts.h>

#include <thread>

// TestMain sets the main thread to the one doctest runs the tests on, as the engine does at startup

TEST_CASE("IsMainThread is true only on the thread SetMainThread ran on")
{
	CHECK(Threading::IsMainThread());

	bool isMainThreadElsewhere = true;
	std::thread other([&isMainThreadElsewhere]() { isMainThreadElsewhere = Threading::IsMainThread(); });
	other.join();
	CHECK_FALSE(isMainThreadElsewhere);
}

TEST_CASE("SetMainThread again from the main thread keeps it")
{
	Threading::SetMainThread();
	CHECK(Threading::IsMainThread());
}

#ifdef RZE_ASSERTS_ENABLED
TEST_CASE("SetMainThread from another thread asserts and keeps the main thread")
{
	bool isMainThreadAfter = true;
	const U32 assertCount = TestAsserts::CountAsserts([&isMainThreadAfter]()
		{
			std::thread other([&isMainThreadAfter]()
				{
					Threading::SetMainThread();
					isMainThreadAfter = Threading::IsMainThread();
				});
			other.join();
		});
	CHECK(assertCount == 1);
	CHECK_FALSE(isMainThreadAfter);
	CHECK(Threading::IsMainThread());
}
#endif
