#pragma once

#include <Rendering/BufferHandle.h>

#include <Utils/PrimitiveDefs.h>
#include <Utils/Memory/MemArena.h>

#include <memory>

class Window;

namespace Rendering
{
	class RenderThread;
	struct GFXDeviceOptions;
}

// For tests of what only a real graphics device does (readbacks, the render thread): a hidden window and a device on
// it. They go in the "Real device" test suite, and each starts with `if (!TestDevice::IsAvailable()) { return; }`.
namespace TestDevice
{
	// Whether a device can be made here, which needs a display for SDL video. Checked once per run. Without one, the
	// tests skip themselves, and the first to ask says so; with RZE_TEST_DEVICE=required (CI), each fails instead.
	bool IsAvailable();

	// The options the tests make their devices with: OpenGL's validation on, so an API error fails the test. D3D11's
	// debug layer is left off, since a machine without the Graphics Tools (CI) can't make a device with it.
	Rendering::GFXDeviceOptions GetOptions();

	// An RGBA8 render target with one mip, made through the Renderer. Declare it after the ScopedTestRenderer, so it goes
	// before the device does.
	Rendering::RenderTargetHandle CreateColourTarget(U32 width, U32 height);
}

// A hidden window for this build's graphics API, as the app makes its own. Nothing is presented to it.
class TestWindow
{
public:
	TestWindow();
	~TestWindow();

	TestWindow(const TestWindow&) = delete;
	TestWindow& operator=(const TestWindow&) = delete;

public:
	// The SDL_Window, as Renderer::Initialize and IGFXDevice::SetWindow take it
	void* GetHandle() const;

private:
	std::unique_ptr<Window> m_window;
};

// The Renderer, started on a hidden window for one test and shut down after it. Hand work over with
// Renderer::Submit, not DevicePresent: the window is never shown.
class ScopedTestRenderer
{
public:
	ScopedTestRenderer();
	~ScopedTestRenderer();

	ScopedTestRenderer(const ScopedTestRenderer&) = delete;
	ScopedTestRenderer& operator=(const ScopedTestRenderer&) = delete;

private:
	TestWindow m_window;
};

// A RenderThread of the test's own on a hidden window, with an arena for its commands. The arena is never reset.
// Shutdown is the test's to call, or the destructor calls it.
class ScopedTestRenderThread
{
public:
	ScopedTestRenderThread();
	~ScopedTestRenderThread();

	ScopedTestRenderThread(const ScopedTestRenderThread&) = delete;
	ScopedTestRenderThread& operator=(const ScopedTestRenderThread&) = delete;

public:
	Rendering::RenderThread& Get() { return *m_thread; }
	MemArena& GetArena() { return m_arena; }

	void Shutdown();

private:
	TestWindow m_window;
	// Declared before the thread so that it outlives it
	MemArena m_arena;
	std::unique_ptr<Rendering::RenderThread> m_thread;
	bool m_isRunning = false;
};
