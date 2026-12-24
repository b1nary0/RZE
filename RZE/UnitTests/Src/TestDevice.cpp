#include <TestDevice.h>

#include <doctest/doctest.h>

#include <Rendering/MemArena.h>
#include <Rendering/RenderThread.h>
#include <Rendering/Renderer.h>
#include <Rendering/Driver/GFXBuffer.h>
#include <Rendering/Driver/GFXDevice.h>
// Complete, for the RenderThread's implicit destructor
#include <Rendering/ImGui/ImGuiRenderer.h>

#include <Utils/Memory/MemoryUtils.h>
#include <Utils/Platform/Process.h>

#include <Windowing/SDLVideo.h>
#include <Windowing/Window.h>

#include <imgui/imgui.h>

#include <string>

namespace
{
	// Its commands are a few small ones a test
	const size_t k_testArenaSize = MemoryUtils::Megabytes(4);

	// ImGui writes imgui.ini into the working folder when its context goes, once a frame has loaded its settings. The
	// tests run no UI frames, but they don't write it either way.
	void DisableImGuiSettingsFile()
	{
		ImGui::GetIO().IniFilename = nullptr;
	}
}

namespace TestDevice
{
	bool IsAvailable()
	{
		// SDL video stays up for the rest of the run once it starts, rather than starting again for each test's window
		static const bool s_isAvailable = SDLVideo::Acquire();
		if (s_isAvailable)
		{
			return true;
		}

		std::string requirement;
		if (Process::FindEnvironmentVariable("RZE_TEST_DEVICE", requirement) && requirement == "required")
		{
			FAIL_CHECK("No display for a graphics device, and RZE_TEST_DEVICE=required");
			return false;
		}

		static bool s_hasSaidSo = false;
		if (!s_hasSaidSo)
		{
			MESSAGE("No display for a graphics device: the \"Real device\" tests are skipped");
			s_hasSaidSo = true;
		}
		return false;
	}

	Rendering::GFXDeviceOptions GetOptions()
	{
		Rendering::GFXDeviceOptions options;
		options.Validate = Rendering::Renderer::GetGraphicsAPI() == Rendering::EGraphicsAPI::OpenGL;
		return options;
	}

	Rendering::RenderTargetHandle CreateColourTarget(U32 width, U32 height)
	{
		Rendering::GFXTextureBufferParams params = {};
		params.Width = width;
		params.Height = height;
		params.SampleCount = 1;
		params.MipLevels = 1;
		params.Format = Rendering::ETextureFormat::RGBA8_UNORM;
		params.bIsRenderTarget = true;
		params.bIsShaderResource = true;
		return Rendering::Renderer::CreateTextureBuffer2D(params);
	}
}

TestWindow::TestWindow()
{
	Window::WindowCreationParams params;
	params.windowTitle = "RZE UnitTests device";
	params.width = 64;
	params.height = 64;
	params.graphicsAPI = Rendering::Renderer::GetGraphicsAPI();
	m_window = std::make_unique<Window>(params);
}

TestWindow::~TestWindow()
{
}

void* TestWindow::GetHandle() const
{
	return m_window->GetNativeHandle();
}

ScopedTestRenderer::ScopedTestRenderer()
{
	Rendering::Renderer::Initialize(m_window.GetHandle(), TestDevice::GetOptions());
	DisableImGuiSettingsFile();
}

ScopedTestRenderer::~ScopedTestRenderer()
{
	Rendering::Renderer::Shutdown();
}

ScopedTestRenderThread::ScopedTestRenderThread()
	: m_thread(std::make_unique<Rendering::RenderThread>())
{
	Rendering::MemArena::InitializeArena(k_testArenaSize);
	m_thread->Initialize(m_window.GetHandle(), TestDevice::GetOptions());
	DisableImGuiSettingsFile();
	m_isRunning = true;
}

ScopedTestRenderThread::~ScopedTestRenderThread()
{
	Shutdown();
	Rendering::MemArena::Shutdown();
}

void ScopedTestRenderThread::Shutdown()
{
	if (m_isRunning)
	{
		m_thread->Shutdown();
		m_isRunning = false;
	}
}
