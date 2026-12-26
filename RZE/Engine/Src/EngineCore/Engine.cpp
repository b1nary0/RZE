#include <EngineCore/Engine.h>

#include <EngineCore/Version.h>

#include <EngineCore/Threading/MainThreadDispatcher.h>
#include <EngineCore/Threading/JobSystem/JobScheduler.h>

#include <DebugUtils/DebugServices.h>

#include <Graphics/RenderEngine.h>

#include <Windowing/Display.h>
#include <Windowing/ImGuiPlatform.h>
#include <Windowing/SplashScreen.h>
#include <Windowing/Window.h>

#include <Utils/DebugUtils/Debug.h>
#include <Utils/Memory/MemoryUtils.h>
#include <Utils/Platform/CmdLine.h>
#include <Utils/Platform/Platform.h>
#include <Utils/Threading.h>

#include <imgui/ImGuizmo.h>

#include <Rendering/Renderer.h>
#include <Rendering/Driver/GFXDevice.h>

#include <algorithm>

namespace
{
	// Less spare time than this isn't worth handing to async operations
	constexpr double k_minIdleWorkMS = 1.0;

	// While start-up loads nothing is drawn, so async operations get far more of each pass than they would of a frame.
	// The time is short enough that the window's messages and the splash screen's status stay current.
	constexpr double k_startupLoadingBudgetMS = 50.0;
	const size_t k_startupUploadBudgetBytes = MemoryUtils::Megabytes(128);

	// Drawn before the window shows. ImGui builds what they show over the first few: the dock layout on the first,
	// windows that size themselves to their contents are hidden on the frame they first appear, and tabs take their
	// widths from the frame before.
	constexpr int k_firstFrameCount = 3;

	// -name turns a switch on and -name 0 off; without either, it keeps defaultValue
#if defined(RZE_RENDER_STATS) || defined(RZE_GFX_VALIDATION_AVAILABLE)
	bool ReadSwitch(const char* name, bool defaultValue)
	{
		std::string_view value;
		if (!CmdLine::Arguments::Get(name, value))
		{
			return defaultValue;
		}
		// With no value, on. GetInt leaves it alone then, and logs a value that isn't a number.
		int enabled = 1;
		CmdLine::Arguments::GetInt(name, enabled);
		return enabled != 0;
	}
#endif

#ifdef RZE_RENDER_STATS
	// -gpustats (or -gpustats 1): the GPU counts pipeline statistics every frame, e.g. for a capture's triangle counts.
	// -gpustats 0: never. Without either, only while something shows them (Rendering::EGPUStatisticsMode::OnDemand):
	// counting costs GPU time, about 0.08 ms a frame on Sponza (NVIDIA, GL), which would skew every frame-time
	// measurement.
	Rendering::EGPUStatisticsMode ReadGPUStatisticsMode()
	{
		std::string_view value;
		if (!CmdLine::Arguments::Get("-gpustats", value))
		{
			return Rendering::EGPUStatisticsMode::OnDemand;
		}
		return ReadSwitch("-gpustats", true) ? Rendering::EGPUStatisticsMode::Always : Rendering::EGPUStatisticsMode::Off;
	}
#endif

	// -workers <n>: how many workers the job system runs, e.g. to imitate a smaller CPU. Without it, zero: the job system
	// decides.
	U32 ReadWorkerCount()
	{
		int workerCount = 0;
		CmdLine::Arguments::GetInt("-workers", workerCount);
		return static_cast<U32>(std::max(workerCount, 0));
	}

	// How the renderer's device is made (DebugConfig.h). Validation is Debug's default, or -gfxvalidation (on) and
	// -gfxvalidation 0 (off). -gfxliveobjects logs the graphics objects still alive at shutdown; the report comes from
	// the validation layer, so it turns validation on too. -gpustats works wherever there are render stats
	// (RZE_RENDER_STATS: ReadGPUStatisticsMode).
	Rendering::GFXDeviceOptions GetGraphicsDeviceOptions()
	{
		Rendering::GFXDeviceOptions options;
#ifdef RZE_RENDER_STATS
		options.GPUStatistics = ReadGPUStatisticsMode();
#endif
#ifdef RZE_GFX_VALIDATION_AVAILABLE
#ifdef RZE_GFX_VALIDATION_BY_DEFAULT
		const bool validateByDefault = true;
#else
		const bool validateByDefault = false;
#endif
		options.Validate = ReadSwitch("-gfxvalidation", validateByDefault);
		options.ReportLiveObjects = ReadSwitch("-gfxliveobjects", false);
		if (options.ReportLiveObjects && !options.Validate)
		{
			RZE_LOG("-gfxliveobjects needs graphics validation, so it's on");
			options.Validate = true;
		}
#endif
		return options;
	}

	LogChannel GetLogChannel(Debug::ELogLevel level)
	{
		switch (level)
		{
		case Debug::ELogLevel::Debug:
			return LogChannel::Debug;
		case Debug::ELogLevel::Warning:
			return LogChannel::Warning;
		case Debug::ELogLevel::Error:
			return LogChannel::Error;
		default:
			return LogChannel::Info;
		}
	}

	// Forwards RZE_LOG lines to DebugServices (the editor Log panel), on their level's channel. Worker-thread lines are
	// marshalled to the main thread, since DebugServices must not be traced while it is being iterated.
	void TraceLogLine(Debug::ELogLevel level, std::string_view line)
	{
		const LogChannel channel = GetLogChannel(level);
		if (Threading::IsMainThread())
		{
			DebugServices::Get().Trace(channel, std::string(line));
			return;
		}

		Threading::MainThreadDispatcher::Get().Post(Threading::Job::Task([channel, text = std::string(line)]()
			{
				DebugServices::Get().Trace(channel, text);
			}));
	}
}

RZE_Engine::RZE_Engine()
	: m_application(nullptr)
	, m_window(nullptr)
	, m_renderEngine(nullptr)
	, m_isInitialized(false)
	, m_shouldExit(false)
{
}

RZE_Engine::~RZE_Engine()
{
}

void RZE_Engine::Run(Functor<RZE_Application* const>& createApplicationCallback)
{
	// Before anything else, on the thread the engine runs its frames on: everything that checks for the main thread asks
	// this
	Threading::SetMainThread();

	AssertNotNull(createApplicationCallback);
	// First, so start-up can ask it what it needs (its splash screen). It's initialized later, in PostInit.
	m_application = createApplicationCallback();
	AssertNotNull(m_application);

	Init();

	if (m_isInitialized)
	{
		PostInit();
		WaitForStartupLoading();

		m_programTimer.Start();

#ifdef RZE_RENDER_STATS
		m_frameTimeCapture.Initialize();
#endif
		// After the capture, which turns pacing off
		InitializeFramePacing();

		// Before the first frames, so they draw it as the window the user is working in (e.g. the Editor's title bar)
		m_window->Focus();
		DrawFirstFrames();

		// Before the splash screen closes, so there's always a window on screen
		m_window->Reveal();
		m_splashScreen.reset();

#ifdef RZE_RENDER_STATS
		double lastUpdateMS = 0.0;
#endif

		while (!m_shouldExit)
		{
			OPTICK_FRAME("Main");

			const double frameStart = m_programTimer.GetElapsed<double>();
			BeginFrame(frameStart);

#ifdef RZE_RENDER_STATS
			if (m_frameTimeCapture.IsEnabled())
			{
				const RenderFrameCounts& renderFrame = m_renderEngine->GetLastFrame();
				const Rendering::RenderThreadStats renderThreadStats = Rendering::Renderer::GetRenderThreadStats();

				FrameTimeSample sample;
				sample.FrameMS = static_cast<float>(m_framePacer.GetFrameTime() * 1000.0);
				sample.UpdateMS = static_cast<float>(lastUpdateMS);
				sample.RecordMS = static_cast<float>(renderFrame.RecordTimeMS);
				sample.RenderThreadBusyMS = static_cast<float>(renderThreadStats.LastFrameBusyTimeMS);
				sample.RenderThreadPresentMS = static_cast<float>(renderThreadStats.LastFramePresentTimeMS);
				sample.GPUMS = static_cast<float>(renderThreadStats.LastFrameGPUTimeMS);
				sample.DrawCalls = renderFrame.DrawCalls;
				sample.Instances = renderFrame.Instances;
				// The same frame as GPUMS
				sample.GPUStatistics = renderThreadStats.LastFrameGPUStatistics;
				if (m_frameTimeCapture.AddFrame(frameStart, sample, m_renderEngine->GetStats()))
				{
					break;
				}
			}
#endif

			{
				OPTICK_EVENT("RZE_Engine::Run");
#ifdef RZE_RENDER_STATS
				lastUpdateMS = RunFrame(frameStart);
#else
				RunFrame(frameStart);
#endif
			}

			WaitForNextFrame();
		}

		BeginShutDown();
	}
	else
	{
		m_splashScreen.reset();
		RZE_LOG_ERROR("Initialization Failed.");
	}
}

const Vector2D& RZE_Engine::GetWindowSize() const
{
	AssertNotNull(m_window);
	return m_window->GetDimensions();
}

RZE_Application& RZE_Engine::GetApplication()
{
	AssertNotNull(m_application);
	return *m_application;
}

void RZE_Engine::Init()
{
	if (!IsInitialized())
	{
		RZE_LOG("RZE_EngineCore::Init() called.");

		Debug::CreateLogFile();
		// The log file's first line. Debug::Log rather than RZE_LOG, which Retail compiles out: a Retail log still says
		// which build wrote it.
		Debug::Log(Debug::ELogLevel::Info, Version::GetDisplayString() + " (" + Platform::k_name + ")\n");

		DebugServices::Get().Initialize();

		Threading::MainThreadDispatcher::Get().Initialize();
		Debug::SetLogSink(&TraceLogLine);
		Threading::JobScheduler::Get().Initialize(ReadWorkerCount());
		m_asyncOperationManager.Initialize();

		LoadEngineConfig();
		const EngineConfig* const engineConfig = GetResourceHandler().GetResource<EngineConfig>(m_engineConfig);
		m_asyncOperationManager.SetVisibilityFilter(engineConfig->GetBackgroundTaskFilter());

		// As soon as it knows the window's title and monitor, so it's up before the slow parts
		const Filepath splashScreenImage = m_application->GetSplashScreenImage();
		if (splashScreenImage.IsValid())
		{
			m_splashScreen = std::make_unique<SplashScreen>(splashScreenImage, GetWindowTitle(), GetLaunchMonitor());
		}

		SetStartupStatus("Creating the window");
		CreateAndInitializeWindow();

		m_inputHandler.Initialize();

		RegisterWindowEvents();

		m_resourceHandler.Init();

		SetStartupStatus("Starting the renderer");
		CreateAndInitializeRenderer();

		SetStartupStatus("Creating the scene");
		m_activeScene = new GameScene();
		m_activeScene->Initialize();
		m_renderEngine->SetMainScene(m_activeScene->GetRenderScene());

		m_isInitialized = true;
	}
}

void RZE_Engine::PostInit()
{
	RZE_LOG("RZE_EngineCore::PostInit() called.");

	SetStartupStatus("Starting the application");
	InitializeApplication();

	SetStartupStatus("Starting the scene");
	m_activeScene->Start();
}

void RZE_Engine::WaitForStartupLoading()
{
	OPTICK_EVENT();

	SetStartupStatus("Loading");

	const double frameBudgetMS = m_asyncOperationManager.GetFrameBudgetMS();
	const size_t uploadBudgetBytes = m_asyncOperationManager.GetUploadBudgetBytes();
	m_asyncOperationManager.SetFrameBudget(k_startupLoadingBudgetMS, k_startupUploadBudgetBytes);

	while (!m_application->IsReadyToShow() && !m_shouldExit)
	{
		// Worker threads' log lines, and the window's messages, so Windows doesn't take the window for hung
		Threading::MainThreadDispatcher::Get().Drain();
		CompileEvents();
		m_eventHandler.ProcessEvents();
		// The window is still cloaked, so there's no input meant for it
		m_inputHandler.Reset();

		m_asyncOperationManager.Tick();
		// What the operations recorded, such as uploads
		m_renderEngine->Submit();

		// The oldest operation anyone is waiting on, e.g. the start scene's load
		for (const std::shared_ptr<AsyncOperation>& operation : m_asyncOperationManager.GetRunningOperations())
		{
			if (!operation->IsBackground() && !operation->IsSubStep())
			{
				const std::string statusText = operation->GetStatusText();
				// Only its first line: the splash screen has room for one
				SetStartupStatus(operation->GetName() + ": " + statusText.substr(0, statusText.find('\n')), operation->GetProgress());
				break;
			}
		}
	}

	m_asyncOperationManager.SetFrameBudget(frameBudgetMS, uploadBudgetBytes);
}

void RZE_Engine::DrawFirstFrames()
{
	OPTICK_EVENT();

	for (int frame = 0; frame < k_firstFrameCount; ++frame)
	{
		// Each one a UI frame, whatever the UI frame rate
		m_framePacer.RequestUIFrame();
		RunFrame(m_programTimer.GetElapsed<double>());
		m_renderEngine->WaitForPresentSlot();
	}

	// Returns once the render thread has finished the last frame, which presents it
	m_renderEngine->Submit();
}

double RZE_Engine::RunFrame(double frameStart)
{
	PreUpdate();
	// So the UI keeps up while the user works
	if (m_inputHandler.IsInteracting())
	{
		m_framePacer.NoteInteraction(frameStart);
	}

	OPTICK_EVENT("Update and Render");

	// The frame capture's update time covers the async tick, the application's update and UI, and the scene's update,
	// but not ImGui's NewFrame
	double updateStart = m_programTimer.GetElapsed<double>();
	{
		OPTICK_EVENT("AsyncOperationManager::Tick");
		// First, so completion callbacks (e.g. a scene finishing loading) land before the application gathers this
		// frame's state, rather than between that and the UI being drawn from it
		m_asyncOperationManager.Tick();
	}
	double updateMS = (m_programTimer.GetElapsed<double>() - updateStart) * 1000.0;

	// With a UI frame rate, only some frames update the UI. The others render the last UI again around this frame's
	// scene (ImGuiRenderStage), and everything else still runs every frame.
	const bool isUIFrame = m_framePacer.TakeUIFrame(frameStart);
	if (isUIFrame)
	{
		updateMS += UpdateUI();
	}

	updateStart = m_programTimer.GetElapsed<double>();
	Update();
	updateMS += (m_programTimer.GetElapsed<double>() - updateStart) * 1000.0;

	m_renderEngine->Render("Main Render");
	m_renderEngine->Finish();

	return updateMS;
}

void RZE_Engine::PreUpdate()
{	
	OPTICK_EVENT();

	Threading::MainThreadDispatcher::Get().Drain();

	CompileEvents();
	m_eventHandler.ProcessEvents();

	m_inputHandler.RaiseEvents(m_application->ProcessInput(m_inputHandler));
}

int RZE_Engine::GetLaunchMonitor()
{
	int monitorIndex = GetResourceHandler().GetResource<EngineConfig>(m_engineConfig)->GetWindowSettings().GetLaunchMonitor();
	// Command line overrides the config value
	CmdLine::Arguments::GetInt("-launchMonitor", monitorIndex);
	return monitorIndex;
}

void RZE_Engine::SetStartupStatus(const std::string& status)
{
	if (m_splashScreen != nullptr)
	{
		m_splashScreen->SetStatus(status);
	}
}

void RZE_Engine::SetStartupStatus(const std::string& status, float progress)
{
	if (m_splashScreen != nullptr)
	{
		m_splashScreen->SetStatus(status, progress);
	}
}

std::string RZE_Engine::GetWindowTitle()
{
	const std::string applicationTitle = m_application->GetWindowTitle();
	return !applicationTitle.empty() ? applicationTitle : GetResourceHandler().GetResource<EngineConfig>(m_engineConfig)->GetWindowSettings().GetTitle();
}

void RZE_Engine::CreateAndInitializeWindow()
{
	const WindowSettings& windowSettings = GetResourceHandler().GetResource<EngineConfig>(m_engineConfig)->GetWindowSettings();

	Window::WindowCreationParams params;
	params.windowTitle = GetWindowTitle();
	params.width = static_cast<int>(windowSettings.GetDimensions().X());
	params.height = static_cast<int>(windowSettings.GetDimensions().Y());

	params.monitorIndex = GetLaunchMonitor();
	params.graphicsAPI = Rendering::Renderer::GetGraphicsAPI();

	m_window = new Window(params);
	AssertNotNull(m_window);

	m_window->RegisterEvents(m_eventHandler);

	m_window->Show();
}

void RZE_Engine::CreateAndInitializeRenderer()
{
	RZE_LOG("Initializing Renderer");

	m_renderEngine = std::make_unique<RenderEngine>();
	const Rendering::GFXDeviceOptions deviceOptions = GetGraphicsDeviceOptions();
	if (deviceOptions.Validate)
	{
		RZE_LOG("Graphics validation is on: the graphics API checks every call, which costs CPU time");
	}
	if (deviceOptions.ReportLiveObjects)
	{
		RZE_LOG("Graphics objects still alive at shutdown will be logged (-gfxliveobjects)");
	}
	m_renderEngine->Initialize(m_window->GetNativeHandle(), deviceOptions);
	// The render engine made ImGui's context
	ImGuiPlatform::Initialize(*m_window);
	const EngineConfig* const engineConfig = GetResourceHandler().GetResource<EngineConfig>(m_engineConfig);
	m_renderEngine->GetMainView().AntiAliasing = engineConfig->GetAntiAliasing();
	m_renderEngine->GetMainView().AmbientOcclusion = engineConfig->GetAmbientOcclusion();
	m_renderEngine->GetMainView().AutoExposure = engineConfig->GetAutoExposure();
	m_renderEngine->GetMainView().GlobalIllumination = engineConfig->GetGlobalIllumination();
	m_renderEngine->SetGlobalIlluminationSettings(engineConfig->GetGlobalIlluminationSettings());
}

void RZE_Engine::InitializeApplication()
{
	AssertNotNull(m_window);
	m_application->Initialize(*m_window);
	m_application->RegisterInputEvents(m_inputHandler);

	// #IDEA
	// Move this out and controlled in another manner. At this point
	// we instead just initialize the application,and start it much later 
	// explicitly in RZE_Engine::Initialize or something
	m_application->Start();
}

void RZE_Engine::InitializeFramePacing()
{
	FrameSettings settings = GetResourceHandler().GetResource<EngineConfig>(m_engineConfig)->GetFrameSettings();

#ifdef RZE_RENDER_STATS
	// A capture measures what frames cost, comparable with captures from before frames were paced, so it runs
	// unpaced unless the command line asks for pacing too
	if (m_frameTimeCapture.IsEnabled())
	{
		settings.VSync = false;
		settings.MaxFrameRate = 0.0;
		settings.UnfocusedFrameRate = 0.0;
		settings.UIFrameRate = 0.0;
	}
#endif

	int vsync = 0;
	if (CmdLine::Arguments::GetInt("-vsync", vsync))
	{
		settings.VSync = vsync != 0;
	}

	int maxFrameRate = 0;
	if (CmdLine::Arguments::GetInt("-maxfps", maxFrameRate))
	{
		settings.MaxFrameRate = static_cast<double>(maxFrameRate);
	}

	int uiFrameRate = 0;
	if (CmdLine::Arguments::GetInt("-uifps", uiFrameRate))
	{
		settings.UIFrameRate = static_cast<double>(uiFrameRate);
	}

	m_framePacer.SetRefreshRate(Display::GetRefreshRate(m_window->GetNativeHandle()));
	SetFrameSettings(settings);
}

void RZE_Engine::BeginFrame(double now)
{
	m_framePacer.SetIsThrottled(!m_window->IsFocused() || m_window->IsMinimised());
	m_framePacer.BeginFrame(now);
}

void RZE_Engine::WaitForNextFrame()
{
	OPTICK_EVENT();

	const double workEnd = m_programTimer.GetElapsed<double>();
	m_framePacer.EndFrameWork(workEnd);

	// Spare time before the next frame goes to async operations (scene loads, thumbnails and the like). Only frames that
	// are paced have any; it's after Finish(), so it adds nothing to this frame's latency.
	const double idleMS = m_framePacer.GetIdleTime(workEnd) * 1000.0;
	if (idleMS >= k_minIdleWorkMS)
	{
		OPTICK_EVENT("Idle work");
		m_asyncOperationManager.TickIdle(idleMS);
		m_framePacer.AddIdleWork(m_programTimer.GetElapsed<double>() - workEnd);
	}

	{
		OPTICK_EVENT("Sleep");
		m_frameSleep.SleepFor(m_framePacer.GetNextFrameStart() - m_programTimer.GetElapsed<double>());
	}

	// Last, so input is read as late as possible: with vsync this is what paces frames, and either way it keeps no
	// more than two frames queued
	m_renderEngine->WaitForPresentSlot();
}

void RZE_Engine::SetFrameSettings(const FrameSettings& settings)
{
	m_framePacer.SetSettings(settings);
	m_renderEngine->SetVSync(settings.VSync);
}

const FramePacer& RZE_Engine::GetFramePacer() const
{
	return m_framePacer;
}


void RZE_Engine::SetWindowSize(const Vector2D& newSize)
{
	AssertNotNull(m_window);
	m_window->SetWindowSize(newSize);
}

const Vector2D& RZE_Engine::GetWindowClientSize() const
{
	return m_window->GetClientSize();
}

void RZE_Engine::CompileEvents()
{
	m_window->CompileInputMessages(m_inputHandler);
	m_inputHandler.UpdateFrameState(m_window->IsFocused(), m_window->IsMouseButtonDown());
	m_window->CompileWindowMessages(m_eventHandler);
}

void RZE_Engine::RegisterWindowEvents()
{
	Functor<void, const Event&> windowCallback([this](const Event& event)
	{
		AssertEqual(event.mInfo.mEventType, EEventType::Window);
		if (event.mWindowEvent.mEventInfo.mEventSubType == EWindowEventType::Window_Destroy)
		{
			PostExit();
		}
		else if (event.mWindowEvent.mEventInfo.mEventSubType == EWindowEventType::Window_CloseRequested)
		{
			if (m_application->OnCloseRequested())
			{
				PostExit();
			}
		}
		else if (event.mWindowEvent.mEventInfo.mEventSubType == EWindowEventType::Window_Resize)
		{
			Vector2D newSize(event.mWindowEvent.mSizeX, event.mWindowEvent.mSizeY);

			m_application->OnWindowResize(newSize);

			m_renderEngine->ResizeCanvas(newSize);

			// The application may have replaced what the last UI shows (the editor's scene view target), so this frame
			// builds a new one
			m_framePacer.RequestUIFrame();

			// Also sent after a move, which may have taken the window to a monitor with another refresh rate
			m_framePacer.SetRefreshRate(Display::GetRefreshRate(m_window->GetNativeHandle()));
		}
	});
	m_eventHandler.RegisterForEvent(EEventType::Window, windowCallback);
}

void RZE_Engine::LoadEngineConfig()
{
	m_engineConfig = GetResourceHandler().LoadResource<EngineConfig>(Filepath("Config/Engine.ini"));
	const EngineConfig* engineConfig = GetResourceHandler().GetResource<EngineConfig>(m_engineConfig);
	if (engineConfig->Empty())
	{
		RZE_LOG_WARNING("Engine config could not load. Defaults were used.");
	}
}

double RZE_Engine::UpdateUI()
{
	OPTICK_EVENT();

	double start = m_programTimer.GetElapsed<double>();
	m_application->PreUIUpdate();
	double applicationMS = (m_programTimer.GetElapsed<double>() - start) * 1000.0;

	{
		OPTICK_EVENT("ImGui NewFrame Work");

		Rendering::Renderer::ImGuiNewFrame();
		ImGuiPlatform::NewFrame();
		ImGui::NewFrame();
		ImGuizmo::BeginFrame();
	}

	start = m_programTimer.GetElapsed<double>();
	m_application->UpdateUI();
	applicationMS += (m_programTimer.GetElapsed<double>() - start) * 1000.0;

	ImGui::EndFrame();

	return applicationMS;
}

void RZE_Engine::Update()
{
	OPTICK_EVENT();

	m_application->Update();
	m_activeScene->Update();
	m_application->PreRender();
}

void RZE_Engine::BeginShutDown()
{
	RZE_LOG("Shutting engine down...");

	// First, so no async work is touching the scene, resources or renderer while they shut down.
	m_asyncOperationManager.ShutDown();

	// Takes every object out of the scene, as between scenes, so the render scene's objects, lights and probes, and the
	// resources they hold, are gone while the renderer and ResourceHandler they release into are still up
	m_activeScene->Unload();
	m_application->ShutDown();

	// Anything left here was put in by something other than a component, or a component didn't take it out
	RenderScene& mainScene = m_renderEngine->GetMainScene();
	AssertMsg(mainScene.GetRenderObjects().empty() && mainScene.GetLightObjects().empty() && mainScene.GetReflectionProbes().empty(),
		"The main render scene still holds objects after the scene unloaded");
	// The safety net where asserts compile out: render objects left until the scene is deleted, after the renderer,
	// would release their resources into a ResourceHandler that's shut down
	mainScene.ClearObjects();
	m_renderEngine->ReleaseRenderStages();

	// While ImGui's context is still there: the render engine's shutdown destroys it
	ImGuiPlatform::Shutdown();
	m_renderEngine->Shutdown();

	Threading::JobScheduler::Get().ShutDown();
	Debug::SetLogSink(nullptr);
	Threading::MainThreadDispatcher::Get().ShutDown();

	InternalShutDown();
}

void RZE_Engine::InternalShutDown()
{
	AssertNotNull(m_window);
	AssertNotNull(m_renderEngine);
	AssertNotNull(m_activeScene);

	delete m_activeScene;
	m_renderEngine.reset();

	m_engineConfig = ResourceHandle::EmptyHandle();
	m_resourceHandler.ShutDown();
	delete m_window;
}

void RZE_Engine::PostExit()
{
	m_shouldExit = true;
}

ResourceHandler& RZE_Engine::GetResourceHandler()
{
	return m_resourceHandler;
}

InputHandler& RZE_Engine::GetInputHandler()
{
	return m_inputHandler;
}

RenderEngine& RZE_Engine::GetRenderEngine()
{
	return *m_renderEngine.get();
}

GameScene& RZE_Engine::GetActiveScene()
{
	AssertNotNull(m_activeScene);
	return *m_activeScene;
}

AsyncOperationManager& RZE_Engine::GetAsyncOperationManager()
{
	return m_asyncOperationManager;
}

