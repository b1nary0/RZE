#include <TestAsserts.h>

#include <doctest/doctest.h>

#include <Utils/DebugUtils/Debug.h>

#include <atomic>
#include <string>

#ifdef RZE_ASSERTS_ENABLED
namespace
{
	// The asserts CountAsserts has seen; atomic, as the hook runs on the thread that asserted
	std::atomic<U32> s_assertCount{ 0 };

	bool CountAssert(const char* /*report*/)
	{
		++s_assertCount;
		// Don't break into the debugger
		return false;
	}
}

namespace TestAsserts
{
	bool FailTestOnAssert(const char* report)
	{
		FAIL_CHECK("Assert: " << std::string(report));
		// Don't break into the debugger
		return false;
	}

	U32 CountAsserts(const std::function<void()>& body)
	{
		s_assertCount = 0;
		Debug::SetAssertFailureHook(&CountAssert);
		try
		{
			body();
		}
		catch (...)
		{
			Debug::SetAssertFailureHook(&FailTestOnAssert);
			throw;
		}
		Debug::SetAssertFailureHook(&FailTestOnAssert);
		return s_assertCount.load();
	}
}
#endif
