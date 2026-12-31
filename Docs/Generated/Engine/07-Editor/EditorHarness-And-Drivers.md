# EditorHarness and the Drivers

The `run-rze` skill (`.claude/skills/run-rze/`) lets an agent build, run and drive the Editor: click and type in it,
take screenshots, ask what it holds, and close it the way a user would. It works in two modes:
- **OS input:** a driver plays real mouse and keyboard input on the desktop and captures the screen. That's
  `driver.ps1` on Windows (user32) and `driver.py` on Linux (uinput and KWin).
- **The harness:** `driver.py launch --harness` (Linux) or `driver.ps1 launch -Harness` (Windows) runs
  **EditorHarness**, the Editor with a small automation channel beside it. Input, screenshots and questions go through
  the app itself, as JSON lines on its stdin, so the real cursor and focus are left alone.

The harness is a test harness, not an engine feature. It's its own executable beside the Editor, and it reaches the
Editor only through seams that already existed (see [Staying outside the engine](#staying-outside-the-engine)).

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    Agent["Agent<br/>one driver call per action"] -->|"Unix socket (driver.py)<br/>named pipe (driver.ps1)"| Helper["Session helper<br/>(started by launch)"]
    Agent -->|"OS mode, driver.ps1<br/>(no helper)"| Win["user32 input,<br/>screen capture"]
    Helper -->|"OS mode, driver.py"| OS["uinput pointer + keyboard,<br/>KWin scripts, spectacle"]
    OS --> Editor["Editor<br/>(window on the desktop)"]
    Win --> Editor
    Helper -->|"harness"| Stdin["EditorHarness stdin<br/>one JSON command a line"]
    Stdin --> Harness["HarnessApp::PreUIUpdate<br/>SDL events, readback, state"]
    Harness -->|"RZEHARNESS {json}<br/>on stdout"| Helper
```

## Which mode to use

| | Harness (`--harness`) | OS input |
|---|---|---|
| Your mouse and focus | Untouched: no input devices, no focus changes. Real input to the Editor is dropped while it runs. | Moved and taken; don't use the machine while it acts |
| The window | May be covered, unfocused or on another desktop | Must be the active window; every input is checked against it first |
| Screenshots | The frame itself, read back from the back buffer | A capture of the window's client area |
| Questions | `state` and `object` answer from the Editor's data | Only what pixels and the log show |
| What it can't check | The compositor, window decorations, focus and activation, Snap Layouts, RenderDoc's capture key, the Game | Nothing the desktop does, but it's slower and fragile to coordinates |
| Where it runs | On the desktop, or off-screen in a compositor of its own (`--nested`, Linux) | On the desktop; `--output` picks the monitor (Linux) |
| Platforms | Both | Both |

Prefer the harness for anything inside the Editor, and a nested session for a smoke test while the machine is in use.
Use OS input for what needs the real desktop.

## One Editor at a time

Several worktrees share a machine, and one Editor runs on it at a time. The rest wait in line, first come, first served.
The line is in the shared `rz` plugin (from 0.13.0), and `.claude/workflow/config.json` names the commands that use it:
- **`rz-workflow run`** waits for its turn, opens the Editor through the driver's `launch`, and returns once it's up. While it
  waits, it says its place in the line, and who has the Editor and since when.
- **`rz-workflow do threadtest`** shares that turn, and keeps it through all of its launches.
- **`rz-workflow stop`** closes the Editor that its owner opened, and puts `imgui.ini` back. If that Editor has closed
  already, it only does the second part, and leaves alone one that somebody else has opened since.

**The owner** is the worktree. Where several sessions share one, `--owner <id>` on `run` and `stop` tells them apart.

**What counts as open** comes from `dev.py running`:
- **On Windows** it's every worktree's Editor, and one opened by hand (`driver.ps1 editors`). A harness session whose app has
  exited counts until it's closed, or for about a minute.
- **On Linux** it's the driver's session, of which there's one for the machine
  ([RZE-403](https://linear.app/rze/issue/RZE-403)). An Editor opened by hand holds up only what opens on the desktop too:
  `run --desktop` and the thread test. A Game under the driver holds up the line as well.

**The drivers' own `launch` and `threadtest`** refuse without a turn, which they see in `RZ_WORKFLOW_TURN`. `driver.py`'s
`launch --app Game` doesn't need one. Nothing stops a person from opening an Editor while a lane has one.

## EditorHarness

`EditorHarness/Src/` is an executable that links `EditorLib` the way the Editor does (`EditorLib.LinkWhole`, see
[Sharpmake-Project-Graph.md](../09-BuildSystem/Sharpmake-Project-Graph.md)), so it *is* the Editor, with every panel.
`HarnessMain.cpp` is `EditorMain.cpp` with a different app: `EditorHarness::HarnessApp`, which subclasses
`Editor::EditorApp` ([App-Shell-Pattern.md](../02-Architecture/App-Shell-Pattern.md)).

### The channel

`HarnessChannel` reads stdin on a thread of its own, a line at a time, and the main thread takes the lines each frame.
- **A command** is one JSON object a line: `{"cmd": "click", "id": 7, "x": 2317, "y": 123}`. `id` is the driver's,
  and is echoed back.
- **An answer** is one line on stdout, prefixed with `RZEHARNESS ` so it stands out from the log lines around it:
  `RZEHARNESS {"id":7,"ok":true}`, or `"ok":false` with an `"error"` that says why. Some answers carry fields, e.g.
  `info`'s `title`, `width`, `height`, `maximized`, `frame` and `realInputBlocked`.
- **stdin is read with the OS's own call** (`read`, `ReadFile`) in `HarnessStdin<Platform>.cpp`, not `std::cin`. A
  thread blocked in `std::getline` holds stdin's lock, and `exit()` flushes every stream, so the Editor hung on exit.
- **A UTF-8 byte order mark** before the first command is dropped. Windows PowerShell 5.1's `Process.Start` writes
  one to a redirected stdin, which made the first command "Not a command".
- When stdin closes, the harness stops reading and the Editor carries on. Closing it is up to `quit`.

### The commands

They run in `HarnessApp::PreUIUpdate`, after the Editor's own, on the main thread before the UI is built, so they act
on the frame as a user's input would.

| Command | Fields | Does |
|---|---|---|
| `ping` | | Answers at once |
| `info` | | The window's title, client size, whether it's maximized, the frame count, and whether real input is blocked |
| `move` | `x`, `y` | Moves the mouse (a hover) |
| `click`, `dblclick` | `x`, `y`, `button` (`left`, `right`, `middle`), `mods` | A move, a press and a release, a frame each |
| `drag` | `x`, `y`, `x2`, `y2`, `mods` | A left-button press, 10 moves and a release |
| `scroll` | `x`, `y`, `notches` | Wheel notches; + is away from you |
| `key` | `keys` | `SendKeys` syntax (`^a45{ENTER}`, `{TAB 3}`, `%f`), US layout (`HarnessKeys`). Printable keys also send their text, as a keyboard would. |
| `shot` | `path` | Writes a PNG of the next presented frame: an absolute path, or one relative to the project |
| `state` | | The scene, whether it's modified or loading, the selection, the undo and redo steps, and every object with its parent and whether it's saved |
| `object` | `name` | One object, by the name the Object Browser shows: GUID, parent, components and transform |
| `realinput` | `on` | Whether the real mouse and keyboard reach the Editor (blocked by default) |
| `jobload` | `seconds`, `lane` (`foreground`, `background`), `folder` | Keeps the job system's workers busy ([below](#a-job-load)), and answers once it's over |
| `quit` | | As the window's close button: unsaved changes are asked about first |

Coordinates are client-area pixels, the same space as `shot`'s image. `mods`, optional, is an array of `"ctrl"`,
`"shift"` and `"alt"` (`HarnessKeys::ModifierKeyNamed`), held around the buttons: Ctrl+click adds an object to the
selection, Shift+click selects a range. Anything else in it, or a `mods` that isn't an array, is refused with an error.

### Input: SDL events, a frame at a time

`HarnessInput` makes input as **SDL events** (`SDL_PushEvent`), which go the way a real mouse and keyboard's do:
through `Window`, `InputHandler` and ImGui ([Windowing.md](../06-Platform-And-Infrastructure/Windowing.md)). Nothing
in the Editor knows the difference.
- **One step a frame.** A click is a move, then a press, then a release, so ImGui first sees what's under the mouse,
  then sees it pressed. Actions queue, and each plays after the one before it.
- **Modifiers are keys, a step of their own.** With `mods`, the modifiers go down in a step between the move and the
  press, and up in one after the release (`HarnessInput::Modifiers`), as a hand holds them. SDL's mouse events don't
  carry modifiers: ImGui's SDL backend takes them from key events (`SDL_KeyboardEvent::mod`) into `io.KeyCtrl` and
  the rest, which is what the panels read. A click without `mods` keeps its three steps.
- **The answer waits for the action to land.** Two more frames pass after the last step: events pushed on one frame
  are pumped at the start of the next, and the UI acts on them during that one. A `state` sent after a `click`
  therefore sees the click's result.
- **Real input is dropped.** An SDL event filter lets mouse, key and text events through only while the harness is
  pushing, so a hand on the mouse can't disturb a run. `realinput on` turns that off.
- **The mouse stays where the harness put it.** `imgui_impl_sdl3` doesn't only take the mouse from events: when the app
  is focused and the real mouse is over none of its windows, it reads the real one's position each frame (Windows and
  X11). So while real input is blocked, an ImGui context hook (`NewFramePre`, which runs after the backend's part of the
  frame) gives ImGui the harness's last position again (`HarnessInput::KeepMousePosition`). Without it a click still
  landed, but a hover was lost.
- **Turning real input back on resyncs the mouse.** While blocked, the real mouse's moves are dropped, so the UI still
  has the mouse where the harness last put it, and a real click before any real move would land there. When
  `realinput on` arrives and the real cursor is over the window (`SDL_GetMouseFocus`), `SetRealInputBlocked` pushes a
  move to it (`SDL_GetMouseState`, which SDL keeps up to date before the filter runs), as a nudge of the mouse would.
- **Unfocused.** Input isn't gated on focus, so it works while another window is active; the Editor then runs at its
  unfocused frame rate (30 fps), and an action takes about 180–290 ms.

### Screenshots: the back buffer

`shot` asks for `Renderer::ReadBackBuffer`, and writes the PNG once the readback has arrived, a frame or two later.
The request is recorded just before the frame's present command, so every API reads the finished frame, ImGui and
all ([Low-Level-Renderer-Module.md](../04-Rendering/Low-Level-Renderer-Module.md#reading-back-from-the-gpu-readtexel-readtexture-and-readbackbuffer)).
It's the frame the Editor drew, whether or not the window is visible. Alpha is forced opaque. Encoding the PNG takes
about a second on the main thread ([known issue 38](../10-KnownIssues/Architectural-Notes-And-TODOs.md#38-an-editorharness-screenshot-stalls-the-editor-for-about-a-second)).

### State queries

`state` and `object` read the Editor's `EditorContext` (the scene document, selection and undo history) through
`EditorApp::GetContext()`, a protected accessor kept for an app built on the Editor
([Editor-Framework.md](Editor-Framework.md)). A check can then ask "did the rotation become 45, and is the scene
modified?" instead of reading it from pixels.

### A job load

`jobload` keeps every worker its lane may use busy for `seconds`, to see how the main and render threads do beside them
([Threading-And-Jobs.md](../06-Platform-And-Infrastructure/Threading-And-Jobs.md#no-thread-has-a-priority)).
- **Each job decodes one PNG** from `folder` or its subfolders, as a scene load does (`Texture2D::LoadCPU`), then drops
  it. Nothing is uploaded, so a slow frame comes from threads competing for the CPU.
- **A job pushes the next one itself,** from its worker. The load doesn't depend on the frame rate, and adds nothing to
  the main thread's work.
- **The answer** has `jobs`, `failed`, `seconds` and `workers`. Other commands still run meanwhile, but a second
  `jobload` is refused.
- **Closing the Editor ends it:** `HarnessApp::ShutDown` stops the load before the job system stops.

### Staying outside the engine

The harness touches nothing in the engine that exists only for it:

| Seam | Existed for | The harness uses it to |
|---|---|---|
| `EditorLib` as a library | The Editor and the unit tests | Be the Editor, in its own executable |
| `RZE_Application::PreUIUpdate` | Apps gathering what their UI shows | Run commands each frame |
| SDL's event queue and event filter | `Window`'s input | Play input, and drop the real one |
| `Renderer::ReadBackBuffer` | A generic readback, beside `ReadTexture` | Take screenshots |
| `EditorApp::GetContext()` (protected) | An app built on the Editor | Answer `state` and `object` |

The Editor and the Game behave the same whether the harness is built or not.

### Known limits

- **A session that ends with unsaved changes stops at the prompt.** `quit` asks first, as the close button does, and
  the prompt is answered with a `click` on Don't Save, as a person would. A session left at the prompt with nothing to
  answer it (its driver gone) has to be stopped by hand.
- **The Game has no harness.** `GameApp` isn't in a library, so nothing can subclass it yet.

## The drivers

### `driver.py` (Linux)

Each call does one action and returns, usually in well under a second. `launch` starts a **session helper**, which
holds the Editor's process and, in OS mode, the input devices; every other command reaches it over a Unix socket.
- **OS mode** (KDE Plasma on Wayland):
  - input through virtual **uinput** devices, an absolute pointer (so a click lands on the exact pixel, across
    monitors) and a keyboard;
  - **KWin scripts over D-Bus** find the window by process, give its client area, focus and close it. Before each
    input, the driver checks that the Editor is the active window and the point is inside it.
  - **spectacle** captures the client area.
- **Harness mode** (`--harness`) writes commands to EditorHarness's stdin and matches the `RZEHARNESS` answers to
  them by id. Other output lines go to the session's log. `launch` waits for `info` to say the window is maximized.
- **Modifiers:** `click`, `dblclick` and `drag` take `--mods ctrl,shift,alt`, in both modes: the harness's `mods`, or
  the virtual keyboard's keys held around the buttons.
- **Also:** `log` (the app's output, or the newest `RZELOG`), `clip` (the clipboard), `windows` and `close-window`
  (windows opened since `launch`, like the Game or a file manager), `optick` (a capture over Optick's network
  protocol, [ThirdParty-And-Externals.md](../09-BuildSystem/ThirdParty-And-Externals.md); `--worst` lists the longest
  frames, and `--thread` reports on a thread other than the main one), and `launch --renderdoc`
  with `renderdoc-capture` ([known issue 37](../10-KnownIssues/Architectural-Notes-And-TODOs.md#37-renderdoc-cant-capture-the-linux-build-as-it-runs-normally)).
- **A smaller CPU:** `launch --cpus 0-3` runs the app on those hardware threads only (`taskset`). The engine still
  counts the whole CPU, so add `-- -workers N`.
- **A job load:** `jobload` runs the harness's command, and `threadtest` a whole test around it
  ([below](#threads-under-load-threadtest)).
- **The session is cleaned up.** The app runs in a process group of its own, so `close` and `quit` also end a Game it
  launched, or `renderdoccmd` around it.

### Picking the monitor: `--output` (Linux)

Wayland lets no app place its own windows, so the engine's `-launchMonitor` does nothing there: the compositor
chooses, usually the monitor with the pointer. `launch --output DP-2` asks KWin instead. `outputs` lists the names it
takes, with each monitor's place on the desktop (`DP-1\t2560,0 2560x1440`), and `launch` checks the name against KWin
before it starts anything.
- **The app runs under `Tools/Linux/LaunchOnOutput.py`.** It loads a KWin script that sends the app's windows, matched
  by PID, to that output, waits until KWin has it running, then `exec`s the app in its own process. The app keeps the
  PID the script matches, and the driver's process group is unchanged.
- **The main window, then 3 s.** The script moves each window the app opens until it has moved the main one: the first
  normal, resizable window (the splash isn't resizable). For 3 s after that, it sends back a window that leaves the
  output: on XWayland, under `--renderdoc`, SDL applies its own `-launchMonitor` placement after the window is shown.
  Later windows (the Game, a file manager) open wherever KWin puts them.
- **A watcher ends it.** KWin scripts have no timers, so a watcher process unloads the script those 3 s after the main
  window, after a timeout, or once the app has exited, whichever comes first. A script's `print()` is filtered out of
  KWin's log, so the script reports over D-Bus (`callDBus`) to a name the watcher owns. What it saw is in
  `$XDG_RUNTIME_DIR/rze-driver/launch-on-output.log`.

### Off-screen sessions: `--nested` (Linux)

`launch --harness --nested` runs a session nobody sees, for smoke tests while someone uses the machine. The helper
starts a compositor and a D-Bus of the session's own and runs the app there, so no window reaches the desktop, and
focus and the clipboard are left alone.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    Helper["Session helper<br/>(driver.py launch)"]
    subgraph Group["The nested session's process group (nested.pgid)"]
        direction TB
        Bus["dbus-daemon --session<br/>(the group's leader)"]
        Services["Services the bus starts<br/>(portals, ksecretd, ...)"]
        KWin["kwin_wayland --virtual<br/>one 2560x1440 output<br/>at 240 Hz"]
    end
    subgraph AppGroup["The app's process group"]
        direction TB
        App["EditorHarness<br/>on the nested display<br/>(rze-driver-nested)"]
        Game["A Game it launches"]
    end
    Helper -->|"1. starts"| Bus
    Bus --> Services
    Bus -->|"2. KWin joins the group<br/>and uses the bus"| KWin
    Helper -->|"3. starts, then talks to it<br/>on stdin and stdout"| App
    App -->|"draws to"| KWin
    App --> Game
```

- **A bus, then a KWin.** The helper starts `dbus-daemon --session` in a new process group, then `kwin_wayland
  --virtual` (one 2560×1440 output, no lock screen, no global shortcuts, Wayland socket `rze-driver-nested`) in that
  group. Both run without the desktop's `WAYLAND_DISPLAY`, `DISPLAY`, `XAUTHORITY` and `DBUS_SESSION_BUS_ADDRESS`, so
  KWin can't find the desktop's compositor. KWin is up once it owns `org.kde.KWin` on that bus and its socket exists;
  it has 15 s, and its output is in `$XDG_RUNTIME_DIR/rze-driver/nested.log`. Then the driver registers that socket
  with the bus (`UpdateActivationEnvironment`, as Plasma's startup does for the desktop), so the services the bus
  starts, such as the portals a Qt client asks for, run on the nested display. Without it they'd fall back to
  `wayland-0` and abort.
- **The app sees only the nested session.** `WAYLAND_DISPLAY` and `DBUS_SESSION_BUS_ADDRESS` point there,
  `SDL_VIDEO_DRIVER` is `wayland`, and `DISPLAY`, `XAUTHORITY` and the activation tokens are dropped: with no X server
  in the session, SDL falling back to X11 would open its windows on the desktop's. Whatever the app opens, a Game or a
  file manager from Show in Explorer, opens in the nested session too.
- **The driver follows it.** Its KWin scripts (finding the window, `windows`, `close-window`) go to the nested bus, and
  `clip` runs `wl-copy` and `wl-paste` on the nested display.
- **240 Hz, as on the desktop.** KWin's virtual backend starts at 60 Hz. The driver adds a custom mode with
  `kscreen-doctor` and switches to it; KWin rounds it to a CVT timing, which `launch` reports (`2560x1440@239.88`).
  `--refresh HZ` picks another rate. The app is that KWin's only window, so it's focused and never drops to its
  unfocused frame rate: with vsync it runs at the output's rate, and a click takes about 80 ms, as on a focused
  desktop window.
- **Folders of its own.** KWin and the services its bus starts get fresh `XDG_CONFIG_HOME`, `XDG_DATA_HOME`,
  `XDG_STATE_HOME` and `XDG_CACHE_HOME` under `rze-driver/nested-home/`, removed when the session ends. With the
  desktop's, a nested KWin writes its virtual output into `~/.config/kwinoutputconfig.json`, beside the real
  monitors' layouts.
- **Ending it.** The bus daemon leads the group, and KWin and the services it and the bus start belong to it, so
  `close` and `quit` end the whole session once the app has gone. The group's id is kept in
  `$XDG_RUNTIME_DIR/rze-driver/nested.pgid`, and the next `launch` ends a group a dead helper left, and says so. It
  checks first that the leader is still a `dbus-daemon`, not a process that reused its PID.
- **Harness only, on KDE Plasma.** Nothing gives the nested KWin input devices, so a plain `launch` can't drive it, and
  `--nested` refuses without `--harness`. It has one output of its own, so it refuses `--output` too. It needs
  `kwin_wayland` and `kscreen-doctor`. Performance A/B runs stay on the desktop (CLAUDE.md).

#### A layout of its own

Where the panels sit depends on the dock layout, the client size and the monitor. A nested session fixes all three:
one 2560×1440 output, and `.claude/skills/run-rze/nested-imgui.ini` copied over `RZE/Config/imgui.ini` for the session,
once the user's file has been backed up (it's put back as usual), whether or not there was one. The coordinates in the skill's nested layout
reference (`SKILL.md`), each clicked through the harness and checked with `state`, `object` or before-and-after shots,
therefore hold however the user has arranged their own panels. `--keep-imgui-ini` runs with the user's layout instead,
as that run is meant to change it. To change the nested layout, copy a layout over `nested-imgui.ini` and measure the
table again.

### Threads under load: `threadtest`

`driver.py threadtest` and `driver.ps1 threadtest` measure how the main and render threads do while the workers are
busy. Each launches EditorHarness once for each CPU size and run: 4, 8 and 16 hardware threads, twice, unless told
otherwise. Each launch is limited to that many hardware threads, with the worker count the engine would choose for them.
- **Four phases** share one launch: quiet, background jobs, foreground jobs, and foreground jobs beside a busy program.
- **One `-perfcapture` covers them all.** Its file has no clock times, so the driver counts each frame's place back from
  when the file was written.
- **The table** has frame times, p99 for each run, jobs a second, and how long the main and render threads were ready
  but had no CPU. On Linux that last one is the kernel's own count (`/proc/<pid>/task/<tid>/schedstat`).
- **It checks its options and tools before launching,** and refuses without the Editor's turn
  ([above](#one-editor-at-a-time)) or if a session is already running.
- **Stopping it is safe.** On Linux, Ctrl+C, SIGTERM or closing the terminal ends its own session and puts `imgui.ini`
  back.

Run it on the desktop with nothing else building, as `--nested` (Linux) is only for trying it out. At 4 hardware threads
the runs differ, so use at least five.

**On Windows** its code is in `threadtest.ps1`, which `driver.ps1` loads. These parts differ:
- **Waits are sampled.** Windows only counts them exactly for administrators (event tracing). So a thread of the test's
  own asks for the state of the Editor's threads about every 1.2 ms (`NtQueryInformationThread`, an undocumented
  class), at slightly random moments. Checked against known waits, it read 2 to 28 ms a second low.
- **The render thread** is the busiest of those that started in the C runtime (`ucrtbase.dll`), as the engine's threads
  do. NVIDIA's driver has threads of its own, one busier than the render thread, but they start in its DLL.
- **The focus matters,** because Windows gives the focused program's threads longer turns. The test stops after a
  launch's quiet phase if the Editor doesn't have it, and names the window that does. If it's lost later, the output
  ends with a warning.
- **The busy program** is a loop for each of the Editor's hardware threads, in the test's own process, so it can't
  outlive the test.
- **Stopping it:** Ctrl+C ends the test's own session, which it knows by its pipe's name. If the test is killed, the
  session's helper notices (`-OwnerPid`), ends the Editor and puts `imgui.ini` back.

### `driver.ps1` (Windows)

Each call is a process of its own, and does one action.
- **OS mode:** input through user32 (`SetCursorPos`, `mouse_event`, `SendKeys`), and `shot` captures the client area.
  Each call finds the window of this worktree's `Editor.exe` and acts on it, so there's no helper. `close` sends
  `WM_CLOSE`, as the close button does; `quit` kills the process.
- **Harness mode** (`launch -Harness`) starts a hidden **helper** (`driver.ps1 helper`, a small C# class compiled with
  `Add-Type`). It holds EditorHarness's stdin and stdout, keeps the `RZEHARNESS` answers by id, and writes the app's
  other output to `harness-app.log`. Every other call reaches it through a named pipe, one request and one answer a
  line. Each session's pipe has a new name, kept with the helper's process ID in `harness-session.json`. `launch` waits
  for `ready` and for `info` to say the window is maximized. The helper starts the harness with the console's input
  encoding set to UTF-8 without a byte order mark, and kills it if the helper itself ends.
- **More of the app's command line:** `launch -AppArgs '-gfxvalidation'` adds one string after any `-scene`, in both
  modes, as `driver.py launch -- ...` does. The helper is started with `powershell -File`, which could take a value
  starting with `-` for a parameter of its own, so `launch -Harness` hands it the string base64-encoded
  (`-EncodedAppArgs`).
- **No scene:** without `-Scene` the app gets no `-scene`, as with `driver.py`, and the Editor opens its own start
  scene. In OS mode `launch` then waits for any scene's name in the window title.
- **A smaller CPU:** `launch -Harness -Cpus 0-3` runs the app on those hardware threads only. The helper takes that
  affinity just while it starts the harness, which inherits it from its first thread on. The engine still counts the
  whole CPU, so add `-AppArgs '-workers N'`.
- **The same commands in both:** `click`, `dblclick`, `move`, `drag`, `scroll`, `key`, `shot`, `info`, `alive`,
  `close` and `quit`; harness mode adds `state`, `object`, `realinput` and `jobload`. `click`, `dblclick` and `drag` take
  `-Mods ctrl,shift` in harness mode only (a `string[]`, sent as the harness's `mods` array); in OS mode `-Mods` stops with an error,
  as user32 input holds no keys around a click. A click that makes the app exit (Don't Save) reports
  `the app exited`.
- **`close` in harness mode** sends `quit` and waits. With unsaved changes it stops at the prompt and leaves the session
  running, so it can be looked at (`shot`) and answered (`click` on Don't Save); `close` again ends the session.
- A process that has just exited is still listed by Windows for a moment, so a `launch` right after a `close` waits up
  to 5 s for it to go.

**Several worktrees.** Each has a driver of its own, and they take turns ([above](#one-editor-at-a-time)).
- **State per worktree:** the session file, the app log and the `imgui.ini` backup are in the worktree's
  `RZE\_build\driver\`. `rz-workflow run` and `stop` find the session there too, through `dev.py`.
- **Whose Editor it is** comes from the path of its exe (`Get-Editors`), so a command never reaches another worktree's.
- **`launch` is refused while any Editor is open,** in either mode. `rz-workflow` has checked that just before, but
  somebody can have opened one by hand since.
- **An OS mode session** is recorded in `%TEMP%\rze-driver\desktop-session.json`, where every worktree's driver sees it.
- **`close` and `quit` end only what `launch` started.** They fail for any other Editor in the worktree and name its
  process ID, since it may hold someone's unsaved work.
- **A recorded process ID counts only with its start time,** because Windows gives IDs out again. If a helper was
  killed, the next call ends the harness it left.

### `imgui.ini` is put back

Every Editor run rewrites `RZE/Config/imgui.ini`, which often holds a layout someone means to keep. It isn't tracked
(gitignored), so a fresh clone has none, and the Editor then builds the default dock layout. Both drivers copy it
aside at `launch` and restore it once the app has exited, and the next `launch` restores a backup a dead session
left. When there was no file, they record that (`imgui.ini.absent`, beside the backup), and restoring removes the
file the run wrote, so the next run builds the default layout again; the CI smoke test (`editor_smoke.py`) does the
same. `--keep-imgui-ini` (`-KeepImguiIni`) keeps a run's layout: nothing is backed up, but a dead session's backup is
still restored first, at `launch`. Left on disk, `close` would restore it over the layout being kept.
- **`driver.py`**: `close` and `quit` restore it, and so does the helper if the session ends any other way. If the helper was
  killed, `close` still restores it. Both return once the whole session has ended, a nested KWin included. A nested
  session runs with `nested-imgui.ini` in its place ([A layout of its own](#a-layout-of-its-own)).
- **`driver.ps1`**: the backup is a file, `RZE\_build\driver\imgui.ini.backup`, since no process lasts the session in
  OS mode. `close` and `quit` restore it; a `close` that stops at the prompt keeps it until the app has exited.

## `WindowsChecks.md`

Work done on Linux can't be built or run on Windows there. What a Windows machine still has to check after it is
tracked in Linear, in the RZE team's **Windows** project: one issue per check (`[Windows] Check <ID>: ...`, with its
steps and what to expect), under five parents, RZE-225 for the harness checks and RZE-226 to RZE-229 for the hands-on
sessions that need someone at the machine. Windows-only work items are issues in the same project.

`.claude/WindowsChecks.md` is how to run them: pull, the steps every run starts with (build all three configurations,
the unit tests, a burn and a smoke run of the Editor), then the open check issues in order, and a few notes for
running them. Claude on Windows reads and comments on the issues through the Linear MCP server, so that machine
needs it set up. It records each result as a comment on its issue and leaves the issue open; on Linux, Claude reads the
comments, closes the checks that passed and turns failures into work items. A check is added with each change that
affects Windows. Results from before the checks moved to Linear (2026-11-14) are in the file's git history.

## Key files

- `EditorHarness/Src/HarnessApp.h/.cpp` (the commands), `HarnessChannel.h/.cpp`, `HarnessInput.h/.cpp`,
  `HarnessJobLoad.h/.cpp`, `HarnessKeys.h/.cpp`, `HarnessMain.cpp`, `HarnessStdin.h` with `Windows/` and `Linux/`
- `EditorHarness/EditorHarness.sharpmake.cs`
- `Editor/Src/EditorApp.h` (`GetContext`), `Modules/Rendering/Src/Rendering/Renderer.h` (`ReadBackBuffer`)
- `.claude/skills/run-rze/SKILL.md`, `driver.py`, `driver.ps1`, `threadtest.ps1`, `nested-imgui.ini`
- `.claude/workflow/config.json` and `dev.py` (`rz-workflow`'s commands)
- `Tools/Linux/LaunchOnOutput.py` (`--output`)
- `.claude/WindowsChecks.md`
