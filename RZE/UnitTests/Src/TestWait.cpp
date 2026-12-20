#include <TestWait.h>

#include <chrono>
#include <thread>

bool WaitUntil(const std::function<bool()>& condition)
{
	const std::chrono::steady_clock::time_point giveUpAt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!condition())
	{
		if (std::chrono::steady_clock::now() > giveUpAt)
		{
			return false;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return true;
}
