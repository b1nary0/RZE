#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <RZE.h>

#include <EngineApp.h>
#include <EngineCore/Threading/MainThreadDispatcher.h>

#include <TestAsserts.h>

#include <Utils/DebugUtils/Debug.h>
#include <Utils/Threading.h>

#include <iostream>

int main(int argc, char** argv)
{
#ifdef RZE_ASSERTS_ENABLED
	Debug::SetAssertFailureHook(&TestAsserts::FailTestOnAssert);
#endif

	// What the engine sets up at startup that tests rely on. doctest runs every test on this thread.
	Threading::SetMainThread();
	Threading::MainThreadDispatcher::Get().Initialize();
	RZE_Application::RegisterEngineComponents();

	// So that a hang or a crash doesn't take the last results with it when the output goes to a pipe
	std::cout << std::unitbuf;

	doctest::Context context(argc, argv);
	return context.run();
}
