#include <Rendering/RenderThread.h>

#include <Rendering/MemArena.h>

#include <Rendering/Driver/GFXDevice.h>
#include <Rendering/Driver/GFXDeviceFactory.h>
#include <Rendering/ImGui/ImGuiRenderer.h>

#include <Utils/TimeUtils.h>
#include <Utils/DebugUtils/Debug.h>
#include <Utils/Threading.h>

#include <Optick/optick.h>

#include <imgui/imgui.h>

#include <algorithm>

namespace Rendering
{
	RenderThread::RenderThread()
	{
	}

	void RenderThread::Initialize(void* windowHandle, const GFXDeviceOptions& deviceOptions)
	{
		AssertNotNull(windowHandle);
		AssertMsg(Threading::IsMainThread(), "RenderThread::Initialize must run on the main thread");

		m_windowHandle = windowHandle;
		// A Shutdown leaves both set, and the new thread would end on its first pass. Before it starts, nothing else
		// reads them.
		m_shuttingDown = false;
		m_processSignal = false;

		m_device = GFXDeviceFactory::CreateGFXDevice();
		m_device->SetWindow(m_windowHandle);
		m_device->Initialize(deviceOptions);
		m_imguiRenderer = GFXDeviceFactory::CreateImGuiRenderer(*m_device);

		InitializeImGui();

		// The render thread uses the device from here on
		m_device->DetachFromCurrentThread();
#ifdef RZE_RENDER_STATS
		// Before the thread starts, which makes it visible there
		m_gpuStatisticsMode = deviceOptions.GPUStatistics;
#endif
		auto threadExec = [this]()
			{
				OPTICK_THREAD("Render Thread");
				m_device->AttachToCurrentThread();
#ifdef RZE_RENDER_STATS
				GPUStatisticsFactory createStatistics;
				if (m_gpuStatisticsMode == EGPUStatisticsMode::Off)
				{
					RZE_LOG("GPU pipeline statistics are off (-gpustats 0)");
				}
				else
				{
					createStatistics = [this](U32 capacity) { return m_device->CreateGPUStatistics(capacity); };
				}
				m_gpuProfiler.Initialize([this](U32 capacity) { return m_device->CreateGPUTimestamps(capacity); }, createStatistics);
				m_gpuProfiler.SetCountStatistics(m_gpuStatisticsMode == EGPUStatisticsMode::Always);
				{
					std::lock_guard lock(m_statsMutex);
					m_stats.CanCountGPUStatistics = m_gpuProfiler.CanCountStatistics();
				}
#endif
				bool isRunning = true;
				while (isRunning)
				{
					isRunning = Update();
				}
#ifdef RZE_RENDER_STATS
				// Its queries are the render thread's, so they go while the device is still attached to it
				m_gpuProfiler.Release();
#endif
				m_device->DetachFromCurrentThread();
			};

		m_thread = std::thread(threadExec);
	}

	void RenderThread::Shutdown()
	{
		AssertMsg(Threading::IsMainThread(), "RenderThread::Shutdown must run on the main thread");
		// What was pushed since the last frame, such as the releases of shaders the scene and the render stages let go of
		// while shutting down, runs as one last batch. Left in the queue, those commands would never run or be destroyed,
		// and the handles they hold would keep their GPU objects alive.
		SignalProcess();

		{
			// The flag is set with the signal, under the lock that Update reads it under, so the pass this wakes is the
			// render thread's last. Set after unlocking, the thread could finish that pass, miss the flag and wait
			// again, and join() would never return.
			std::unique_lock waitlock(m_updateMutex);
			m_updateCondition.wait(waitlock, [this]() { return m_processSignal == false; });
			m_shuttingDown = true;
			m_processSignal = true;
		}
		m_updateCondition.notify_all();

		m_thread.join();

		// Back on the main thread for the rest
		m_device->AttachToCurrentThread();
		m_imguiRenderer->Shutdown();
		// Saves imgui.ini, through io.IniFilename and any settings handlers the application added, which point into the
		// application. It's the caller's object and outlives the engine's shutdown, so they're still there after its
		// ShutDown.
		ImGui::DestroyContext();
		m_imguiRenderer.reset();
		m_device->Shutdown();
	}

	bool RenderThread::WaitForPresentSlot(U32 timeoutMS)
	{
		return m_device->WaitForPresentSlot(timeoutMS);
	}

	void RenderThread::RunWhileIdle(std::function<void()> func)
	{
		// From another thread, a task could be pending when Shutdown's signal arrives, and Update would never run it
		AssertMsg(Threading::IsMainThread(), "RenderThread::RunWhileIdle must run on the main thread");

		std::unique_lock waitlock(m_updateMutex);
		m_updateCondition.wait(waitlock, [this]() { return m_processSignal == false && !m_idleTask; });
		m_idleTask = std::move(func);
		m_updateCondition.notify_all();
		m_updateCondition.wait(waitlock, [this]() { return !m_idleTask; });
	}

	IGFXDevice& RenderThread::GetDevice()
	{
		AssertNotNull(m_device);
		return *m_device;
	}

	IImGuiRenderer& RenderThread::GetImGuiRenderer()
	{
		AssertNotNull(m_imguiRenderer);
		return *m_imguiRenderer;
	}

#ifdef RZE_RENDER_STATS
	RenderThreadStats RenderThread::GetStats() const
	{
		std::lock_guard lock(m_statsMutex);
		return m_stats;
	}
#endif

	void RenderThread::InitializeImGui()
	{
		ImGui::CreateContext();
		m_imguiRenderer->Initialize();
	}

	bool RenderThread::Update()
	{
		std::unique_lock lock(m_updateMutex);
		{
			OPTICK_EVENT("Wait");
			m_updateCondition.wait(lock, [this] { return m_processSignal || m_idleTask; });
		}

		// Shutdown's signal brings no batch (the last one ran on the previous signal), and nothing waits on this pass
		if (m_shuttingDown)
		{
			return false;
		}

		// RunWhileIdle's caller waits while this runs, holding nothing else
		if (m_idleTask)
		{
			m_idleTask();
			m_idleTask = nullptr;
			lock.unlock();
			m_updateCondition.notify_all();
			return true;
		}

		ProcessCommands();

		m_processSignal = false;
		lock.unlock();
		m_updateCondition.notify_all();
		return true;
	}

	void RenderThread::PushCommand(RenderCommand* command)
	{
		AssertNotNull(command);
		// The producer queue has no lock: SignalProcess swaps it on this thread
		AssertMsg(Threading::IsMainThread(), "Render commands are pushed on the main thread only");
		m_producerQueue.push_back(command);
	}

	void RenderThread::ProcessCommands()
	{
		OPTICK_EVENT();
		AssertExpr(m_processSignal == true);

#ifdef RZE_RENDER_STATS
		const double batchStart = TimeUtils::GetSeconds();
		bool hasPresented = false;
#endif

		// Markers are only made when a profiler is listening (some APIs convert each name).
		// Checked once per batch: a batch is a whole frame, so every BeginEvent below still gets its EndEvent.
		m_emitProfilerMarkers = m_device->IsProfilerAttached();
#ifdef RZE_RENDER_STATS
		// A batch is a frame, so this opens a frame each batch; one that didn't present keeps its frame open
		m_gpuProfiler.BeginFrameIfNeeded();
#endif

		for (RenderCommand* command : m_consumerQueue)
		{
			switch (command->type)
			{
			case RenderCommandType::ImGuiRender: Execute(static_cast<RenderCommand_ImGuiRender&>(*command)); break;
			case RenderCommandType::BeginFrame: Execute(static_cast<RenderCommand_BeginFrame&>(*command)); break;
			case RenderCommandType::EndFrame: Execute(static_cast<RenderCommand_EndFrame&>(*command)); break;
			case RenderCommandType::Begin: Execute(static_cast<RenderCommand_Begin&>(*command)); break;
			case RenderCommandType::End: Execute(static_cast<RenderCommand_End&>(*command)); break;
			case RenderCommandType::DevicePresent:
				Execute(static_cast<RenderCommand_DevicePresent&>(*command));
#ifdef RZE_RENDER_STATS
				hasPresented = true;
#endif
				break;
			case RenderCommandType::HandleWindowResize: Execute(static_cast<RenderCommand_HandleWindowResize&>(*command)); break;
			case RenderCommandType::SetSyncInterval: Execute(static_cast<RenderCommand_SetSyncInterval&>(*command)); break;
#ifdef RZE_RENDER_STATS
			case RenderCommandType::BeginGPUScope: Execute(static_cast<RenderCommand_BeginGPUScope&>(*command)); break;
			case RenderCommandType::EndGPUScope: Execute(static_cast<RenderCommand_EndGPUScope&>(*command)); break;
			case RenderCommandType::SetGPUStatistics: Execute(static_cast<RenderCommand_SetGPUStatistics&>(*command)); break;
#endif
			case RenderCommandType::CreateVertexBuffer: Execute(static_cast<RenderCommand_CreateVertexBuffer&>(*command)); break;
			case RenderCommandType::CreateIndexBuffer: Execute(static_cast<RenderCommand_CreateIndexBuffer&>(*command)); break;
			case RenderCommandType::CreateConstantBuffer: Execute(static_cast<RenderCommand_CreateConstantBuffer&>(*command)); break;
			case RenderCommandType::CreateTextureBuffer2D: Execute(static_cast<RenderCommand_CreateTextureBuffer2D&>(*command)); break;
			case RenderCommandType::CreateVertexShader: Execute(static_cast<RenderCommand_CreateVertexShader&>(*command)); break;
			case RenderCommandType::CreatePixelShader: Execute(static_cast<RenderCommand_CreatePixelShader&>(*command)); break;
			case RenderCommandType::CreateComputeShader: Execute(static_cast<RenderCommand_CreateComputeShader&>(*command)); break;
			case RenderCommandType::UploadDataToBuffer: Execute(static_cast<RenderCommand_UploadDataToBuffer&>(*command)); break;
			case RenderCommandType::UpdateVertexBuffer: Execute(static_cast<RenderCommand_UpdateVertexBuffer&>(*command)); break;
			case RenderCommandType::ReleaseVertexShader: Execute(static_cast<RenderCommand_ReleaseVertexShader&>(*command)); break;
			case RenderCommandType::ReleasePixelShader: Execute(static_cast<RenderCommand_ReleasePixelShader&>(*command)); break;
			case RenderCommandType::ReleaseComputeShader: Execute(static_cast<RenderCommand_ReleaseComputeShader&>(*command)); break;
			case RenderCommandType::ClearDepthStencilBuffer: Execute(static_cast<RenderCommand_ClearDepthStencilBuffer&>(*command)); break;
			case RenderCommandType::ClearRenderTargets: Execute(static_cast<RenderCommand_ClearRenderTargets&>(*command)); break;
			case RenderCommandType::SetRenderTargetBackBuffer: Execute(static_cast<RenderCommand_SetRenderTargetBackBuffer&>(*command)); break;
			case RenderCommandType::SetDepthTarget: Execute(static_cast<RenderCommand_SetDepthTarget&>(*command)); break;
			case RenderCommandType::SetColourTarget: Execute(static_cast<RenderCommand_SetColourTarget&>(*command)); break;
			case RenderCommandType::GenerateMips: Execute(static_cast<RenderCommand_GenerateMips&>(*command)); break;
			case RenderCommandType::CopyTexture: Execute(static_cast<RenderCommand_CopyTexture&>(*command)); break;
			case RenderCommandType::CopyTextureRegion: Execute(static_cast<RenderCommand_CopyTextureRegion&>(*command)); break;
			case RenderCommandType::CopyTextureSlice: Execute(static_cast<RenderCommand_CopyTextureSlice&>(*command)); break;
			case RenderCommandType::ClearRenderTarget: Execute(static_cast<RenderCommand_ClearRenderTarget&>(*command)); break;
			case RenderCommandType::SetViewport: Execute(static_cast<RenderCommand_SetViewport&>(*command)); break;
			case RenderCommandType::SetInputLayout: Execute(static_cast<RenderCommand_SetInputLayout&>(*command)); break;
			case RenderCommandType::SetPrimitiveTopology: Execute(static_cast<RenderCommand_SetPrimitiveTopology&>(*command)); break;
			case RenderCommandType::SetRasterizerState: Execute(static_cast<RenderCommand_SetRasterizerState&>(*command)); break;
			case RenderCommandType::SetBlendState: Execute(static_cast<RenderCommand_SetBlendState&>(*command)); break;
			case RenderCommandType::SetDepthState: Execute(static_cast<RenderCommand_SetDepthState&>(*command)); break;
			case RenderCommandType::SetVertexShader: Execute(static_cast<RenderCommand_SetVertexShader&>(*command)); break;
			case RenderCommandType::SetPixelShader: Execute(static_cast<RenderCommand_SetPixelShader&>(*command)); break;
			case RenderCommandType::UnsetPixelShader: Execute(static_cast<RenderCommand_UnsetPixelShader&>(*command)); break;
			case RenderCommandType::SetComputeShader: Execute(static_cast<RenderCommand_SetComputeShader&>(*command)); break;
			case RenderCommandType::SetConstantBufferVS: Execute(static_cast<RenderCommand_SetConstantBufferVS&>(*command)); break;
			case RenderCommandType::SetConstantBufferPS: Execute(static_cast<RenderCommand_SetConstantBufferPS&>(*command)); break;
			case RenderCommandType::SetConstantBufferCS: Execute(static_cast<RenderCommand_SetConstantBufferCS&>(*command)); break;
			case RenderCommandType::SetVertexBuffer: Execute(static_cast<RenderCommand_SetVertexBuffer&>(*command)); break;
			case RenderCommandType::SetIndexBuffer: Execute(static_cast<RenderCommand_SetIndexBuffer&>(*command)); break;
			case RenderCommandType::SetTextureResource: Execute(static_cast<RenderCommand_SetTextureResource&>(*command)); break;
			case RenderCommandType::UnsetTextureResource: Execute(static_cast<RenderCommand_UnsetTextureResource&>(*command)); break;
			case RenderCommandType::SetTextureResourceCS: Execute(static_cast<RenderCommand_SetTextureResourceCS&>(*command)); break;
			case RenderCommandType::UnsetTextureResourceCS: Execute(static_cast<RenderCommand_UnsetTextureResourceCS&>(*command)); break;
			case RenderCommandType::SetUnorderedAccess: Execute(static_cast<RenderCommand_SetUnorderedAccess&>(*command)); break;
			case RenderCommandType::UnsetUnorderedAccess: Execute(static_cast<RenderCommand_UnsetUnorderedAccess&>(*command)); break;
			case RenderCommandType::Draw: Execute(static_cast<RenderCommand_Draw&>(*command)); break;
			case RenderCommandType::DrawIndexed: Execute(static_cast<RenderCommand_DrawIndexed&>(*command)); break;
			case RenderCommandType::DrawIndexedInstanced: Execute(static_cast<RenderCommand_DrawIndexedInstanced&>(*command)); break;
			case RenderCommandType::DrawFullScreenQuad: Execute(static_cast<RenderCommand_DrawFullScreenQuad&>(*command)); break;
			case RenderCommandType::Dispatch: Execute(static_cast<RenderCommand_Dispatch&>(*command)); break;
			case RenderCommandType::ReadTexel: Execute(static_cast<RenderCommand_ReadTexel&>(*command)); break;
			case RenderCommandType::ReadTexture: Execute(static_cast<RenderCommand_ReadTexture&>(*command)); break;
			case RenderCommandType::ReadBackBuffer: Execute(static_cast<RenderCommand_ReadBackBuffer&>(*command)); break;

			default:
			{
				RZE_LOG_ERROR_ARGS("[Rendering::Renderer] Unknown RenderCommandType encountered: %d", static_cast<int>(command->type));
				AssertFalse();
			}
			}

			command->~RenderCommand();
		}

		// Keeps the capacity, so steady-state frames don't allocate
		m_consumerQueue.clear();

		m_device->FinishReadbacks();

#ifdef RZE_RENDER_STATS
		UpdateStats(batchStart, hasPresented);
#endif
	}

#ifdef RZE_RENDER_STATS

	void RenderThread::UpdateStats(double batchStart, bool hasPresented)
	{
		const double now = TimeUtils::GetSeconds();
		m_frameBusyTime += now - batchStart;
		if (!hasPresented)
		{
			return;
		}

		// The first present only starts the first window
		if (m_statsWindow.HasStarted())
		{
			m_windowBusyTime += m_frameBusyTime;
			m_windowPresentTime += m_framePresentTime;
		}

		const bool hasWindowEnded = m_statsWindow.AddFrame(now);
		{
			std::lock_guard lock(m_statsMutex);
			m_stats.LastFrameBusyTimeMS = m_frameBusyTime * 1000.0;
			m_stats.LastFramePresentTimeMS = m_framePresentTime * 1000.0;
			m_stats.LastFrameGPUTimeMS = m_lastGPUFrameTime;
			m_stats.LastFrameGPUStatistics = m_lastGPUFrameStatistics;
			if (hasWindowEnded)
			{
				m_stats.BusyTimeMS = m_statsWindow.PerFrame(m_windowBusyTime) * 1000.0;
				m_stats.PresentTimeMS = m_statsWindow.PerFrame(m_windowPresentTime) * 1000.0;

				// Per frame read back, not per frame presented: a frame the GPU timer skipped has no times
				const double gpuFrames = static_cast<double>(std::max<U32>(m_windowGPUFrames, 1));
				m_stats.GPUFrameTimeMS = m_windowGPUTime / gpuFrames;
				m_stats.GPUScopeTimesMS.resize(m_windowGPUScopeTimes.size());
				for (size_t id = 0; id < m_windowGPUScopeTimes.size(); ++id)
				{
					m_stats.GPUScopeTimesMS[id] = m_windowGPUScopeTimes[id] / gpuFrames;
				}
				// Per frame that counted them: they may have been on for only part of the window
				m_stats.CanCountGPUStatistics = m_gpuProfiler.CanCountStatistics();
				m_stats.HasGPUStatistics = m_windowGPUStatisticsFrames > 0;
				const double statisticsScale = 1.0 / static_cast<double>(std::max<U32>(m_windowGPUStatisticsFrames, 1));
				m_stats.GPUScopeStatistics.resize(m_windowGPUScopeStatistics.size());
				for (size_t id = 0; id < m_windowGPUScopeStatistics.size(); ++id)
				{
					m_stats.GPUScopeStatistics[id] = m_windowGPUScopeStatistics[id] * statisticsScale;
				}
				m_stats.GPUFrameStatistics = m_windowGPUFrameStatistics * statisticsScale;
			}
		}
		m_frameBusyTime = 0.0;
		m_framePresentTime = 0.0;

		if (hasWindowEnded)
		{
			m_windowBusyTime = 0.0;
			m_windowPresentTime = 0.0;
			m_windowGPUFrames = 0;
			m_windowGPUTime = 0.0;
			std::fill(m_windowGPUScopeTimes.begin(), m_windowGPUScopeTimes.end(), 0.0);
			m_windowGPUStatisticsFrames = 0;
			std::fill(m_windowGPUScopeStatistics.begin(), m_windowGPUScopeStatistics.end(), GPUPipelineStatistics());
			m_windowGPUFrameStatistics = GPUPipelineStatistics();
		}
	}

	void RenderThread::AddGPUFrame(const GPUFrameProfile& profile)
	{
		m_lastGPUFrameTime = profile.FrameMS;
		m_lastGPUFrameStatistics = profile.FrameStatistics;

		// Only once the window has started, as with the busy time
		if (!m_statsWindow.HasStarted())
		{
			return;
		}

		++m_windowGPUFrames;
		m_windowGPUTime += profile.FrameMS;
		if (m_windowGPUScopeTimes.size() < profile.ScopeMS.size())
		{
			m_windowGPUScopeTimes.resize(profile.ScopeMS.size(), 0.0);
		}
		for (size_t id = 0; id < profile.ScopeMS.size(); ++id)
		{
			m_windowGPUScopeTimes[id] += profile.ScopeMS[id];
		}

		if (!profile.HasStatistics)
		{
			return;
		}
		++m_windowGPUStatisticsFrames;
		if (m_windowGPUScopeStatistics.size() < profile.ScopeStatistics.size())
		{
			m_windowGPUScopeStatistics.resize(profile.ScopeStatistics.size());
		}
		for (size_t id = 0; id < profile.ScopeStatistics.size(); ++id)
		{
			m_windowGPUScopeStatistics[id] += profile.ScopeStatistics[id];
		}
		m_windowGPUFrameStatistics += profile.FrameStatistics;
	}
#endif

	void RenderThread::BeginProfilerEvent(const char* name)
	{
		if (m_emitProfilerMarkers)
		{
			m_device->BeginProfilerEvent(name);
		}
	}

	void RenderThread::EndProfilerEvent()
	{
		if (m_emitProfilerMarkers)
		{
			m_device->EndProfilerEvent();
		}
	}

	void RenderThread::SignalProcess()
	{
		AssertMsg(Threading::IsMainThread(), "RenderThread::SignalProcess must run on the main thread");
		{
			OPTICK_EVENT("Wait | RenderThread::SignalProcess");
			std::unique_lock waitlock(m_updateMutex);
			m_updateCondition.wait(waitlock, [this]() { return m_processSignal == false; });
		}

		AssertExpr(m_processSignal == false);

		MemArena::Cycle();
		std::swap(m_producerQueue, m_consumerQueue);

		std::lock_guard<std::mutex> lock(m_updateMutex);
		m_processSignal = true;
		m_updateCondition.notify_all();
	}
}