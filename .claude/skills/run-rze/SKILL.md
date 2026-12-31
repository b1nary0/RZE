---
name: run-rze
description: Build, run, and drive the RZE engine's Editor (RZEStudio) on Windows or Linux. Use when asked to start or launch the editor, build the solution, burn assets, take a screenshot of the editor or scene view, click around the ImGui UI, or verify a rendering/editor change in the running app.
---

RZE is a C++ engine with a Dear ImGui editor: DX11 on Windows, OpenGL on Linux. An agent drives the running Editor
with real mouse and keyboard input and client-area PNG screenshots. Each call does one action; the editor process holds
the state between calls.

- **Windows:** `.claude/skills/run-rze/driver.ps1`: user32 input, or EditorHarness with `launch -Harness`. The sections below, up to **Linux**, are Windows'.
  Paths are relative to the repo root; the commands are PowerShell 5.1.
- **Linux (KDE Plasma, Wayland):** `.claude/skills/run-rze/driver.py`, with the same commands. See **Linux** at the end.

## Prerequisites

- Visual Studio with the C++ workload. This was verified with VS 18 Community. **Build** below finds its MSBuild with `vswhere`.
- An interactive desktop session. Without `-Harness`, the driver moves the real cursor and steals focus, so don't use the machine while it runs.

## Opening the Editor: one at a time

One Editor runs at a time on a machine, and lanes get it in the order they asked. **Open it with `rz-workflow run`, as a
background command** (Bash tool, from your worktree), on Windows and Linux:

```bash
rz-workflow run --scene DrawLineTest.scene               # a harness session, off the desktop's mouse and keyboard
rz-workflow run --scene Sponza.scene --settle 20 -- -gfxvalidation   # what follows -- goes to the app
rz-workflow run --desktop --scene DrawLineTest.scene     # without the harness: real input, on the screen
rz-workflow do threadtest --threads 4 --runs 5 --phase 8  # the thread test, which keeps its turn until it's done
rz-workflow stop                                         # closes yours
```

- **It waits for its turn, then opens the Editor by itself.** The command ends once the Editor is up, so you're told. Its
  output says your place in the line, and who has the Editor now. In the foreground it's ended after some minutes, and
  loses its place.
- **An Editor the user opened counts too** on Windows, from any worktree. On Linux only `run --desktop` and the thread test
  wait for it. The off-screen sessions that `rz-workflow run` opens otherwise don't.
- **Close yours as soon as your shots are taken,** and before you ask the user anything. Others may be waiting. Never close
  one you didn't open.
- **Run `rz-workflow stop` also if yours has closed already,** e.g. after Don't Save. It puts `imgui.ini` back, and leaves
  alone an Editor that another lane has opened since.
- **An Editor belongs to the worktree that opened it.** In the main checkout, which several sessions use, give an ID:
  `rz-workflow run --owner RZE-424 --scene ...`, then `rz-workflow stop --owner RZE-424`.
- **The rest is the driver's:** `shot`, `click` and the others below. Its own `launch` and `threadtest` refuse without a
  turn. The options they describe are `rz-workflow run`'s too, spelled as `driver.py` spells them on both systems:
  `python .claude/workflow/dev.py run --help`.
- **A person who drives it by hand,** in a shell without `rz-workflow`, sets `RZ_WORKFLOW_TURN` to `editor` there first.
  Lanes never do: it gets past the line.

## Build

`rz-workflow setup` does all of this, and `rz-workflow build` only the build, on Windows and Linux. By hand, from the repo
root, in this order:

```powershell
Push-Location RZE; & .\GenerateSolutions.bat; Pop-Location
$msbuild = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -find MSBuild\**\Bin\MSBuild.exe
& $msbuild RZE\RZE.sln /p:Configuration=Development /p:Platform=x64 /m /v:minimal /nologo
& .\RZE\_build\development\SourceAssetBurner.exe
```

| step | why |
|---|---|
| `GenerateSolutions.bat` | Sharpmake generates `.sln`/`.vcxproj`, which are gitignored. **Re-run it after adding or removing any source file**, or the new file won't compile. |
| MSBuild | Builds Development x64 (optimized, with asserts, logging and symbols) into `RZE\_build\development\`, what the driver runs unless `-Config` says otherwise. Use `/p:Configuration=Debug` (`RZE\_build\debug\`) to step through code the optimizer rearranges. A clean incremental build is fast. |
| `SourceAssetBurner.exe` | Imports `RZE\Assets\3D\**` into `RZE\ProjectData\` (gitignored). Needed once after cloning. Takes about 15 s and writes into `RZE\ProjectData` wherever you run it from. |
## Run (agent path)

```powershell
$d = '.\.claude\skills\run-rze\driver.ps1'
# First, in Bash: rz-workflow run --desktop --scene DrawLineTest.scene   (waits its turn, then 5 s for assets)
& $d shot                                  # -> $env:TEMP\rze-shots\<timestamp>.png
& $d click -X 60 -Y 95                     # select "NeckMech" in the Object Browser
& $d click -X 2328 -Y 263                  # tick "Mesh Bounds" (Debug Draw) in Object Inspector
& $d click -X 2372 -Y 143; & $d key -Keys '^a45{ENTER}'   # set Rotation Y = 45
& $d shot -Out "$env:TEMP\rze-shots\flow.png"
& $d alive                                 # running pid=... responding=True
& $d quit                                  # kills the Editor; the edits above are discarded
```

`quit` kills the process, so the engine's shutdown never runs. To check that too, end a run with `close`, which closes
the window the way a user would:

```powershell
& $d close                                 # closed code=0, or fails with the crash's exit code (e.g. 0xC0000005)
```

**Always Read the screenshot afterwards and look at it.** Coordinates are client-area physical pixels, the same space as the screenshot.

| command | what it does |
|---|---|
| `launch [-Scene X.scene] [-Config debug\|development\|retail] [-SettleSeconds 5] [-KeepImguiIni] [-AppArgs '...']` | Starts `Editor.exe -scene X`, or without `-Scene` just `Editor.exe`, which opens its own start scene (`RenderTest.scene`), with the working directory set to `RZE\_build\<config>` (`development` by default). `-AppArgs` is one string of more arguments for the app, after any `-scene`, e.g. `-AppArgs '-gfxvalidation'`; quote it, or PowerShell takes the leading `-` for one of the driver's own parameters. `rz-workflow run` calls it: it needs a turn, and refuses while any Editor is open ([above](#opening-the-editor-one-at-a-time)). Backs up `RZE\Config\imgui.ini` first (below); `-KeepImguiIni` keeps the layout the run leaves instead. |
| `shot [-Out path.png]` | Captures the client area only. Defaults to `$env:TEMP\rze-shots\`. |
| `click -X -Y [-Mods ctrl,shift,alt]` | Left click. `-Mods` holds those keys around it, e.g. `-Mods ctrl` adds to the selection; harness sessions only (`dblclick` and `drag` take it too). |
| `dblclick -X -Y` | Two left clicks close enough together to count as a double-click (two `click` calls are too far apart). Double-clicking an object in the Object Browser focuses the camera on it. |
| `move -X -Y` | Moves the pointer there without clicking, e.g. for a tooltip, or to put it over the scene view, where the Editor takes keys such as W/E/R and Esc. |
| `drag -X -Y -X2 -Y2` | Left-button drag in 10 steps. Verified on the translate gizmo's X arrow. |
| `scroll -X -Y -Notches N` | N wheel notches at (X, Y); + is away from you (zooms the scene view in). |
| `key -Keys '...'` | `SendKeys` syntax. `'^a<value>{ENTER}'` replaces an ImGui number field. |
| `info` | Window title and client size. |
| `alive` | `running pid=N responding=True/False` or `not running`, for this worktree's Editor. |
| `editors` | Every Editor open on the machine, one a line, with its worktree, when it started, and whether it was opened by hand; or `none`. |
| `close [-TimeoutSeconds 30]` | Sends the window `WM_CLOSE`, like its close button, and waits for the process to exit. Prints `closed code=0`. Fails if the editor exits with any other code (a crash while shutting down), or is still open after the timeout. In that case it's left running, so `shot` can show why (the unsaved-changes prompt, an assert dialog), then `quit`. Only for an Editor that `launch` started, as `quit`. With no Editor open, it prints `not running` and puts `imgui.ini` back if a session left a backup. |
| `quit` | Kills the Editor that `launch` started, and waits until the process is gone. Puts `imgui.ini` back, as `close` does; with no Editor running, it only does that. For an Editor opened by hand it fails and names its process ID, since that one may hold someone's unsaved work. |

**`imgui.ini` is put back after every session**, as `driver.py` does. Each Editor run rewrites `RZE\Config\imgui.ini`,
which often holds a layout the user means to keep (CLAUDE.md). `launch` copies it to
`RZE\_build\driver\imgui.ini.backup`; `close` and `quit` put it back once the Editor has exited (their output ends
`; imgui.ini restored`). The file isn't tracked, so a fresh clone has none: then the restore removes the file the run
wrote, so the next Editor run builds the default layout again. A `close` that stops at the unsaved-changes prompt
leaves the backup, since the Editor rewrites the file as it exits: answer the prompt, then `quit` restores it. A backup
a session left behind is put back by the next `launch`, which says so.

### Several worktrees at once

One Editor runs at a time, so lanes [wait in line](#opening-the-editor-one-at-a-time). Every command but `editors` concerns
the Editor of the worktree its `driver.ps1` is in: each has its own session, log and `imgui.ini` backup, in
`RZE\_build\driver\`. Never end an Editor that another worktree or a person opened.

### Harness sessions (`launch -Harness`)

**Prefer `launch -Harness`** for driving the Editor, as on Linux. It runs `EditorHarness.exe` (the Editor plus a harness
beside it, `RZE/EditorHarness`): input, screenshots and questions go through the app itself, as JSON lines on its stdin.
- Your cursor never moves and focus never changes, and the window can be covered or unfocused.
- `shot` is the frame itself, read back from the back buffer, not a screen capture.
- `state` and `object` answer what the Editor holds, so checks don't depend on reading pixels.
- Real mouse and keyboard input is dropped while it runs (`realinput -On on` lets it through).

Use a plain `launch` only for what needs the real desktop: the title bar, Snap Layouts, focus, real-input checks.

```powershell
# First, in Bash: rz-workflow run --scene DrawLineTest.scene   (waits its turn, for the maximized window, then 5 s)
& $d click -X 1526 -Y 123                         # select NeckMech (1770x959 client; measure from a shot elsewhere)
& $d click -X 1654 -Y 563; & $d key -Keys '^a45{ENTER}'   # Rotation Y = 45
& $d object -Name NeckMech                        # "rotation": [0, 45, 0], components, parent, GUID
& $d state                                        # scene, modified, selection, undo, objects
& $d close                                        # stops at the Unsaved Changes prompt (an edit was made):
& $d shot; & $d click -X 883 -Y 508               #   look at it, click Don't Save, as a person would
& $d close                                        # closed code=0 (harness); imgui.ini restored
```

Every command in the table above goes through the harness while a harness session runs, and these work only there:

| command | what it does |
|---|---|
| `state` | The Editor's state as JSON: scene, modified, loading, selection, canUndo/canRedo, atSavePoint, objects. |
| `object -Name N` | One object: GUID, parent, components, position, rotation, scale. |
| `realinput -On on\|off` | Lets the real mouse and keyboard through, or blocks them again (the default). |
| `jobload [-Seconds 10] [-Lane foreground\|background] [-Folder Assets/3D/Sponza]` | Keeps the job system's workers busy decoding that folder's PNG images, uploading nothing, and answers with how many it decoded. |

Two more:

| command | what it does |
|---|---|
| `launch -Harness -Cpus 0-3,16-19` | Runs the app on those hardware threads only (the first 64 can be named). The engine still sizes its worker pool for the whole CPU, so add `-AppArgs '-workers N'`. |
| `threadtest [-Threads 4,8,16] [-Runs 2] [-Phase 15] [-Workers N] [-Scene Sponza.scene] [-Folder ...]` | How the main and render threads do while the workers are busy ([below](#threads-under-load-threadtest)). It launches and closes harness sessions of its own, so close yours first. |

How it works, and what to know:
- **Each call is its own process**, so `launch -Harness` starts a hidden helper (`driver.ps1 helper`) that holds the
  harness's stdin and stdout for the session. Calls reach it through a named pipe with a new name for each session. The
  session and its pipe's name are recorded in `RZE\_build\driver\harness-session.json`, and the app's other output (its
  log lines) goes to `harness-app.log` beside it.
- **`close` behaves like the close button**: with unsaved changes, it stops at the prompt and leaves the session
  running. Answer it with `click` on **Don't Save**, unless the task needs the scene saved; the click says
  `(harness; the app exited)`. Then `close` again ends the session and restores `imgui.ini`.
- **`quit` ends the session at once**: the helper kills the harness, discarding unsaved changes. Prefer `close`.
- A harness that exits is still listed by Windows for a moment, so a `launch` right after a `close` waits up to 5 s for
  it to go before refusing.
- If the helper dies, it closes its harness on the way out, and the next call finds no session. If the helper was killed,
  the next call ends the harness it left.

### Threads under load (`threadtest`)

`driver.ps1 threadtest` (its code is in `threadtest.ps1`) is the Windows version of `driver.py threadtest`, with the
same phases and the same table. **Threads competing for the CPU**, under Linux's **Profiling**, describes both.
- **Leave the PC alone while it runs**, with nothing building. The Editor's window needs the focus, since Windows
  favours the focused program. Without it in a launch's quiet phase, the test stops and names the window that has
  it. If it's lost later, the output ends with a warning.
- **At 4 hardware threads, use five runs:** `rz-workflow do threadtest --threads 4 --runs 5 --phase 8`, about 5 minutes.
- **How long threads waited for a CPU is sampled**, about every 1.2 ms. Windows counts it exactly only for
  administrators (event tracing). Against known waits, the samples read 2 to 28 ms a second low.
- **The render thread is found by where it started:** the busiest of the threads that began in the C runtime, as the
  engine's do. NVIDIA's own threads can use more CPU than it.
- **The busy program is the test itself:** a loop for each hardware thread the Editor may use, in the test's process.
- **Stopping it is safe**, during a launch too. Ctrl+C ends its own session and puts `imgui.ini` back. If the test is
  killed, the session's helper notices and does the same.

Scenes live in `RZE\Assets\Scenes\`:
- `DrawLineTest.scene`: small; NeckMech (5 sub-meshes), M4, and a directional light.
- `Sponza.scene`: heavy; Sponza has 25 sub-meshes. Use `-SettleSeconds 20`.

### Layout reference (maximized, 2560x1392 client)

The editor starts maximized on a 2560-wide monitor. ImGui panels scale with the window, so **re-derive coordinates from a fresh `shot` on any other monitor.**

The editor has no Windows title bar: its menu bar is the title bar (40 px; the OS caption is 31), with the logo, the
menus, the window's title and its own minimize, maximize and close buttons. The client area starts at the top of the
screen, and `shot` includes the bar. Rows marked "(+16)" were moved down by the taller bar (it replaced a 24 px menu bar) without being clicked again.

✓ = clicked through the driver and confirmed. Unmarked = measured from a screenshot only.

| target | client coords |
|---|---|
| Title bar: minimize / maximize (restore) / close buttons | (2445 / 2491 / 2537, 20) (+5). Close asks about unsaved changes, like `close` |
| Title bar: empty part (moves the window; double-click maximizes) | e.g. (1500, 20) (+5) |
| Object Browser rows (Camera, DirectionalLight, ...) | x≈38–60, y = 75 + 18·row (row 0 = Camera). M4 = row 3 → (38, 129); NeckMech = row 2 → (60, 111); Sponza in Sponza.scene → (51, 111) (+16). Its toolbar has since moved the rows down (33 px on Linux): measure again |
| Object Inspector: Position X / Y / Z field | (2310 / 2372 / 2435, 118) (+16) |
| Object Inspector: Rotation X / Y / Z field | (2310 / 2372 / 2435, 159) (+16) |
| Object Inspector: Scale X / Y / Z field | (2310 / 2372 / 2435, 202) (+16) |
| RenderComponent "Mesh Bounds" checkbox (Debug Draw section) | (2328, 279) (+16) |
| RenderComponent "Sub-Mesh Bounds" checkbox (Debug Draw section) | (2328, 303) (+16) |
| DrawLineTest: NeckMech translate gizmo, X arrow (after selecting NeckMech) | measured before the title bar change as drag (1555, 1038) → (1755, 1038); the scene view has since grown, so measure again from a `shot` |

The status bar at the bottom shows `RenderCommand MemArena: <N> KB`, which is the render command memory used per frame. Compare it before and after a change to check render-path cost: for example, 600 debug-line vertices add about 14 KB.

## Run (human path)

Open `RZE\RZE.sln` in Visual Studio, set **Editor** as the startup project, and press F5. `RZE\Editor\_project\Editor.args.json` has preset `-scene` arguments.

## Test

The solution builds `UnitTests` (doctest). Run it after any Editor or Engine change, on Windows and Linux, with the Bash
tool and through the runner, which adds the time and memory limits. Never start it directly:

```bash
rz-workflow test --runs 1            # exit code 0 = every run passed
rz-workflow test --runs 1 "Undo*"    # only the matching test cases; --config debug or retail for another build
```

It covers the undo history, parking, copy snapshots, selection, interaction tracking and the property registry, with no running engine. CI (the Jenkins job `RZE`) runs it in every configuration after the build, on Windows and Linux. Anything that needs a window or the renderer (selection restore, the main camera, rendering) still means building, then driving the editor as above.

## Gotchas

- **Never `ShowWindow(SW_RESTORE)` the editor to focus it.** On a maximized window it un-maximizes it (2560x1392 → 1584x892), the whole ImGui layout reflows, and every coordinate you measured is wrong. The driver only restores when the window is minimized.
- **Graphics validation (the D3D11 debug layer, a GL debug context) is on by default in Debug only.** It costs CPU time in every API call, so Development leaves it off. `-gfxvalidation` turns it on there and `-gfxvalidation 0` turns it off in Debug: `rz-workflow run ... -- -gfxvalidation`. The log says "Graphics validation is on" when it is.
- **`-gfxliveobjects` logs the D3D11 objects still alive at shutdown** (`rz-workflow run ... -- -gfxliveobjects`), and turns validation on to do it. Run to `close`, not `quit`: the report comes from the device's shutdown. It's one `[Warning] D3D11 (4xx): Live ID3D11...` line per object, then "N D3D11 objects outlived shutdown besides the device", or "No D3D11 objects outlived shutdown besides the device." The engine's own "encountered 0 live resources" counts only its resource handles, so it can't see these. OpenGL has no such report, so on Linux the flag only logs that.
- **Debug draws are stripped from Retail builds.** `DebugDrawRenderStage` (debug lines, bounds boxes, the light's direction line, camera frustums) is only added when `RZE_RETAIL` isn't defined, so Debug and Development both show them.
- **Everything reads assets from the source tree, not from `_build\<config>`.** The Editor, Game and SourceAssetBurner set `EDirectoryContext::Source`, so `Filepath` resolves paths against the folder above `_build\` (e.g. `RZE\Assets\Shaders\...`), whatever the working directory. Shader and asset edits take effect on the next launch with no copy step. This also means the shader in `RZE\Assets` is what runs: to capture a "before" image, revert or disable the change in the source file itself. Any `Assets\`/`Config\`/`ProjectData\` folders left under `_build\<config>` are stale copies from the old `AssetCpy.bat`, or empty `ProjectData\` trees the unit tests left before they cleaned up after themselves, and aren't read. `EDirectoryContext::Runtime` (beside the exe) is reserved for a packaged game.
- **A `Filepath` built during static init resolves before `main` sets the context**, so it points beside the exe. Build paths where they're used, or as function-local statics.
- **Large screenshots are downscaled when Read.** A 2560-wide PNG shows at 2000 px with a note to "multiply coordinates by 1.28". Measure positions in the displayed image, then multiply by that factor before passing them to `click`.
- **The window title appears before the scene finishes loading.** Meshes stream in afterwards. `-SettleSeconds` covers this: 5 is enough for DrawLineTest, Sponza needs about 20.
- **`quit` skips shutdown entirely, so it can't catch a crash on exit.** End at least one run per change with `close`. After editing the scene, `close` stops at the unsaved-changes prompt instead: `shot` it and click Don't Save, as a person would (Save only when the task needs the scene saved), then `quit` to put `imgui.ini` back.
- **`Stop-Process` returns about 2 s before `Editor.exe` actually exits.** The render thread and D3D device are still tearing down. `quit` waits for this; don't `launch` immediately after a bare `Stop-Process`.
- **The light's line in DrawLineTest is off-screen at load.** Move the DirectionalLight onto NeckMech (Position ≈ -22.7, 14, -9) to see it.
- **The camera starts inside Sponza.** Bounds boxes there look like long lines crossing the view, not boxes. Use DrawLineTest to judge box shapes.

## Troubleshooting

- **`'GenerateSolutions.bat' is not recognized as an internal or external command`**: you ran it through `cmd /c "cd /d ...\RZE & call GenerateSolutions.bat"` from PowerShell. That failed in this environment even though the file exists. Use `Push-Location RZE; & .\GenerateSolutions.bat` instead.
- **Clicks land in the wrong place after the first one**: something un-maximized the window. Check `& $d info` for client size. Either re-maximize it, or `quit` and open it again.
- **`already open from this worktree`**: a previous session in this worktree left one open. Close
  it with `rz-workflow stop`, or `& $d quit` if that stops at the unsaved-changes prompt.

## Linux (KDE Plasma on Wayland)

### Build

From the repo root:

```bash
(cd RZE && ./GenerateSolutions.sh)              # again after adding or removing any source file
make -C RZE -j"$(nproc)"                        # Development; config=debug or config=retail for the others
./RZE/_build/development/SourceAssetBurner      # once after cloning; about 4 s
```

Then run the unit tests as in **Test** above.

Setup (once): `sudo dnf install clang lld make dotnet-sdk-10.0 SDL3-devel libshaderc-devel assimp-devel`, as in the README.
Warnings are errors (`-Werror`), as on Windows.

### Drive

**Prefer `launch --harness`** for driving the Editor. It runs `EditorHarness` (`RZE/EditorHarness`, the Editor plus
a harness beside it): input, screenshots and questions go through the app itself, as JSON lines on its stdin.
- Your cursor never moves, and focus never changes; the session has no input devices at all.
- The window can be covered or unfocused.
- `shot` is the frame itself, read back from the back buffer, not a screen capture.
- `state` and `object` answer what the Editor holds, so checks don't depend on reading pixels.
- Real mouse and keyboard input is dropped while it runs (`realinput on` lets it through).

Use OS input (no `--harness`) only for what needs the real desktop: the compositor, window decorations and focus,
Snap Layouts, or RenderDoc's capture key.

```bash
d=".claude/skills/run-rze/driver.py"
rz-workflow run --scene DrawLineTest.scene   # in the background: waits its turn; off-screen, then 5 s for assets
$d click 2317 155                                # select NeckMech (coordinates: the nested layout reference, below)
$d click 2444 803; $d key '^a45{ENTER}'          # Rotation Y = 45
$d object NeckMech                               # "rotation": [0, 45, 0], components, parent, GUID
$d state                                         # scene, modified, selection, undo, objects
$d shot                                          # the frame itself, UI and all
$d key '^z'; $d close                            # "closed code=0" once nothing's unsaved
```

The same commands without `--harness` use real input instead:

```bash
rz-workflow run --desktop --scene DrawLineTest.scene   # in the background: waits its turn, then 5 s for assets
$d shot                                       # -> $TMPDIR/rze-shots/<timestamp>.png (usually /tmp), client area only
$d click 2317 155                             # select NeckMech (on the desktop, panels sit where your layout has them:
$d click 2444 803; $d key '^a45{ENTER}'       #   check these against a `shot`) / Rotation Y = 45
$d log --grep error                           # the Editor's output (stdout and stderr)
$d close                                      # closes the window as a user would: "closed code=0"
```

`launch` starts a helper for the session, which holds the virtual input devices and the Editor's process. Every other
command returns in well under a second. Coordinates are **client-area pixels**, the same space as `shot`'s images; Read
downscales a 2560-wide image to 2000, so multiply what you measure by 1.28.

| command | what it does |
|---|---|
| `launch [--harness] [--scene X.scene] [--config debug\|development\|retail] [--app Editor\|Game] [--settle 5] [--keep-imgui-ini] [--nested [--refresh 240]] [--output DP-2] [--cpus 0-3,16-19] [-- args...]` | Starts the app under the driver, from `_build/<config>` (`development` by default). `rz-workflow run` calls it: the Editor needs a turn ([above](#opening-the-editor-one-at-a-time)), a Game doesn't, but its session holds up the line for the Editor until it's closed. Refuses if one is running. Backs up `RZE/Config/imgui.ini` first (below). `--harness` runs EditorHarness (above); it's the Editor's only, and can't be combined with `--renderdoc`. `--output` opens it on that monitor, and `--nested` (with `--harness`) off-screen in a KWin of its own (both below). `--cpus` runs it on those hardware threads only; the engine still sizes its worker pool for the whole CPU, so add `-- -workers N`. |
| `outputs` | The monitors `launch --output` takes, by KWin's name: `DP-1\t2560,0 2560x1440`. |
| `state`, `object NAME`, `realinput on\|off` | Harness sessions only: the Editor's state (scene, modified, selection, undo, objects); one object's GUID, parent, components and transform; whether the real mouse and keyboard reach the app. |
| `shot [--out path.png]` | With `--harness`, the frame read back from the back buffer (about 1 s, as it's encoded). Otherwise, it focuses the app and captures its client area (spectacle). |
| `click X Y [--button left\|right\|middle] [--mods ctrl,shift,alt]`, `dblclick X Y [--mods ...]`, `move X Y` | A click, a double-click, a hover. `--mods` holds those keys around the press and release: `--mods ctrl` adds an object to the selection, `--mods shift` selects a range. |
| `drag X Y X2 Y2 [--button ...] [--mods ...]` | A drag in 10 steps, the modifiers held from before the press to after the release. |
| `scroll X Y N` | N wheel notches at (X, Y); + is away from you (zooms the scene view in). |
| `key KEYS` | SendKeys syntax, as `driver.ps1` takes: `^` Ctrl, `+` Shift, `%` Alt, `{ENTER}` `{TAB 3}` `{F5}` `{ESC}`, `~` Enter, `{+}` for a literal +. US layout. |
| `info`, `alive` | The window's title and client area; `running pid=N app=EditorHarness in <worktree>` or `not running`. |
| `windows [--all]` | Windows opened since `launch` (e.g. the Game, or Dolphin from "Show in Explorer"). |
| `close-window CAPTION` | Closes a window opened since `launch`, by its exact caption. Never one that was already open. |
| `close [--timeout 30]` | Closes the app's window as a user would and waits: `closed code=0`, or an error with the code. Stops at the unsaved-changes prompt (see `shot`), so `quit` after edits. |
| `quit` | Kills the app, like `driver.ps1 quit`. Like `close`, it returns once the whole session has ended, an off-screen KWin too. |
| `log [-n 40] [--grep TEXT] [--engine]` | The app's output. A Game launched from the Editor writes here too. `--engine` reads the newest `RZE/Logs/RZELOG_*.txt` instead. |
| `clip get`, `clip set TEXT` | The system clipboard (wl-paste, wl-copy), to check ImGui's copy and paste. |
| `optick [--seconds 2] [--out raw.bin] [--scopes A,B] [--subtract C] [--top N] [--worst N] [--thread NAME]` | Takes an Optick capture over the network, as Optick's viewer does, and counts what arrived. Debug and Development only. With `--scopes`, also decodes it: the main thread's frames (mean, median, p95, p99) and each scope's time a frame and share of the frame; `--subtract` takes those scopes' time off each frame first (e.g. `ObjectBrowserPanel::Draw(`, whose cost grows with the scene); `--top` lists the costliest scopes, and `--worst` the longest frames with what took their time. `--thread "Render Thread"` reports on that thread instead: its frames are its batches of commands. A name matches any scope containing it, as `OPTICK_EVENT()` names scopes by signature (`void GameScene::Update()`). Launch with `-- -vsync 0`, or a fast frame measures the display's refresh. A capture now and then arrives empty (only a handshake); take it again. |
| `jobload [--seconds 10] [--lane foreground\|background] [--folder Assets/3D/Sponza]` | Harness sessions only: keeps the job system's workers busy decoding that folder's PNG images, uploading nothing, and answers with how many it decoded. |
| `threadtest [--threads 4,8,16] [--runs 2] [--phase 15] [--workers N] [--scene X.scene] [--nested]` | How the main and render threads do while the workers are busy (below). |
| `launch --renderdoc ...`, then `renderdoc-capture [--timeout 30]` | Runs the app under `renderdoccmd` (`sudo dnf install renderdoc`), then captures the next frame: presses RenderDoc's capture key (F12), waits for the `.rdc`, saves its thumbnail beside it and counts its draws, dispatches, debug groups and GL calls. Captures go to `$XDG_RUNTIME_DIR/rze-driver/renderdoc/`; open one with `qrenderdoc <file.rdc>`. |

How it works, and what to know:

- **`imgui.ini` is put back after every session.** Each Editor run rewrites `RZE/Config/imgui.ini`, which often holds
  a layout the user means to keep (CLAUDE.md). `launch` copies it aside; `close` and `quit` restore it once the app has
  exited (their output says `imgui.ini restored`), and so does the helper if the session ends any other way. The file
  isn't tracked, so a fresh clone has none: then the restore removes the file the run wrote, and the Editor builds the
  default layout next time. If a session died before it could, the next `launch` restores that backup first and says
  so. Pass `--keep-imgui-ini` only when the run is meant to change the layout: nothing is backed up, and the layout the
  run leaves stays (a dead session's backup is still restored first, at `launch`, as `driver.ps1` does).

- **It moves the real pointer and takes focus**, like `driver.ps1`. Don't use the mouse while it's acting. Before any
  input it checks, through KWin, that the app's window is active and the point is inside it, so input can't land in
  another window.
- **Input is real**: virtual uinput devices (an absolute pointer, so clicks land on the exact pixel, and a keyboard)
  that KWin treats like any others. Your user needs write access to `/dev/uinput` (an ACL on this machine).
- **KWin finds, focuses and closes windows** through scripts loaded over D-Bus. It needs a KDE Plasma session; GNOME
  isn't supported.
- **A RenderDoc session runs on XWayland** (`SDL_VIDEO_DRIVER=x11`), with SDL's GL-drawn window surfaces off
  (`SDL_FRAMEBUFFER_ACCELERATION=0`). RenderDoc disables capturing for the whole process ("captures disabled" in its
  overlay) once anything calls GL it doesn't support, and SDL draws the splash screen's window surface with
  fixed-function GL; this RenderDoc build also only reads its capture key through xlib. RenderDoc deletes its log
  (`/tmp/RenderDoc/*.log`) when the app exits cleanly, so read it while the session runs.
- **`launch --harness --nested` keeps the desktop out of it**: for smoke tests while you use the machine. The helper
  starts a KWin of the session's own (`kwin_wayland --virtual`, one 2560x1440 output, nothing on screen) on a D-Bus
  session of its own, and runs the app there. No window appears, focus and your clipboard are left alone, and whatever
  the app opens (a Game, a file manager) opens there too. `windows`, `close-window` and `clip` act on the nested
  session. The app is that KWin's only window, so it's focused and never throttled to `UnfocusedFrameRate`. The
  virtual output runs at 240 Hz, as the desktop's monitors do here (`--refresh HZ` for another rate; the launch line
  says what KWin made of it, e.g. `2560x1440@239.88`): KWin's virtual backend starts at 60 Hz, so the driver adds a
  custom mode with `kscreen-doctor` and switches to it. With vsync the app runs at that rate, and a click is about
  80 ms, as on a focused desktop window. KWin and the services its bus starts get config, data, state and cache folders
  of their own (`rze-driver/nested-home/`, made fresh each session): with the desktop's, a nested KWin writes its
  virtual output into `~/.config/kwinoutputconfig.json`. `close` and `quit` end the whole session, KWin, its bus and the services they started included; a session
  that died leaves `$XDG_RUNTIME_DIR/rze-driver/nested.pgid`, and the next `launch` ends it and says so. KWin's own
  output is in `nested.log` beside it. Harness only: nothing gives the nested KWin real input devices, so a plain
  `launch` can't drive it. Performance A/B runs stay visible on the desktop (CLAUDE.md).
- **`launch --output DP-2` picks the monitor**, which the engine's `-launchMonitor` can't do on Wayland: the compositor
  places windows there. The app runs under `Tools/Linux/LaunchOnOutput.py`, which loads a KWin script that sends the
  app's windows (matched by PID) to that output, then runs the app in its own process, so the PID and process group
  are unchanged. It moves the splash and the main window, and anything that leaves the output within 3 s of the main
  window appearing (on XWayland, under `--renderdoc`, SDL places the window on its `-launchMonitor` after it's shown).
  Then it unloads the script. Later windows open wherever KWin puts them. What it saw is in
  `$XDG_RUNTIME_DIR/rze-driver/launch-on-output.log`. Without `--output`, KWin chooses, usually the monitor with the
  pointer.
- `close` and `quit` end the session, and everything it started: the app runs in a process group of its own, so a
  Game launched from the Editor, or the app under `renderdoccmd`, goes with it. A Game launched with **File > Launch Game...** shows up in `windows` (caption
  `Game Title`, from Engine.ini) within a few seconds; `close-window "Game Title"` ends it.
- **Launch Game with unsaved changes opens the Unsaved Changes prompt**, a modal that ignores clicks elsewhere. The
  panels look dimmed in `shot` while it's open.
- **ImGui's `{ESC}` cancels a field's edit**: end a typed value with `{ENTER}`.
- Delete in the Content Browser moves the file to `ProjectData/.Trash/` (for undo) and on to the system trash
  (`~/.local/share/Trash`) when the Editor closes, from its own folder, so its `.trashinfo` gives the path under
  `Assets`. To restore one without relying on a desktop's tools, do what the freedesktop.org Trash spec defines as a
  restore: move `~/.local/share/Trash/files/<name>` to its `Path=` (percent-decoded), then delete
  `info/<name>.trashinfo`. (`gio trash --restore` needs gvfs, which KDE installs often lack.)
- **Where things are** depends on the dock layout, the client size and the monitor. A nested session fixes all
  three, so its coordinates are exact (below). On the desktop the Editor uses your `RZE/Config/imgui.ini`, which you
  rearrange, so take positions from a fresh `shot` there.

### Profiling

- **Per scope:** `driver.py optick` (the table above). Try it before any capture made from code.
- **Per function:** `perf`, attached to the running Editor. `pgrep -f _build/development/EditorHarness` gives the PID,
  and `-t <pid>` records only the main thread:
  - `perf record -e task-clock -t <pid> -o <file> python3 -c "import time; time.sleep(10)"`
  - `perf report -i <file> --no-children --sort symbol --stdio`
  - Call stacks (`-g`) need `/proc/sys/kernel/perf_event_paranoid` at 1 or lower. Fedora's default is 2, which allows
    flat profiles only. Ask the user to lower it with `sysctl`; it resets at reboot.
- **A few % slower in code the change didn't touch** can be code layout: the same instructions at other addresses.
  Build both sides from clean with `CPPFLAGS=-falign-functions=64 make config=development` and compare again. If the gap
  goes, it was layout.
- **Threads competing for the CPU:** `driver.py threadtest` launches the Editor once for each size and run, limited to
  that many hardware threads, with the worker count the engine would choose for them (`--workers` for another). It
  measures four phases: quiet, background jobs, foreground jobs, and foreground jobs beside a busy program. The table
  gives frame times, how long the main and render threads were ready but had no CPU (ms a second), and jobs a second.
  - The jobs upload nothing, so slow frames come from the threads competing, not from uploads.
  - Run it on the desktop with nothing else building. `--nested` is only for trying the test out.
  - It takes about 80 s a launch at the default 15 s a phase, so about 8 minutes in all.
  - At 4 hardware threads the runs differ (foreground p99 from 6.97 to 8.48 ms over five), so two aren't enough there:
    use `--threads 4 --runs 5 --phase 8`, and read the "p99 by run" column.
  - It needs `taskset` and the kernel's per-thread waiting times, and stops before launching if either is missing.
  - `driver.ps1 threadtest` does the same on Windows ([its differences](#threads-under-load-threadtest)).
- **An Optick capture from code** (a temporary hook in `RZE_Engine::Run`) goes before `OPTICK_FRAME("Main")`, and passes
  `force = false` to `StartCapture`, `StopCapture` and `SaveCapture`. Stop and save on separate frames: Optick keeps one
  pending state, so a save in the same frame replaces the stop.

### Layout reference (nested sessions)

`launch --nested` always gives a 2560x1440 client on one virtual output. It also runs with a layout of its own,
`.claude/skills/run-rze/nested-imgui.ini`, copied over `RZE/Config/imgui.ini` for the session (your file is backed up
and put back as usual, and `--keep-imgui-ini` runs with yours instead). So these hold however you've arranged your
own panels. To change the nested layout, copy a layout over `nested-imgui.ini` and measure this table again.

✓ = clicked through the harness and checked with `state` / `object` (each axis given its own value, so a miss shows),
or with before/after `shot`s. Unmarked = measured from a `shot` only.

| target | client coords |
|---|---|
| Object Browser: Add GameObject button (its toolbar, at the right) | (2498, 76) ✓ |
| Object Browser rows (Camera, DirectionalLight, NeckMech, M4 in DrawLineTest) | x = 2317, y = 111 / 133 / 155 / 177 ✓ |
| Object Inspector: X / Y / Z fields (after selecting an object) | x = 2372 / 2444 / 2517 ✓ |
| Object Inspector: Position / Rotation / Scale rows | y = 780 / 803 / 827 ✓ |
| RenderComponent "Mesh Bounds" / "Sub-Mesh Bounds" checkboxes (NeckMech) | (2404, 956) / (2404, 980) ✓ |
| File / Edit / View / Help menus | x = 90 ✓ / 130 / 173 / 214, y = 20. `{ESC}` doesn't close a menu (the Editor has no keyboard navigation): click its name again ✓ |
| File menu items: New Scene, Load Scene, Save Scene, Build Game, Launch Game, Exit | x ≈ 120, y = 55 / 73 / 91 / 114 / 132 / 155 |
| Bottom dock: Content Browser / Log tabs | (58, 1404) / (133, 1404) ✓ |
| Title bar: minimize / maximize (restore) / close buttons | (2446 / 2491 / 2537, 20). Maximize moves every coordinate here; close asks about unsaved changes, like `close` |
