<#
driver.ps1 threadtest: how the main and render threads do while the job system's workers are busy. The Windows version
of driver.py's threadtest, with the same phases and the same table. driver.ps1 loads this file; don't run it directly.

It launches a harness session for each size and run, limited to that many hardware threads, and one -perfcapture covers
all its phases. How long a thread was ready but had no CPU is sampled: Windows only counts it for administrators (event
tracing), but tells anyone what state a thread is in.
#>

$threadTestPhases = @(
	@{ Name = 'quiet'; Lane = $null; IsBusy = $false }
	@{ Name = 'background jobs'; Lane = 'background'; IsBusy = $false }
	@{ Name = 'foreground jobs'; Lane = 'foreground'; IsBusy = $false }
	@{ Name = 'foreground jobs + busy program'; Lane = 'foreground'; IsBusy = $true }
)
$threadTestWarmupSeconds = 5
# Dropped from the start of each phase, while the load builds up
$threadTestLeadInSeconds = 1.0
# For the capture to outlast the phases: each one's last jobs, and the launch
$threadTestSlackSeconds = 3
# As many frames as a 144 Hz display would show. Without a cap, the render thread is always busy, which no Editor is.
$threadTestMaxFps = 144
# In the quiet phase the render thread uses at least this many times the CPU of any other thread the engine started
$threadTestRenderThreadMargin = 5

$threadTestSource = @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

public static class RzeThreadTestNative
{
    [StructLayout(LayoutKind.Sequential)]
    struct ProcessorInformation { public UIntPtr Mask; public int Relationship; public ulong Detail0; public ulong Detail1; }

    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetLogicalProcessorInformation([Out] ProcessorInformation[] buffer, ref int length);
    [DllImport("kernel32.dll")] static extern IntPtr GetCurrentThread();
    [DllImport("kernel32.dll", SetLastError = true)] static extern UIntPtr SetThreadAffinityMask(IntPtr thread, UIntPtr mask);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr window, out int processId);

    // The hardware threads of each core, as a mask, in the order of their first one
    public static long[] GetCoreMasks()
    {
        int length = 0;
        GetLogicalProcessorInformation(null, ref length);
        ProcessorInformation[] all = new ProcessorInformation[length / Marshal.SizeOf(typeof(ProcessorInformation))];
        if (!GetLogicalProcessorInformation(all, ref length)) { throw new System.ComponentModel.Win32Exception(); }
        List<long> cores = new List<long>();
        foreach (ProcessorInformation item in all)
        {
            // 0: RelationProcessorCore
            if (item.Relationship == 0) { cores.Add(unchecked((long)item.Mask.ToUInt64())); }
        }
        // By lowest hardware thread
        cores.Sort((a, b) => ((ulong)(a & -a)).CompareTo((ulong)(b & -b)));
        return cores.ToArray();
    }

    public static void LimitCurrentThread(long mask)
    {
        Thread.BeginThreadAffinity();
        if (SetThreadAffinityMask(GetCurrentThread(), new UIntPtr(unchecked((ulong)mask))) == UIntPtr.Zero)
        {
            throw new System.ComponentModel.Win32Exception();
        }
    }

    public static int GetWindowThread(IntPtr window) { int processId; return GetWindowThreadProcessId(window, out processId); }

    // The process whose window has the focus; 0 if none has
    public static int GetFocusedProcess()
    {
        int processId = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), out processId);
        return processId;
    }
}

// Another program using every hardware thread the Editor may: a busy loop for each. They run in the test's own process,
// which is another program to the Editor, so they can't outlive it. Windows shares the CPU between threads, whichever
// process they're in, except that the focused program's get longer turns.
public class RzeBusyProgram
{
    readonly List<Thread> m_threads = new List<Thread>();
    volatile bool m_isStopping;

    public RzeBusyProgram(long mask)
    {
        for (int cpu = 0; cpu < 64; ++cpu)
        {
            if ((mask & (1L << cpu)) == 0) { continue; }
            Thread thread = new Thread(() =>
            {
                RzeThreadTestNative.LimitCurrentThread(mask);
                while (!m_isStopping) { }
            });
            thread.IsBackground = true;
            m_threads.Add(thread);
        }
        foreach (Thread thread in m_threads) { thread.Start(); }
    }

    public void Stop()
    {
        m_isStopping = true;
        foreach (Thread thread in m_threads) { thread.Join(); }
    }
}

public class RzeSampledThread
{
    public int Id;
    public long StartAddress;
    public ulong Cycles;
    public double WaitMsPerSecond;
    internal IntPtr Handle;
    internal ulong CyclesBefore;
    internal int ReadyCount;
}

// Measures a phase on a thread of its own: after the lead-in, until the phase ends, it samples whether each of the
// Editor's threads is ready but without a CPU.
public class RzePhaseSampler
{
    [StructLayout(LayoutKind.Sequential)]
    struct SystemThreadInformation
    {
        public long KernelTime, UserTime, CreateTime;
        public uint WaitTime;
        public IntPtr StartAddress, ProcessId, ThreadId;
        public int Priority, BasePriority;
        public uint ContextSwitches;
        public int State, WaitReason;
    }

    [DllImport("ntdll.dll")] static extern int NtQueryInformationThread(IntPtr thread, int kind, out SystemThreadInformation value, int length, IntPtr returned);
    [DllImport("ntdll.dll", EntryPoint = "NtQueryInformationThread")] static extern int NtQueryThreadAddress(IntPtr thread, int kind, out IntPtr value, int length, IntPtr returned);
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, int id);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll")] static extern bool QueryThreadCycleTime(IntPtr thread, out ulong cycles);
    [DllImport("kernel32.dll")] static extern IntPtr CreateWaitableTimerExW(IntPtr attributes, IntPtr name, uint flags, uint access);
    [DllImport("kernel32.dll")] static extern bool SetWaitableTimer(IntPtr timer, ref long due, int period, IntPtr routine, IntPtr argument, bool resume);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
    [DllImport("kernel32.dll")] static extern uint SetThreadExecutionState(uint flags);

    const int k_threadStartAddress = 9;         // ThreadQuerySetWin32StartAddress
    const int k_threadSystemInformation = 40;   // ThreadSystemThreadInformation: the thread's entry in the system's list
    const uint k_queryThread = 0x0040;          // THREAD_QUERY_INFORMATION
    const uint k_highResolutionTimer = 2;       // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    const uint k_timerAllAccess = 0x1F0003;
    const uint k_keepDisplayOn = 3;             // ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED
    // Ready to run: in a CPU's queue, picked to run next on one, or about to be queued
    const int k_ready = 1, k_standby = 3, k_deferredReady = 7;

    readonly int m_processId;
    readonly double m_leadIn, m_seconds;
    readonly long m_ownMask;
    readonly Thread m_thread;
    Exception m_error;

    public List<RzeSampledThread> Threads = new List<RzeSampledThread>();
    public DateTime Start, End;
    public int SampleCount;
    // The share of the samples in which the Editor had the focus
    public double FocusedShare;
    // Whose window had it instead, the last time it wasn't the Editor's. 0 if it always was, or no window had it.
    public int OtherFocusedProcess;
    // False if Windows refused a thread's state, so no WaitMsPerSecond counts
    public bool HasWaits = true;

    // ownMask: the hardware threads the sampler itself runs on
    public RzePhaseSampler(int processId, double leadIn, double seconds, long ownMask)
    {
        m_processId = processId;
        m_leadIn = leadIn;
        m_seconds = seconds;
        m_ownMask = ownMask;
        m_thread = new Thread(() => { try { Run(); } catch (Exception error) { m_error = error; } });
        m_thread.IsBackground = true;
        m_thread.Start();
    }

    // In short waits, so stopping the test doesn't have to wait for the phase to end
    public bool IsDone() { return m_thread.Join(100); }

    public string GetError() { return m_error == null ? null : m_error.Message; }

    static double ToMs(long ticks) { return ticks * 1000.0 / Stopwatch.Frequency; }

    void Run()
    {
        RzeThreadTestNative.LimitCurrentThread(m_ownMask);
        // Nobody touches the mouse during a test, and a display that turns off changes how frames are shown
        SetThreadExecutionState(k_keepDisplayOn);
        long phaseStart = Stopwatch.GetTimestamp();
        Thread.Sleep((int)(m_leadIn * 1000));

        using (Process process = Process.GetProcessById(m_processId))
        {
            foreach (ProcessThread item in process.Threads)
            {
                RzeSampledThread thread = new RzeSampledThread();
                thread.Id = item.Id;
                thread.Handle = OpenThread(k_queryThread, false, item.Id);
                if (thread.Handle == IntPtr.Zero) { continue; } // It ended since the listing
                IntPtr address;
                if (NtQueryThreadAddress(thread.Handle, k_threadStartAddress, out address, IntPtr.Size, IntPtr.Zero) >= 0) { thread.StartAddress = address.ToInt64(); }
                Threads.Add(thread);
            }
        }

        IntPtr timer = CreateWaitableTimerExW(IntPtr.Zero, IntPtr.Zero, k_highResolutionTimer, k_timerAllAccess);
        try
        {
            foreach (RzeSampledThread thread in Threads) { QueryThreadCycleTime(thread.Handle, out thread.CyclesBefore); }
            Start = DateTime.UtcNow;
            int focusedCount = 0;
            Random random = new Random(1);
            while (ToMs(Stopwatch.GetTimestamp() - phaseStart) < m_seconds * 1000)
            {
                WaitForNextSample(timer, random);
                foreach (RzeSampledThread thread in Threads)
                {
                    SystemThreadInformation information;
                    if (NtQueryInformationThread(thread.Handle, k_threadSystemInformation, out information, Marshal.SizeOf(typeof(SystemThreadInformation)), IntPtr.Zero) < 0)
                    {
                        HasWaits = false;
                        continue;
                    }
                    if (information.State == k_ready || information.State == k_standby || information.State == k_deferredReady) { ++thread.ReadyCount; }
                }
                int focused = RzeThreadTestNative.GetFocusedProcess();
                if (focused == m_processId) { ++focusedCount; }
                else if (focused != 0) { OtherFocusedProcess = focused; }
                ++SampleCount;
            }
            End = DateTime.UtcNow;
            FocusedShare = (double)focusedCount / SampleCount;
            foreach (RzeSampledThread thread in Threads)
            {
                ulong cycles;
                QueryThreadCycleTime(thread.Handle, out cycles);
                thread.Cycles = cycles - thread.CyclesBefore;
                thread.WaitMsPerSecond = 1000.0 * thread.ReadyCount / SampleCount;
            }
        }
        finally
        {
            foreach (RzeSampledThread thread in Threads) { CloseHandle(thread.Handle); }
            if (timer != IntPtr.Zero) { CloseHandle(timer); }
        }
    }

    // The timer fires on the system's ticks, and so do the Editor's own sleeps. The random part keeps the samples from
    // always landing where its threads wake, which would count too much waiting.
    static void WaitForNextSample(IntPtr timer, Random random)
    {
        long due = -5000; // 0.5 ms from now, in 100 ns
        if (timer != IntPtr.Zero && SetWaitableTimer(timer, ref due, 0, IntPtr.Zero, IntPtr.Zero, false)) { WaitForSingleObject(timer, 1000); }
        else { Thread.Sleep(1); }
        double spinMs = random.NextDouble();
        long start = Stopwatch.GetTimestamp();
        while (ToMs(Stopwatch.GetTimestamp() - start) < spinMs) { }
    }
}
'@

function ConvertTo-CpuList([long]$mask) {
	(0..63 | Where-Object { $mask -band ([long]1 -shl $_) }) -join ','
}

# count hardware threads on as few cores as they fit, as a smaller CPU of the same kind has them
function Select-HardwareThreads([int]$count) {
	$usable = (Get-Process -Id $PID).ProcessorAffinity.ToInt64()
	$picked = [long]0
	$left = $count
	foreach ($core in [RzeThreadTestNative]::GetCoreMasks()) {
		foreach ($cpu in 0..63) {
			$bit = [long]1 -shl $cpu
			if ($left -gt 0 -and ($core -band $usable -band $bit)) { $picked = $picked -bor $bit; $left-- }
		}
	}
	if ($left -gt 0) { throw "threadtest needs $count hardware threads; $($count - $left) can be used here" }
	return $picked
}

# As JobScheduler::ComputeWorkerCount: all but the main thread's, the render thread's and a spare, from 4 to 16
function Get-DefaultWorkerCount([int]$hardwareThreads) { [Math]::Min([Math]::Max($hardwareThreads - 3, 4), 16) }

# One phase: the sampler's results, and the job load's answer (nothing without one)
function Invoke-ThreadTestPhase($phaseInfo, [int]$harnessPid, [long]$mask) {
	# Off the Editor's hardware threads, if there are others
	$usable = (Get-Process -Id $PID).ProcessorAffinity.ToInt64()
	$others = $usable -band (-bnot $mask)
	$busy = if ($phaseInfo.IsBusy) { New-Object RzeBusyProgram $mask }
	try {
		$sampler = New-Object RzePhaseSampler $harnessPid, $threadTestLeadInSeconds, $Phase, $(if ($others) { $others } else { $usable })
		$load = if ($phaseInfo.Lane) {
			Invoke-Harness @{ cmd = 'jobload'; seconds = $Phase; lane = $phaseInfo.Lane; folder = $Folder } ($Phase + 30)
		}
		while (-not $sampler.IsDone()) { }
	}
	finally { if ($busy) { $busy.Stop() } }

	$alive = Get-HarnessAlive
	if (-not $alive.running) { throw "The Editor exited during the test (code $($alive.code)); see $harnessAppLog" }
	if ($sampler.GetError()) { throw "Couldn't measure the '$($phaseInfo.Name)' phase: $($sampler.GetError())" }
	if ($load.failed) { throw "$($load.failed) of the job load's $($load.jobs) images couldn't be decoded" }
	[pscustomobject]@{ Name = $phaseInfo.Name; Sampler = $sampler; Load = $load; Frames = $null; MainWait = $null; RenderWait = $null; Jobs = $null }
}

# Whether the Editor kept the focus for the phase. A moment without it (a notification, say) is let through.
function Test-HadFocus($sampler) { $sampler.FocusedShare -ge 0.99 }

function Get-OtherFocusNote($sampler) {
	$other = if ($sampler.OtherFocusedProcess) { Get-Process -Id $sampler.OtherFocusedProcess -ErrorAction SilentlyContinue }
	if ($other) { "$($other.ProcessName) had it" } else { 'no window had it, or one that has gone' }
}

# The render thread's id, from the quiet phase. No thread has a name Windows knows, and the graphics driver's own threads
# can use more CPU than it. Those start in the driver's DLL, though, and the engine's in the C runtime.
function Find-RenderThread($sampler, $process, [int]$mainThread) {
	$runtime = @($process.Modules | Where-Object { $_.ModuleName -match '^ucrtbased?\.dll$' })
	$engineThreads = @($sampler.Threads | Where-Object {
		$address = $_.StartAddress
		$_.Id -ne $mainThread -and ($runtime | Where-Object { $address -ge $_.BaseAddress.ToInt64() -and $address -lt $_.BaseAddress.ToInt64() + $_.ModuleMemorySize })
	} | Sort-Object Cycles -Descending)
	# At least a million cycles, so two idle threads aren't told apart by chance
	$next = if ($engineThreads.Count -gt 1) { [Math]::Max($engineThreads[1].Cycles, 1e6) } else { 1e6 }
	if (-not $engineThreads -or $engineThreads[0].Cycles -lt $threadTestRenderThreadMargin * $next) {
		throw "Couldn't tell which thread is the render thread: none of the engine's is busy enough, or two are"
	}
	return $engineThreads[0].Id
}

# Gives each phase the capture's frames in its window. The file has no clock times, but the last frame ended as the
# capture was written, so each frame's place is counted back from there.
function Add-PhaseFrames($phases, [string]$capture) {
	$end = (Get-Item $capture).LastWriteTimeUtc
	$frameMs = [double[]]@([IO.File]::ReadAllLines($capture) | Select-Object -Skip 1 | ForEach-Object { $_.Substring(0, $_.IndexOf(',')) })
	# Each phase's window, in ms before the capture's end
	$windows = @($phases | ForEach-Object { , @(($end - $_.Sampler.Start).TotalMilliseconds, ($end - $_.Sampler.End).TotalMilliseconds) })
	$inWindow = @($phases | ForEach-Object { , (New-Object System.Collections.Generic.List[double]) })
	$frameEnd = 0.0
	for ($frame = $frameMs.Count - 1; $frame -ge 0; $frame--) {
		$frameStart = $frameEnd + $frameMs[$frame]
		for ($index = 0; $index -lt $windows.Count; $index++) {
			if ($frameStart -le $windows[$index][0] -and $frameEnd -ge $windows[$index][1]) { $inWindow[$index].Add($frameMs[$frame]) }
		}
		$frameEnd = $frameStart
	}
	if ($frameEnd -lt $windows[0][0] -or $windows[-1][1] -lt 0) { throw "The capture doesn't cover every phase ($capture)" }
	for ($index = 0; $index -lt $windows.Count; $index++) { $phases[$index].Frames = $inWindow[$index].ToArray() }
}

# Ends the session on this pipe, wherever it's got to, and puts imgui.ini back. Only the test's own: the pipe's name is
# new for each launch, and only that session's helper has it on its command line.
function Stop-ThreadTestSession([string]$pipe) {
	$helper = Get-CimInstance Win32_Process -Filter "Name = 'powershell.exe' AND CommandLine LIKE '%$pipe%'" |
		Where-Object { $_.ProcessId -ne $PID } | Select-Object -First 1
	if ($helper) {
		# Its harness first, so a request the helper is still waiting on ends now
		Get-CimInstance Win32_Process -Filter "ParentProcessId = $($helper.ProcessId) AND Name = 'EditorHarness.exe'" |
			ForEach-Object { Stop-Process -Id $_.ProcessId -Force -Confirm:$false -ErrorAction SilentlyContinue }
		$script:harnessPipeName = $pipe
		# Still starting, maybe: it answers once it's up, and has ended its harness by then
		try { $null = Send-HelperLine '@stop' 30000 }
		catch { Stop-Process -Id $helper.ProcessId -Force -Confirm:$false -ErrorAction SilentlyContinue }
	}
	elseif (-not (Test-Path $harnessStateFile) -or (Get-Content $harnessStateFile -Raw | ConvertFrom-Json).PipeName -ne $pipe) {
		# The launch was refused, or never got as far as a session. Any session here is someone else's, and so is its layout.
		return
	}
	Remove-SessionRecord $pipe
	$null = Restore-ImguiIni
}

# One launch, through every phase
function Invoke-ThreadTestRun([long]$mask, [int]$workerCount, [string]$capture) {
	$duration = $threadTestPhases.Count * ($Phase + $threadTestSlackSeconds) + $threadTestSlackSeconds
	$pipe = "rze-driver-$([guid]::NewGuid().ToString('N'))"
	$appArguments = "-workers $workerCount -perfcapture `"$capture`" -perfwarmup $threadTestWarmupSeconds -perfduration $duration -maxfps $threadTestMaxFps"
	$isClosed = $false
	try {
		$null = & $driverPath launch -Harness -Config $Config -Scene $Scene -Cpus (ConvertTo-CpuList $mask) -PipeName $pipe -OwnerPid $PID `
			-SettleSeconds ($threadTestWarmupSeconds + 1) -AppArgs $appArguments
		$script:harnessPipeName = $pipe
		$process = Get-Process -Id (Get-HarnessAlive).pid
		if ($process.ProcessorAffinity.ToInt64() -ne $mask) { throw 'The Editor isn''t limited to the hardware threads asked for' }
		$mainThread = [RzeThreadTestNative]::GetWindowThread($process.MainWindowHandle)

		$phases = @()
		foreach ($phaseInfo in $threadTestPhases) {
			$measured = Invoke-ThreadTestPhase $phaseInfo $process.Id $mask
			if ($measured.Load -and $measured.Load.workers -ne $workerCount) {
				throw "The Editor runs $($measured.Load.workers) workers, not the $workerCount asked for"
			}
			$phases += $measured
			# Windows doesn't let a program take the focus from one that's in use, so later launches would go the same way
			if ($phases.Count -eq 1 -and -not (Test-HadFocus $measured.Sampler)) {
				throw "The Editor didn't have the focus ($(Get-OtherFocusNote $measured.Sampler)). Windows favours the focused program, so the numbers wouldn't count. Start the test from the window in use, then leave the PC alone"
			}
			if ($phases.Count -eq 1) { $renderThread = Find-RenderThread $measured.Sampler $process $mainThread }
		}
		# The Editor closes by itself once it has written the capture. In short waits, so the test can be stopped.
		$deadline = (Get-Date).AddSeconds($duration + 30)
		while ((Get-HarnessAlive).running) {
			if ((Get-Date) -gt $deadline) { throw "The Editor didn't finish its capture; see $harnessAppLog" }
			Start-Sleep -Milliseconds 250
		}
		# Fails if it didn't exit cleanly
		$null = & $driverPath close
		$isClosed = $true
	}
	finally {
		# Stopped by the user too
		if (-not $isClosed) { Stop-ThreadTestSession $pipe }
	}
	if (-not (Test-Path $capture)) { throw "The Editor wrote no capture; see $harnessAppLog" }

	Add-PhaseFrames $phases $capture
	foreach ($item in $phases) {
		if ($item.Sampler.HasWaits) {
			$item.MainWait = ($item.Sampler.Threads | Where-Object { $_.Id -eq $mainThread }).WaitMsPerSecond
			$item.RenderWait = ($item.Sampler.Threads | Where-Object { $_.Id -eq $renderThread }).WaitMsPerSecond
		}
		if ($item.Load) { $item.Jobs = $item.Load.jobs / $item.Load.seconds }
	}
	return , $phases
}

function Get-Percentile([double[]]$values, [double]$share) {
	$ordered = [double[]]$values.Clone()
	[Array]::Sort($ordered)
	return $ordered[[Math]::Min($ordered.Count - 1, [int][Math]::Floor($ordered.Count * $share))]
}

# The mean, or a dash if a run has no figure
function Format-Mean($values, [string]$format) {
	if (@($values | Where-Object { $null -eq $_ }).Count) { return '-' }
	return ($values | Measure-Object -Average).Average.ToString($format)
}

# A row for each phase, its runs' frames taken together; p99 is also given for each run, to show their spread
function Get-ThreadTestTable($runResults) {
	'| phase | p50 ms | p95 ms | p99 ms | p99 by run | worst ms | main waits, ms/s | render waits, ms/s | jobs/s |'
	'| -- | -- | -- | -- | -- | -- | -- | -- | -- |'
	for ($index = 0; $index -lt $threadTestPhases.Count; $index++) {
		$phases = @($runResults | ForEach-Object { $_[$index] })
		$frames = [double[]]@($phases | ForEach-Object { $_.Frames })
		$byRun = @($phases | ForEach-Object { (Get-Percentile $_.Frames 0.99).ToString('F2') }) -join ', '
		$jobs = if ($phases[0].Load) { Format-Mean $phases.Jobs 'F0' } else { '' }
		'| {0} | {1:F2} | {2:F2} | {3:F2} | {4} | {5:F2} | {6} | {7} | {8} |' -f $phases[0].Name, (Get-Percentile $frames 0.5),
			(Get-Percentile $frames 0.95), (Get-Percentile $frames 0.99), $byRun, ($frames | Measure-Object -Maximum).Maximum,
			(Format-Mean $phases.MainWait 'F1'), (Format-Mean $phases.RenderWait 'F1'), $jobs
	}
}

function Invoke-ThreadTest {
	# Everything it needs, before anything starts
	$counts = @(foreach ($count in (($Threads -join ',') -split ',')) {
		if ($count -notmatch '^\s*\d{1,2}\s*$') { throw '-Threads takes numbers, e.g. 4,8,16' }
		[int]$count
	})
	if (@($counts | Where-Object { $_ -lt 1 }).Count -or $Runs -lt 1 -or $Phase -lt 5) { throw '-Threads and -Runs take at least 1, -Phase at least 5 seconds' }
	if ($Workers -and ($Workers -lt 2 -or $Workers -gt 16)) { throw '-Workers takes 2 to 16, as the engine''s -workers does' }
	if ($Config -eq 'retail') { throw 'threadtest needs a debug or development build: retail has no -perfcapture' }
	if (-not $Scene) { $Scene = 'Sponza.scene' }
	if (-not (Test-Path (Join-Path $repoRoot "RZE\Assets\Scenes\$Scene") -PathType Leaf)) { throw "No scene called $Scene in RZE\Assets\Scenes" }
	$images = Join-Path $repoRoot "RZE\$Folder"
	if ([IO.Path]::IsPathRooted($Folder) -or -not (Test-Path $images -PathType Container) -or
		-not (Get-ChildItem $images -Recurse -File -Filter *.png | Select-Object -First 1)) {
		throw "-Folder takes a folder with PNG images, relative to RZE\: $Folder isn't one"
	}
	if (-not ('RzePhaseSampler' -as [type])) { Add-Type -TypeDefinition $threadTestSource }
	$sizes = @(foreach ($count in $counts) {
		[pscustomobject]@{ Count = $count; Mask = (Select-HardwareThreads $count); Workers = $(if ($Workers) { $Workers } else { Get-DefaultWorkerCount $count }); Runs = @() }
	})
	# The test's launches are harness sessions, which Assert-CanLaunch reads from here
	$Harness = [switch]$true
	Assert-CanLaunch

	# The table's numbers are written the same way whatever the system's language
	[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
	# The Editor and the busy program take their priority from this process, and one started in the background may have a low one
	(Get-Process -Id $PID).PriorityClass = 'Normal'

	$folderOut = Join-Path $stateDir ("threadtest\{0:yyyyMMdd-HHmmss-fff}" -f (Get-Date))
	New-Item -ItemType Directory -Force $folderOut | Out-Null
	# Every size once, then every size again, so what drifts over the test reaches them all
	for ($run = 1; $run -le $Runs; $run++) {
		foreach ($size in $sizes) {
			Write-Host "run $run of ${Runs}: $($size.Count) hardware threads, $($size.Workers) workers"
			$capture = Join-Path $folderOut "$($size.Count)threads-run$run.csv"
			$size.Runs += , (Invoke-ThreadTestRun $size.Mask $size.Workers $capture)
		}
	}

	foreach ($size in $sizes) {
		"`n$($size.Count) hardware threads ($(ConvertTo-CpuList $size.Mask)), $($size.Workers) workers, ${Scene}:"
		Get-ThreadTestTable $size.Runs
	}
	$samplers = @($sizes | ForEach-Object { $_.Runs } | ForEach-Object { $_ } | ForEach-Object { $_.Sampler })
	''
	if (@($samplers | Where-Object { -not $_.HasWaits }).Count) {
		'How long the threads waited for a CPU is missing: Windows didn''t give their states.'
	} else {
		$intervals = $samplers | ForEach-Object { ($_.End - $_.Start).TotalMilliseconds / $_.SampleCount }
		'The waits are sampled, every {0:F1} ms on average. They tend to read a little low.' -f ($intervals | Measure-Object -Average).Average
	}
	$unfocused = @($samplers | Where-Object { -not (Test-HadFocus $_) }).Count
	if ($unfocused) {
		"WARNING: the Editor didn't have the focus throughout $unfocused of $($samplers.Count) phases. Windows favours the focused program, so don't trust these numbers."
	} else {
		'The Editor had the focus in every phase.'
	}
	"Each run's frames: $folderOut"
}
