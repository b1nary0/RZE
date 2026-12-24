#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <RZE.h>

#include <EngineApp.h>
#include <EngineCore/Threading/MainThreadDispatcher.h>

#include <TestAsserts.h>

#include <Utils/DebugUtils/Debug.h>
#include <Utils/Threading.h>

int main(int argc, char** argv)
{
#ifdef RZE_ASSERTS_ENABLED
	Debug::SetAssertFailureHook(&TestAsserts::FailTestOnAssert);
#endif

	// What the engine sets up at startup that tests rely on. doctest runs every test on this thread.
	Threading::SetMainThread();
	Threading::MainThreadDispatcher::Get().Initialize();
	RZE_Application::RegisterEngineComponents();

	doctest::Context context(argc, argv);
	return context.run();
}
