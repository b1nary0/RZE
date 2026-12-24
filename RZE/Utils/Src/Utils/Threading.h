#pragma once

// Threading concepts every module shares, Rendering included, which can't see the Engine's (EngineCore/Threading)
namespace Threading
{
	// The main thread: the one that runs the engine's frame, drains the MainThreadDispatcher and drives the render
	// thread.

	// Records the calling thread as the main thread. Called once, at startup, before any other thread starts; calling it
	// again from the same thread changes nothing, from another it asserts.
	void SetMainThread();

	// Whether the calling thread is the main thread; false on every thread until SetMainThread. Lock-free, for asserts
	// and per-call checks (each log line).
	bool IsMainThread();
}
