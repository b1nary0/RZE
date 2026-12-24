#pragma once

#include <Utils/DebugUtils/DebugConfig.h>
#include <Utils/PrimitiveDefs.h>

#include <functional>

// Engine asserts in tests (Debug and Development; Retail has none). Every test runs with FailTestOnAssert, so a failed
// assert fails it; CountAsserts is for a test that expects one.
namespace TestAsserts
{
#ifdef RZE_ASSERTS_ENABLED
	// The hook TestMain sets: a failed assert (and in Windows Debug builds, a CRT error) fails the running test instead of
	// opening a dialog, so a run never waits on someone to click it, e.g. in CI
	bool FailTestOnAssert(const char* report);

	// Runs body with failed asserts counted instead of failing the test, from any thread body starts and joins, and
	// returns how many there were. FailTestOnAssert is back afterwards, also if body throws. Not nested.
	U32 CountAsserts(const std::function<void()>& body);
#endif
}
