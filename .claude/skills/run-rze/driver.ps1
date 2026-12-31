<#
Drives the RZE Editor (native Win32 + DX11 + Dear ImGui) with real mouse/keyboard input.
One action per invocation; state lives in the running Editor.exe process.

  driver.ps1 launch [-Scene DrawLineTest.scene] [-Config development] [-SettleSeconds 5] [-KeepImguiIni]
                    [-AppArgs '-gfxvalidation']
                                               # without -Scene, the Editor opens its own start scene;
                                               # backs up RZE\Config\imgui.ini, which close and quit put back;
                                               # -AppArgs is more of the app's command line, after any -scene
  driver.ps1 shot   [-Out <path.png>]          # client-area screenshot; default $env:TEMP\rze-shots\<timestamp>.png
  driver.ps1 click  -X <int> -Y <int>          # client-area pixel coords (same space as screenshots)
  driver.ps1 move   -X <int> -Y <int>          # moves the pointer there without clicking (a hover)
  driver.ps1 drag   -X <int> -Y <int> -X2 <int> -Y2 <int>
                    # click, dblclick and drag take -Mods ctrl,shift,alt (held around the buttons; harness only)
  driver.ps1 key    -Keys '<SendKeys string>'  # e.g. '^a45{ENTER}' to replace an ImGui float field
  driver.ps1 info                              # window title + client size
  driver.ps1 alive                             # running / responding?
  driver.ps1 close  [-TimeoutSeconds 30]       # closes the window like a user would, so the editor shuts down normally;
                                               # fails if it crashes on the way out or is still open after the timeout
  driver.ps1 quit                              # kills the Editor (unsaved scene edits are discarded)
  driver.ps1 scroll -X <int> -Y <int> -Notches <int>   # wheel notches at a point; + is away from you (zooms in)

With launch -Harness, the session runs EditorHarness.exe instead: input, screenshots and questions go through the app
itself (JSON lines on its stdin), so the real cursor and focus are left alone and the window may be covered. Every
command above goes through it, and these work only there:
  driver.ps1 state                             # scene, modified, selection, undo, objects
  driver.ps1 object -Name <name>               # one object's GUID, parent, components and transform
  driver.ps1 realinput -On on|off              # let the real mouse and keyboard through, or block them (the default)
  driver.ps1 jobload [-Seconds 10] [-Lane foreground|background] [-Folder Assets/3D/Sponza]
                                               # keep the job system's workers busy decoding the folder's PNG images
launch -Harness also takes -Cpus 0-3,16-19, to run the app on those hardware threads only.

  driver.ps1 threadtest [-Threads 4,8,16] [-Runs 2] [-Phase 15] [-Workers N] [-Scene Sponza.scene]
                                               # how the main and render threads do while the workers are busy
                                               # (threadtest.ps1). It launches and closes sessions of its own.

  driver.ps1 editors                           # every Editor open on this machine, this worktree's first

Every command but editors concerns this worktree's Editor only, and close and quit only one that launch started. One
Editor runs at a time on the machine, and lanes wait in line for it, so launch and threadtest only work through
rz-workflow run and rz-workflow do threadtest.
#>
param(
	[Parameter(Mandatory, Position = 0)]
	[ValidateSet('launch', 'shot', 'click', 'dblclick', 'move', 'drag', 'scroll', 'key', 'info', 'alive', 'close', 'quit', 'state', 'object', 'realinput', 'jobload', 'threadtest', 'editors', 'helper')]
	[string] $Action,
	# launch: a scene in RZE\Assets\Scenes. Without it the app gets no -scene, and the Editor opens its own start scene.
	[string] $Scene,
	[ValidateSet('debug', 'development', 'retail')] [string] $Config = 'development',
	[int] $SettleSeconds = 5,
	# launch: how long to wait for the window. close: how long to wait for the process to exit (30 unless given).
	[int] $TimeoutSeconds = 90,
	[string] $Out,
	[int] $X, [int] $Y,
	[int] $X2, [int] $Y2,
	[string] $Keys,
	# launch: keep the layout the run leaves, instead of putting imgui.ini back as it was
	[switch] $KeepImguiIni,
	# launch: run EditorHarness.exe, and drive it through its stdin
	[switch] $Harness,
	# launch: more arguments for the app, as one string after any -scene, e.g. '-gfxvalidation' or '-gfxvalidation 0'
	[string] $AppArgs,
	# -AppArgs, base64-encoded: from dev.py to launch, and from launch -Harness to the helper
	[string] $EncodedAppArgs,
	# launch -Harness: run the app on these hardware threads only, e.g. '0-3,16-19'. The engine still sizes its worker pool
	# for the whole CPU: -AppArgs '-workers N' sets that.
	[string[]] $Cpus,
	# helper: the pipe it answers on. launch -Harness makes a new one, unless threadtest gives it its own.
	[string] $PipeName,
	# helper, and launch for threadtest: the session ends with this process, however that ends
	[int] $OwnerPid,
	[int] $Notches,
	# click, dblclick, drag in a harness session: modifiers held around the press and release, e.g. -Mods ctrl
	[ValidateSet('ctrl', 'shift', 'alt')] [string[]] $Mods,
	[string] $Name,
	[ValidateSet('on', 'off')] [string] $On,
	# jobload: how long, on which lane, and the PNG images to decode (relative to RZE\). threadtest takes -Folder too.
	[double] $Seconds = 10,
	[ValidateSet('foreground', 'background')] [string] $Lane = 'foreground',
	[string] $Folder = 'Assets/3D/Sponza',
	# threadtest: the numbers of hardware threads to test, launches for each, seconds for each phase, and how many
	# workers to run (0: as many as the engine would on that CPU)
	[string[]] $Threads = '4,8,16',
	[int] $Runs = 2,
	[int] $Phase = 15,
	[int] $Workers
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$buildDir = Join-Path $repoRoot "RZE\_build\$Config"
# threadtest.ps1 calls the driver through this: $PSCommandPath is its own path in there
$driverPath = $PSCommandPath

# Hardware threads as an affinity mask, from a list such as '0-3,16-19'. It holds the first 64, Windows' first processor
# group. PowerShell passes an unquoted 0,1 as an array, and powershell -File as one string, so both are taken.
function ConvertTo-CpuMask([string[]]$list) {
	$mask = [long]0
	foreach ($range in (($list -join ',') -split ',')) {
		if ($range -notmatch '^\s*(\d{1,2})(?:-(\d{1,2}))?\s*$') { throw "-Cpus takes hardware threads, e.g. '0-3,16-19': '$range' isn't one" }
		$first = [int]$Matches[1]
		$last = if ($Matches[2]) { [int]$Matches[2] } else { $first }
		if ($last -lt $first -or $last -ge [Math]::Min([Environment]::ProcessorCount, 64)) {
			throw "-Cpus: this CPU has no hardware threads $range (it has 0-$([Environment]::ProcessorCount - 1))"
		}
		foreach ($cpu in $first..$last) { $mask = $mask -bor ([long]1 -shl $cpu) }
	}
	return $mask
}
# 0 leaves the app the whole CPU
$cpuMask = if ($Cpus) { ConvertTo-CpuMask $Cpus } else { [long]0 }
if ($Cpus -and $Action -eq 'launch' -and -not $Harness) { throw '-Cpus needs a harness session: launch -Harness' }
# The helper is started with powershell -File, which gets its arguments with the quotes already stripped and can take
# one starting with - (as '-gfxvalidation' does) for a parameter name, so launch -Harness hands it -AppArgs encoded
if ($EncodedAppArgs) { $AppArgs = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($EncodedAppArgs)) }
# The app's command line, for both launches. Empty when there's neither.
$appCommandLine = @($(if ($Scene) { "-scene $Scene" }), $AppArgs).Where({ $_ }) -join ' '
$appArgsNote = "$(if ($AppArgs) { " args='$AppArgs'" })$(if ($Cpus) { " cpus=$($Cpus -join ',')" })"

# What a session leaves for the next call, which is a process of its own. In the worktree, so each has its own, and
# removing a worktree removes it.
$stateDir = Join-Path $repoRoot 'RZE\_build\driver'

# Every Editor run rewrites imgui.ini, which often holds a layout the user means to keep (CLAUDE.md). launch copies it
# here, and close and quit put it back once the Editor has exited, as driver.py does. A file, since each call is a
# process of its own; one a session left (it died before close or quit) is put back by the next launch.
$imguiIni = Join-Path $repoRoot 'RZE\Config\imgui.ini'
$imguiIniBackup = Join-Path $stateDir 'imgui.ini.backup'
# In place of the backup when there was no layout (it isn't tracked, so a fresh clone has none): putting that back
# removes the one the session wrote, and the next Editor run builds the default layout again
$imguiIniAbsent = Join-Path $stateDir 'imgui.ini.absent'

function Restore-ImguiIni {
	if (Test-Path $imguiIniBackup) {
		Copy-Item $imguiIniBackup $imguiIni -Force
		# A copy keeps the backup's date; a new one, so nothing mistakes it for the old file
		(Get-Item $imguiIni).LastWriteTime = Get-Date
		Remove-Item $imguiIniBackup -Force
		return $true
	}
	if (Test-Path $imguiIniAbsent) {
		if (Test-Path $imguiIni) { Remove-Item $imguiIni -Force }
		Remove-Item $imguiIniAbsent -Force
		return $true
	}
	return $false
}

function Backup-ImguiIni {
	$restored = Restore-ImguiIni
	New-Item -ItemType Directory -Force $stateDir | Out-Null
	if (Test-Path $imguiIni) {
		Copy-Item $imguiIni $imguiIniBackup -Force
	} else {
		New-Item -ItemType File -Force $imguiIniAbsent | Out-Null
	}
	return $restored
}

function Get-RestoreNote {
	if (Restore-ImguiIni) { '; imgui.ini restored' } else { '' }
}

# ---------------------------------------------------------------------------------------------------------------------
# Harness sessions. Each call is a process of its own, so a hidden helper (driver.ps1 helper) holds EditorHarness's
# stdin and stdout for the session. Calls reach it through a named pipe, one request line and one answer line each.

$harnessStateFile = Join-Path $stateDir 'harness-session.json'
$harnessAppLog = Join-Path $stateDir 'harness-app.log'
# The session's pipe. Pipes are named for the whole machine, so launch makes a new name and the session's file keeps it.
$harnessPipeName = $PipeName

$harnessHelperSource = @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

// Owns EditorHarness.exe for a session. A thread reads its stdout: "RZEHARNESS {json}" answers are kept by id, and
// everything else goes to the app log. Requests come in on a named pipe, one line each:
//   <seconds> {json}   a harness command, sent with the next id; answered with the harness's reply
//   @ready <seconds>   waits for the harness's ready event
//   @alive             whether it's running, and its exit code once it isn't
//   @wait-exit <s>     waits for it to exit
//   @stop              kills it if it's still running, and ends the helper
public static class RzeHarnessHelper
{
    static Process s_process;
    static StreamWriter s_stdin;
    static readonly object s_gate = new object();
    static readonly Dictionary<long, string> s_replies = new Dictionary<long, string>();
    static bool s_isReady;
    static long s_nextId;
    static volatile bool s_isOwnerGone;
    static readonly Regex s_id = new Regex("^\\{\"id\":(-?\\d+)");
    const string k_prefix = "RZEHARNESS ";

    // Whether the session ended because its owner did
    public static bool IsOwnerGone { get { return s_isOwnerGone; } }

    // cpuMask limits the harness to those hardware threads (0: no limit). With an ownerPid, the session ends when that
    // process does.
    public static int Run(string exe, string arguments, string workingDirectory, string pipeName, string logPath, long cpuMask, int ownerPid)
    {
        // Without this, Process.Start writes a UTF-8 byte order mark to the harness's stdin
        Console.InputEncoding = new UTF8Encoding(false);
        ProcessStartInfo info = new ProcessStartInfo(exe, arguments);
        info.WorkingDirectory = workingDirectory;
        info.UseShellExecute = false;
        info.CreateNoWindow = true;
        info.RedirectStandardInput = true;
        info.RedirectStandardOutput = true;
        info.StandardOutputEncoding = new UTF8Encoding(false);
        // A process starts with its parent's affinity, so the harness has its limit from its first thread on
        Process self = Process.GetCurrentProcess();
        IntPtr ownAffinity = self.ProcessorAffinity;
        if (cpuMask != 0) { self.ProcessorAffinity = new IntPtr(cpuMask); }
        s_process = Process.Start(info);
        self.ProcessorAffinity = ownAffinity;
        s_stdin = s_process.StandardInput;
        s_stdin.AutoFlush = true;

        Thread reader = new Thread(() => ReadOutput(logPath));
        reader.IsBackground = true;
        reader.Start();

        if (ownerPid != 0)
        {
            Thread watcher = new Thread(() => WatchOwner(ownerPid));
            watcher.IsBackground = true;
            watcher.Start();
        }

        try { return Serve(pipeName); }
        finally
        {
            // However the helper ends, it doesn't leave the harness running with nobody to drive or close it
            if (!s_process.HasExited) { s_process.Kill(); s_process.WaitForExit(15000); }
        }
    }

    static void WatchOwner(int ownerPid)
    {
        try { Process.GetProcessById(ownerPid).WaitForExit(); }
        catch (ArgumentException) { } // It has already gone
        s_isOwnerGone = true;
        // So a request that's waiting for the harness ends too
        try { s_process.Kill(); }
        catch (InvalidOperationException) { } // It has already exited
        catch (System.ComponentModel.Win32Exception) { } // It's exiting now
    }

    static int Serve(string pipeName)
    {
        DateTime exitedAt = DateTime.MaxValue;
        while (true)
        {
            using (NamedPipeServerStream server = new NamedPipeServerStream(pipeName, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous))
            {
                IAsyncResult waiting = server.BeginWaitForConnection(null, null);
                // Once the harness is gone, a helper nobody asks about for a minute stops by itself
                while (!waiting.AsyncWaitHandle.WaitOne(1000))
                {
                    if (s_isOwnerGone) { return 0; }
                    if (s_process.HasExited && exitedAt == DateTime.MaxValue) { exitedAt = DateTime.Now; }
                    if ((DateTime.Now - exitedAt).TotalSeconds > 60) { return 0; }
                }
                server.EndWaitForConnection(waiting);
                StreamReader request = new StreamReader(server, new UTF8Encoding(false));
                StreamWriter answer = new StreamWriter(server, new UTF8Encoding(false));
                answer.AutoFlush = true;
                string line = request.ReadLine() ?? "";
                bool stop = line.StartsWith("@stop");
                string reply;
                try { reply = Handle(line); }
                catch (Exception e) { reply = "{\"ok\":false,\"error\":" + Quote("helper: " + e.Message) + "}"; }
                try
                {
                    answer.WriteLine(reply);
                    server.WaitForPipeDrain();
                }
                catch (IOException) { } // The caller was stopped while it waited. The session goes on without it.
                if (stop) { return 0; }
            }
        }
    }

    static string Handle(string line)
    {
        if (line.StartsWith("@ready"))
        {
            DateTime deadline = DateTime.Now.AddSeconds(Seconds(line));
            lock (s_gate)
            {
                while (!s_isReady && !s_process.HasExited && DateTime.Now < deadline) { Monitor.Wait(s_gate, 200); }
                return s_isReady ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"the harness didn't get ready" + (s_process.HasExited ? " (it exited)" : "") + "\"}";
            }
        }
        if (line.StartsWith("@alive")) { return Alive(); }
        if (line.StartsWith("@wait-exit"))
        {
            s_process.WaitForExit((int)(Seconds(line) * 1000));
            return Alive();
        }
        if (line.StartsWith("@stop"))
        {
            if (!s_process.HasExited) { s_process.Kill(); s_process.WaitForExit(15000); }
            return Alive();
        }

        int space = line.IndexOf(' ');
        double timeout = double.Parse(line.Substring(0, space), System.Globalization.CultureInfo.InvariantCulture);
        string json = line.Substring(space + 1).Trim();
        if (s_process.HasExited) { return "{\"ok\":false,\"error\":\"the app has exited (code " + s_process.ExitCode + ")\"}"; }
        long id;
        lock (s_gate) { id = ++s_nextId; }
        // The id goes first, as the harness's own answers have it
        s_stdin.WriteLine("{\"id\":" + id + (json.Length > 2 ? "," + json.Substring(1) : "}"));
        DateTime until = DateTime.Now.AddSeconds(timeout);
        lock (s_gate)
        {
            while (!s_replies.ContainsKey(id))
            {
                if (s_process.HasExited) { return "{\"ok\":false,\"exited\":true,\"error\":\"no answer: the app exited\"}"; }
                if (DateTime.Now > until) { return "{\"ok\":false,\"error\":\"no answer from the harness after " + timeout + " s\"}"; }
                Monitor.Wait(s_gate, 100);
            }
            string reply = s_replies[id];
            s_replies.Remove(id);
            return reply;
        }
    }

    static void ReadOutput(string logPath)
    {
        using (StreamWriter log = new StreamWriter(logPath, false, new UTF8Encoding(false)))
        {
            log.AutoFlush = true;
            string line;
            while ((line = s_process.StandardOutput.ReadLine()) != null)
            {
                if (!line.StartsWith(k_prefix)) { log.WriteLine(line); continue; }
                string json = line.Substring(k_prefix.Length);
                lock (s_gate)
                {
                    Match id = s_id.Match(json);
                    if (id.Success) { s_replies[long.Parse(id.Groups[1].Value)] = json; }
                    else if (json.Contains("\"event\":\"ready\"")) { s_isReady = true; }
                    else { log.WriteLine(line); }
                    Monitor.PulseAll(s_gate);
                }
            }
        }
        lock (s_gate) { Monitor.PulseAll(s_gate); }
    }

    static string Alive()
    {
        return s_process.HasExited
            ? "{\"ok\":true,\"running\":false,\"pid\":" + s_process.Id + ",\"code\":" + s_process.ExitCode + "}"
            : "{\"ok\":true,\"running\":true,\"pid\":" + s_process.Id + "}";
    }

    static double Seconds(string line)
    {
        string[] parts = line.Split(' ');
        return parts.Length > 1 ? double.Parse(parts[1], System.Globalization.CultureInfo.InvariantCulture) : 30;
    }

    static string Quote(string text)
    {
        return "\"" + text.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
    }
}
'@

# The running Editors and EditorHarnesses built in any worktree of RZE, each with the worktree its exe is in. That's
# empty for one whose path can't be read, e.g. another user's. Another program's Editor.exe isn't listed.
function Get-Editors([string[]]$names = @('Editor', 'EditorHarness')) {
	foreach ($process in @(Get-Process $names -ErrorAction SilentlyContinue)) {
		if ($process.HasExited) { continue }
		$path = try { $process.Path } catch { $null }
		if ($path -and $path -notmatch '^(?<worktree>.+)\\RZE\\_build\\[^\\]+\\[^\\]+$') { continue }
		$worktree = if ($path) { $Matches.worktree } else { '' }
		[pscustomobject]@{ Process = $process; Id = $process.Id; Name = $process.ProcessName; Worktree = $worktree }
	}
}

# This worktree's
function Get-OwnEditors([string[]]$names = @('Editor', 'EditorHarness')) {
	Get-Editors $names | Where-Object { $_.Worktree -eq $repoRoot }
}

# The first Editor that $find (a script block) still lists after 5 s, or nothing. One that has just exited is listed for
# a moment, so a launch right after a close waits for it to go rather than refusing.
function Wait-EditorGone([scriptblock]$find) {
	$deadline = (Get-Date).AddSeconds(5)
	while ($editor = & $find | Select-Object -First 1) {
		if ((Get-Date) -gt $deadline) { return $editor }
		Start-Sleep -Milliseconds 250
	}
	return $null
}

function Get-StartTicks($process) { try { $process.StartTime.ToUniversalTime().Ticks } catch { 0 } }

# The process with this ID, or nothing if it's gone. Windows gives an ID out again later, so the start time has to match.
function Get-ProcessStartedAt([int]$processId, [long]$ticks) {
	Get-Process -Id $processId -ErrorAction SilentlyContinue | Where-Object { (Get-StartTicks $_) -eq $ticks }
}

# The harness session, or nothing if there's none (or its helper has died, which ends it)
function Get-HarnessSession {
	if (-not (Test-Path $harnessStateFile)) { return $null }
	$session = Get-Content $harnessStateFile -Raw | ConvertFrom-Json
	if (-not (Get-ProcessStartedAt $session.HelperPid $session.HelperStarted)) {
		# A helper that was killed couldn't end its harness, and nothing else can drive or close it
		Get-OwnEditors EditorHarness | Where-Object { $_.Id -eq $session.HarnessPid } |
			ForEach-Object { Stop-Process -Id $_.Id -Force -Confirm:$false }
		Remove-Item $harnessStateFile -Force
		return $null
	}
	$script:harnessPipeName = $session.PipeName
	return $session
}

function Save-HarnessSession($helper, [int]$harnessPid) {
	New-Item -ItemType Directory -Force $stateDir | Out-Null
	$harnessStarted = if ($harnessPid) { Get-StartTicks (Get-Process -Id $harnessPid -ErrorAction SilentlyContinue) } else { 0 }
	@{ HelperPid = $helper.Id; HelperStarted = (Get-StartTicks $helper); HarnessPid = $harnessPid; HarnessStarted = $harnessStarted; Config = $Config; PipeName = $harnessPipeName } |
		ConvertTo-Json | Set-Content $harnessStateFile -Encoding UTF8
}

# Removes the session's file if it's the session on this pipe
function Remove-SessionRecord([string]$pipe) {
	if ((Test-Path $harnessStateFile) -and (Get-Content $harnessStateFile -Raw | ConvertFrom-Json).PipeName -eq $pipe) {
		Remove-Item $harnessStateFile -Force
	}
}

# ---------------------------------------------------------------------------------------------------------------------
# Sessions without -Harness. They use the real cursor and the screen, so there's one for the whole machine, recorded
# where every worktree's driver sees it.

$desktopStateFile = Join-Path $env:TEMP 'rze-driver\desktop-session.json'

function Save-DesktopSession($process) {
	New-Item -ItemType Directory -Force (Split-Path $desktopStateFile) | Out-Null
	@{ EditorPid = $process.Id; Started = (Get-StartTicks $process); Worktree = $repoRoot } | ConvertTo-Json |
		Set-Content $desktopStateFile -Encoding UTF8
}

# The machine's one session without -Harness, whichever worktree launched it. Nothing once its Editor has gone.
function Get-DesktopSession {
	if (-not (Test-Path $desktopStateFile)) { return $null }
	$session = Get-Content $desktopStateFile -Raw | ConvertFrom-Json
	$process = Get-ProcessStartedAt $session.EditorPid $session.Started
	if (-not $process) { return $null }
	return [pscustomobject]@{ Process = $process; Id = $process.Id; Worktree = $session.Worktree }
}

function Get-OwnDesktopSession { Get-DesktopSession | Where-Object { $_.Worktree -eq $repoRoot } }

function Remove-DesktopSession { Remove-Item $desktopStateFile -Force -ErrorAction SilentlyContinue }

# close and quit end only what launch started: one opened by hand may hold someone's unsaved work
function Get-NotLaunchedMessage($editor) {
	"$($editor.Name).exe (pid $($editor.Id)) is open in this worktree, but the driver didn't launch it. Whoever opened it closes it"
}

# The harness sessions of all this repository's worktrees whose app has exited, but which are still to be closed: the
# Editor's layout isn't back yet, and close reports how it exited. The helper ends such a session after a minute.
function Get-ExitedSessions {
	foreach ($line in @(git -C $repoRoot worktree list --porcelain)) {
		if ($line -notmatch '^worktree (?<path>.+)$') { continue }
		$worktree = $Matches.path -replace '/', '\'
		$file = Join-Path $worktree 'RZE\_build\driver\harness-session.json'
		if (-not (Test-Path $file)) { continue }
		$session = Get-Content $file -Raw | ConvertFrom-Json
		if (-not $session.HarnessStarted -or -not (Get-ProcessStartedAt $session.HelperPid $session.HelperStarted)) { continue }
		if (Get-ProcessStartedAt $session.HarnessPid $session.HarnessStarted) { continue }
		[pscustomobject]@{ Name = 'EditorHarness'; Id = $session.HarnessPid; Worktree = $worktree; Started = $session.HarnessStarted }
	}
}

# A line for each open Editor. rz-workflow compares the first one with what it was when it opened its Editor (dev.py), so
# it stays the same for as long as the session does: this worktree's comes first, then the one that's been open longest.
# It doesn't take one that ends with "opened by hand" for a worktree's own.
function Get-EditorLines {
	$desktop = Get-DesktopSession
	$open = @(Get-Editors | ForEach-Object {
		[pscustomobject]@{ Name = $_.Name; Id = $_.Id; Worktree = $_.Worktree; Started = (Get-StartTicks $_.Process) }
	}) + @(Get-ExitedSessions)
	foreach ($editor in ($open | Sort-Object @{ Expression = { $_.Worktree -ne $repoRoot } }, Started)) {
		$where = if ($editor.Worktree) { "in $($editor.Worktree)" } else { 'in a folder that can''t be read' }
		$started = if ($editor.Started) { ([datetime]::new($editor.Started, 'Utc')).ToLocalTime().ToString("', started' HH':'mm':'ss") } else { '' }
		$byHand = if ($editor.Name -eq 'Editor' -and $editor.Id -ne $desktop.Id) { ', opened by hand' } else { '' }
		"$($editor.Name) pid $($editor.Id) $where$started$byHand"
	}
}

# Fails without the machine's turn, which rz-workflow gives to the command it runs (.claude/workflow/config.json)
function Assert-Turn([string]$command, [string]$action) {
	if ($env:RZ_WORKFLOW_TURN -ne 'editor') {
		throw "One Editor runs at a time, and lanes wait in line for it. Run this instead, as a background command: $command. Its other options: python .claude/workflow/dev.py $action --help"
	}
}

# Fails if an Editor is open anywhere. rz-workflow has just checked that too, but a person can have opened one since.
function Assert-CanLaunch {
	if (Get-HarnessSession) { throw 'A harness session is running. Run: driver.ps1 close (or quit)' }
	$own = Wait-EditorGone { Get-OwnEditors }
	if ($own -and $own.Id -eq (Get-OwnDesktopSession).Id) { throw 'Editor.exe already running. Run: driver.ps1 quit' }
	if ($own) { throw (Get-NotLaunchedMessage $own) }

	$other = Wait-EditorGone { Get-Editors }
	if ($other) {
		$where = if ($other.Worktree) { $other.Worktree } else { 'another user or worktree' }
		throw "$($other.Name).exe (pid $($other.Id)) of $where is running, and one Editor runs at a time. Wait for that one, and don't end it"
	}
}

if ($Action -eq 'editors') {
	$lines = @(Get-EditorLines)
	if ($lines) { $lines } else { 'none' }
	exit 0
}

# One request to the helper; the answer's text
function Send-HelperLine([string]$line, [int]$connectTimeoutMs = 5000) {
	$client = New-Object System.IO.Pipes.NamedPipeClientStream('.', $harnessPipeName, [System.IO.Pipes.PipeDirection]::InOut)
	try {
		$client.Connect($connectTimeoutMs)
		$utf8 = New-Object System.Text.UTF8Encoding($false)
		$writer = New-Object System.IO.StreamWriter($client, $utf8); $writer.AutoFlush = $true
		$reader = New-Object System.IO.StreamReader($client, $utf8)
		$writer.WriteLine($line)
		return $reader.ReadLine()
	}
	finally { $client.Dispose() }
}

# A harness command (a hashtable without its id); its answer as an object. Throws with the harness's error if it failed.
function Invoke-Harness([hashtable]$command, [int]$timeoutSec = 30) {
	$answer = Send-HelperLine ("$timeoutSec " + ($command | ConvertTo-Json -Compress)) | ConvertFrom-Json
	# An input can end the app before it's answered, e.g. a click on the prompt's Don't Save while exiting
	if (-not $answer.ok -and $answer.exited) { return [pscustomobject]@{ ok = $true; exited = $true } }
	if (-not $answer.ok) { throw "harness: $($answer.error)" }
	return $answer
}

function Get-ExitNote($reply) { if ($reply.exited) { '; the app exited' } else { '' } }

function Get-HarnessAlive { Send-HelperLine '@alive' | ConvertFrom-Json }

# Ends the session: the helper stops, killing the harness if it's still running. The caller puts the layout back.
function Stop-HarnessSession {
	$alive = Send-HelperLine '@stop' | ConvertFrom-Json
	Remove-Item $harnessStateFile -Force -ErrorAction SilentlyContinue
	return $alive
}

function Get-DefaultShotPath {
	$dir = Join-Path $env:TEMP 'rze-shots'
	New-Item -ItemType Directory -Force $dir | Out-Null
	Join-Path $dir ("{0:yyyyMMdd-HHmmss-fff}.png" -f (Get-Date))
}

Add-Type -AssemblyName System.Drawing, System.Windows.Forms
if (-not ('RzeWin' -as [type])) {
	Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class RzeWin {
	[StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
	[StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
	[DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
	[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
	[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
	[DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
	[DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
	[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
	[DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, UIntPtr e);
	[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
	[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
"@
}
# Physical pixels everywhere, so screenshot pixels == click coordinates
[RzeWin]::SetProcessDPIAware() | Out-Null

# This worktree's Editor: the one launch started, or else one opened by hand
function Get-EditorProcess {
	$launched = Get-OwnDesktopSession
	$processes = if ($launched) { $launched.Process } else { (Get-OwnEditors Editor).Process }
	$processes | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
}

# The session that close and quit end, or nothing when no Editor is open here. Fails for one that launch didn't start.
function Get-SessionToEnd {
	$launched = Get-OwnDesktopSession
	if ($launched) { return $launched }
	$open = Get-OwnEditors | Select-Object -First 1
	if ($open) { throw (Get-NotLaunchedMessage $open) }
}

function Get-Window {
	$proc = Get-EditorProcess
	if (-not $proc) { throw 'Editor.exe is not running in this worktree (or has no window yet). Run: driver.ps1 launch' }
	$h = $proc.MainWindowHandle
	$cr = New-Object RzeWin+RECT; [RzeWin]::GetClientRect($h, [ref]$cr) | Out-Null
	$origin = New-Object RzeWin+POINT; [RzeWin]::ClientToScreen($h, [ref]$origin) | Out-Null
	[pscustomobject]@{ Proc = $proc; Handle = $h; Width = $cr.R; Height = $cr.B; Origin = $origin }
}

function Focus($w) {
	# Only un-minimize. SW_RESTORE on a maximized window un-maximizes it and reflows the whole ImGui layout.
	if ([RzeWin]::IsIconic($w.Handle)) { [RzeWin]::ShowWindow($w.Handle, 9) | Out-Null }
	[RzeWin]::SetForegroundWindow($w.Handle) | Out-Null
	Start-Sleep -Milliseconds 150
}

function MoveTo($w, $cx, $cy) {
	[RzeWin]::SetCursorPos($w.Origin.X + $cx, $w.Origin.Y + $cy) | Out-Null
	Start-Sleep -Milliseconds 60
}

# The hidden helper of a harness session (launch -Harness starts it); runs until the session ends
if ($Action -eq 'helper') {
	Add-Type -TypeDefinition $harnessHelperSource -ReferencedAssemblies System.Core
	$code = [RzeHarnessHelper]::Run((Join-Path $buildDir 'EditorHarness.exe'), $appCommandLine, $buildDir, $harnessPipeName, $harnessAppLog, $cpuMask, $OwnerPid)
	# Nobody is left to close the session
	if ([RzeHarnessHelper]::IsOwnerGone) { Remove-SessionRecord $harnessPipeName; $null = Restore-ImguiIni }
	exit $code
}

if ($Action -eq 'threadtest') {
	Assert-Turn 'rz-workflow do threadtest [--threads 4,8,16] [--runs 2]' 'threadtest'
	. (Join-Path $PSScriptRoot 'threadtest.ps1')
	Invoke-ThreadTest
	exit 0
}

if ($Action -eq 'launch') {
	Assert-Turn 'rz-workflow run [--scene X.scene] [--desktop] [-- <the app''s arguments>]' 'run'
	Assert-CanLaunch
}

if ($Action -eq 'launch' -and $Harness) {
	$exe = Join-Path $buildDir 'EditorHarness.exe'
	if (-not (Test-Path $exe)) { throw "Not built: $exe" }
	$restoredLeftover = if ($KeepImguiIni) { Restore-ImguiIni } else { Backup-ImguiIni }

	$harnessPipeName = if ($PipeName) { $PipeName } else { "rze-driver-$([guid]::NewGuid().ToString('N'))" }
	$helperArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", 'helper', '-Config', $Config,
		'-PipeName', $harnessPipeName)
	# Each only when it's given: Start-Process refuses an empty argument
	if ($Scene) { $helperArgs += '-Scene', $Scene }
	if ($Cpus) { $helperArgs += '-Cpus', ($Cpus -join ',') }
	if ($OwnerPid) { $helperArgs += '-OwnerPid', $OwnerPid }
	if ($AppArgs) { $helperArgs += '-EncodedAppArgs', [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($AppArgs)) }
	$helper = Start-Process powershell.exe -WindowStyle Hidden -PassThru -ArgumentList $helperArgs
	# Before the helper answers, so close and quit can reach the session if this call is interrupted
	Save-HarnessSession $helper 0
	# Up once its pipe answers
	$alive = $null
	$deadline = (Get-Date).AddSeconds(30)
	while (-not $alive) {
		if ($helper.HasExited) {
			Remove-Item $harnessStateFile -Force
			throw "The harness helper exited at startup (code $($helper.ExitCode))$(Get-RestoreNote)"
		}
		if ((Get-Date) -gt $deadline) { throw 'The harness helper never answered. Run: driver.ps1 quit' }
		try { $alive = Get-HarnessAlive } catch { Start-Sleep -Milliseconds 300 }
	}
	Save-HarnessSession $helper $alive.pid

	$ready = Send-HelperLine "@ready $TimeoutSeconds" | ConvertFrom-Json
	if (-not $ready.ok) {
		$null = Stop-HarnessSession
		throw "$($ready.error); its output is in $harnessAppLog$(Get-RestoreNote)"
	}
	# The Editor maximizes itself once it's up; coordinates aren't final until it has
	$deadline = (Get-Date).AddSeconds(15)
	do { $info = Invoke-Harness @{ cmd = 'info' }; if (-not $info.maximized) { Start-Sleep -Milliseconds 100 } }
	while (-not $info.maximized -and (Get-Date) -lt $deadline)
	# Meshes and textures stream in after the title's set
	Start-Sleep -Seconds $SettleSeconds
	$note = if ($KeepImguiIni) { $(if ($restoredLeftover) { ' (restored an imgui.ini backup a session left; this run keeps its layout)' } else { '' }) }
		else { " (imgui.ini backed up$(if ($restoredLeftover) { '; restored a backup a session left' }))" }
	"launched harness pid=$($alive.pid) title='$($info.title)' client=$($info.width)x$($info.height)$(if (-not $info.maximized) { ' (not maximized)' })$appArgsNote$note"
	exit 0
}

# While a harness session runs, every command goes through the harness
$session = Get-HarnessSession
# Held by the harness only: real input sends no modifier keys around a click
if ($Mods -and -not $session) { throw '-Mods needs a harness session: launch -Harness' }
$modsNote = if ($Mods) { " with $($Mods -join '+') held" } else { '' }
function With-Mods([hashtable]$command) { if ($Mods) { $command.mods = @($Mods) }; return $command }
if ($session) {
	switch ($Action) {
		'click' { $reply = Invoke-Harness (With-Mods @{ cmd = 'click'; x = $X; y = $Y }); "clicked $X,$Y$modsNote (harness$(Get-ExitNote $reply))" }
		'dblclick' { $reply = Invoke-Harness (With-Mods @{ cmd = 'dblclick'; x = $X; y = $Y }); "double-clicked $X,$Y$modsNote (harness$(Get-ExitNote $reply))" }
		'move' { $reply = Invoke-Harness @{ cmd = 'move'; x = $X; y = $Y }; "moved to $X,$Y (harness$(Get-ExitNote $reply))" }
		'drag' { $reply = Invoke-Harness (With-Mods @{ cmd = 'drag'; x = $X; y = $Y; x2 = $X2; y2 = $Y2 }); "dragged $X,$Y -> $X2,$Y2$modsNote (harness$(Get-ExitNote $reply))" }
		'scroll' { $reply = Invoke-Harness @{ cmd = 'scroll'; x = $X; y = $Y; notches = $Notches }; "scrolled $Notches at $X,$Y (harness$(Get-ExitNote $reply))" }
		'key' { $reply = Invoke-Harness @{ cmd = 'key'; keys = $Keys }; "sent $Keys (harness$(Get-ExitNote $reply))" }
		'shot' {
			if (-not $Out) { $Out = Get-DefaultShotPath }
			$reply = Invoke-Harness @{ cmd = 'shot'; path = $Out } 60
			"saved $($reply.path) ($($reply.width)x$($reply.height); the frame itself, from the harness)"
		}
		'info' {
			$info = Invoke-Harness @{ cmd = 'info' }
			"title='$($info.title)' client=$($info.width)x$($info.height) frame=$($info.frame) (harness; real input $(if ($info.realInputBlocked) { 'blocked' } else { 'allowed' }))"
		}
		'alive' {
			$alive = Get-HarnessAlive
			if ($alive.running) { "running pid=$($alive.pid) (harness)" } else { "exited code=$($alive.code) (harness)" }
		}
		{ $_ -in 'state', 'object' } {
			$reply = if ($Action -eq 'state') { Invoke-Harness @{ cmd = 'state' } } else { Invoke-Harness @{ cmd = 'object'; name = $Name } }
			$reply.PSObject.Properties.Remove('id'); $reply.PSObject.Properties.Remove('ok')
			$reply | ConvertTo-Json -Depth 8
		}
		'realinput' {
			if (-not $On) { throw 'realinput needs -On on or -On off' }
			$null = Invoke-Harness @{ cmd = 'realinput'; on = ($On -eq 'on') }
			"real input $(if ($On -eq 'on') { 'allowed' } else { 'blocked' }) (harness)"
		}
		'jobload' {
			$reply = Invoke-Harness @{ cmd = 'jobload'; seconds = $Seconds; lane = $Lane; folder = $Folder } ([int]$Seconds + 30)
			$reply | Select-Object * -ExcludeProperty id, ok | ConvertTo-Json -Compress
		}
		'close' {
			$timeout = if ($PSBoundParameters.ContainsKey('TimeoutSeconds')) { $TimeoutSeconds } else { 30 }
			# As the window's close button does: unsaved changes are asked about first. Nothing to send if it has already
			# exited (the prompt's Don't Save, say).
			$alive = Get-HarnessAlive
			if ($alive.running) {
				$null = Invoke-Harness @{ cmd = 'quit' }
				$alive = Send-HelperLine "@wait-exit $timeout" | ConvertFrom-Json
			}
			if ($alive.running) {
				# Left open so it can be looked at and answered, as a person would
				$title = (Invoke-Harness @{ cmd = 'info' }).title
				throw "EditorHarness still running ${timeout}s after close (title: '$title'). An unsaved-changes prompt? Run: driver.ps1 shot, then click Don't Save (driver.ps1 click) and close again, or driver.ps1 quit"
			}
			$null = Stop-HarnessSession
			$restoreNote = Get-RestoreNote
			if ($alive.code -ne 0) { throw ("EditorHarness exited with code 0x{0:X8} while shutting down{1}" -f $alive.code, $restoreNote) }
			"closed code=0 (harness)$restoreNote"
		}
		'quit' { $null = Stop-HarnessSession; "quit (harness)$(Get-RestoreNote)" }
	}
	exit 0
}
if ($Action -in 'state', 'object', 'realinput', 'jobload') { throw "$Action works in harness sessions only: driver.ps1 launch -Harness" }

switch ($Action) {
	'launch' {
		$exe = Join-Path $buildDir 'Editor.exe'
		if (-not (Test-Path $exe)) { throw "Not built: $exe" }
		# With -KeepImguiIni nothing's backed up, but a backup a dead session left is still put back first
		$restoredLeftover = if ($KeepImguiIni) { Restore-ImguiIni } else { Backup-ImguiIni }
		# Assets resolve against the source tree from the exe's path, not the working directory; the build dir is just a tidy cwd
		# Start-Process refuses an empty argument list, so there's one only when there are arguments
		$appArguments = if ($appCommandLine) { @{ ArgumentList = $appCommandLine } } else { @{} }
		$p = Start-Process -FilePath $exe -WorkingDirectory $buildDir -PassThru @appArguments
		Save-DesktopSession $p
		# With no scene given, any scene's name will do: the title has none until the Editor has loaded one
		$titleEnd = if ($Scene) { $Scene } else { '.scene' }
		$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
		while ((Get-Date) -lt $deadline) {
			Start-Sleep -Milliseconds 500
			$p.Refresh()
			if ($p.HasExited) { throw "Editor.exe exited during startup (code $($p.ExitCode))$(Get-RestoreNote)" }
			if ($p.MainWindowTitle -like "*$titleEnd") { break }
		}
		if ($p.MainWindowTitle -notlike "*$titleEnd") { throw "Timed out waiting for window title to show $(if ($Scene) { $Scene } else { 'a scene' }) (title: '$($p.MainWindowTitle)')" }
		# Title is set when the load starts; meshes/textures stream in over the following frames
		Start-Sleep -Seconds $SettleSeconds
		$w = Get-Window
		$note = if ($KeepImguiIni) { $(if ($restoredLeftover) { ' (restored an imgui.ini backup a session left; this run keeps its layout)' } else { '' }) }
			else { " (imgui.ini backed up$(if ($restoredLeftover) { '; restored a backup a session left' }))" }
		"launched pid=$($p.Id) title='$($p.MainWindowTitle)' client=$($w.Width)x$($w.Height)$appArgsNote$note"
	}
	'info' {
		$w = Get-Window
		"title='$($w.Proc.MainWindowTitle)' client=$($w.Width)x$($w.Height) origin=$($w.Origin.X),$($w.Origin.Y)"
	}
	'alive' {
		$proc = (Get-OwnEditors).Process | Select-Object -First 1
		if (-not $proc) { 'not running' } else { "running pid=$($proc.Id) responding=$($proc.Responding)" }
	}
	'shot' {
		$w = Get-Window
		Focus $w
		if (-not $Out) {
			$dir = Join-Path $env:TEMP 'rze-shots'
			New-Item -ItemType Directory -Force $dir | Out-Null
			$Out = Join-Path $dir ("{0:yyyyMMdd-HHmmss-fff}.png" -f (Get-Date))
		}
		$bmp = New-Object System.Drawing.Bitmap $w.Width, $w.Height
		$g = [System.Drawing.Graphics]::FromImage($bmp)
		$g.CopyFromScreen($w.Origin.X, $w.Origin.Y, 0, 0, $bmp.Size)
		$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
		$g.Dispose(); $bmp.Dispose()
		"saved $Out ($($w.Width)x$($w.Height))"
	}
	'click' {
		$w = Get-Window
		Focus $w; MoveTo $w $X $Y
		[RzeWin]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60
		[RzeWin]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 100
		"clicked $X,$Y"
	}
	'dblclick' {
		# Both clicks from one process: two separate `click` calls are too far apart to count as a double-click
		$w = Get-Window
		Focus $w; MoveTo $w $X $Y
		for ($i = 0; $i -lt 2; $i++) {
			[RzeWin]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 30
			[RzeWin]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60
		}
		"double-clicked $X,$Y"
	}
	'move' {
		$w = Get-Window
		Focus $w; MoveTo $w $X $Y
		"moved to $X,$Y"
	}
	'drag' {
		$w = Get-Window
		Focus $w; MoveTo $w $X $Y
		[RzeWin]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero)
		for ($i = 1; $i -le 10; $i++) { MoveTo $w ($X + ($X2 - $X) * $i / 10) ($Y + ($Y2 - $Y) * $i / 10) }
		[RzeWin]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero)
		"dragged $X,$Y -> $X2,$Y2"
	}
	'scroll' {
		$w = Get-Window
		Focus $w; MoveTo $w $X $Y
		# MOUSEEVENTF_WHEEL, 120 a notch; the delta is a signed value in an unsigned field
		$delta = [BitConverter]::ToUInt32([BitConverter]::GetBytes([int](120 * $Notches)), 0)
		[RzeWin]::mouse_event(0x0800, 0, 0, $delta, [UIntPtr]::Zero); Start-Sleep -Milliseconds 100
		"scrolled $Notches at $X,$Y"
	}
	'key' {
		$w = Get-Window
		Focus $w
		[System.Windows.Forms.SendKeys]::SendWait($Keys)
		"sent $Keys"
	}
	'close' {
		if (-not (Get-SessionToEnd)) { "not running$(Get-RestoreNote)"; break }
		$w = Get-Window
		$proc = $w.Proc
		# Opens a handle now, so the exit code can still be read once the process is gone
		$null = $proc.Handle
		$timeout = if ($PSBoundParameters.ContainsKey('TimeoutSeconds')) { $TimeoutSeconds } else { 30 }

		# WM_CLOSE: the same path as the window's close button, so the engine runs its whole shutdown
		[RzeWin]::PostMessage($w.Handle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
		if (-not $proc.WaitForExit($timeout * 1000)) {
			# Left open so it can be looked at: an unsaved-changes prompt, a Debug assert dialog, or a hang. The layout's
			# put back once it has exited (close again, or quit), since it rewrites imgui.ini as it shuts down.
			throw "Editor.exe still running ${timeout}s after close (title: '$((Get-EditorProcess).MainWindowTitle)'). Run: driver.ps1 shot to see why, then answer the prompt or driver.ps1 quit"
		}
		Remove-DesktopSession
		$restoreNote = Get-RestoreNote
		if ($proc.ExitCode -ne 0) {
			throw ("Editor.exe exited with code 0x{0:X8} while shutting down{1}" -f $proc.ExitCode, $restoreNote)
		}
		"closed code=0$restoreNote"
	}
	'quit' {
		$launched = Get-SessionToEnd
		if (-not $launched) { "not running$(Get-RestoreNote)"; break }
		$launched.Process | Stop-Process -Force -Confirm:$false
		# Stop-Process returns before the render thread / D3D device finish tearing down; wait until it's really gone
		if (-not $launched.Process.WaitForExit(15000)) { throw 'Editor.exe still running 15s after kill' }
		Remove-DesktopSession
		"quit$(Get-RestoreNote)"
	}
}
