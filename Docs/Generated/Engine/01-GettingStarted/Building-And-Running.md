# Building & Running RZE

RZE builds on **Windows** (Visual Studio, DX11) and **Linux** (clang and GNU make, OpenGL 4.5). One Sharpmake
description generates both: Visual Studio solutions on Windows, Makefiles on Linux. The steps are the same on each;
only the tools differ.

## Prerequisites

| | Windows | Linux |
|---|---|---|
| Tools | Visual Studio 2026 with the C++ workload (the v145 toolset) and Windows SDK 10.0.26100, .NET 8 or later (for Sharpmake) | `sudo dnf install clang lld make dotnet-sdk-10.0` (any `dotnet-sdk-*` from 8.0 on; Fedora 45 no longer packages 8.0) |
| Libraries | Committed under `ThirdParty\` (SDL3, assimp, Optick, DirectXTK) | `sudo dnf install SDL3-devel libshaderc-devel assimp-devel` |
| Graphics | Direct3D 11 | An OpenGL 4.5 core driver |

Linux is developed on Fedora 45 under KDE Plasma (Wayland), with an NVIDIA driver. The depot can be anywhere on
either platform.

## The canonical build sequence

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    A["Generate<br/>GenerateSolutions.bat: RZE.sln and .vcxproj files<br/>GenerateSolutions.sh: Makefile, RZE.make and .make files"] --> B["Compile<br/>Windows: msbuild RZE.sln<br/>Linux: make<br/>(Development unless config= says otherwise)<br/>(Engine, Rendering, Utils, Externals, EditorLib,<br/>SourceAssetBurner, Editor, EditorHarness,<br/>Game, UnitTests)"]
    B --> T["Run UnitTests"]
    T --> C["Burn assets<br/>SourceAssetBurner<br/>(Assets/3D/*.obj -> ProjectData/Mesh + Material/*)"]
    C --> E["Run the Editor or the Game<br/>(both read Assets/, Config/ and ProjectData/<br/>from the source tree)"]
```

CI runs exactly this sequence on both platforms, then a smoke test of the Editor ([CI](#ci), below).

## Step by step

1. **Generate the projects.** Again after adding or removing any source file: the generated files aren't committed.
   - Windows: `RZE\GenerateSolutions.bat` runs `Tools\Sharpmake\Sharpmake.Application.exe`, producing `RZE.sln` and
     a `.vcxproj` per project under its `_project\` folder.
   - Linux: `RZE/GenerateSolutions.sh` runs the same Sharpmake with `dotnet`, producing `RZE/Makefile` (the build:
     every project's objects compile at once, then `RZE.make` links), `RZE/RZE.make` (the same build, one project
     after another) and a `.make` per project under its `_project/` folder.

   See [09-BuildSystem/Sharpmake-Project-Graph.md](../09-BuildSystem/Sharpmake-Project-Graph.md).

2. **Compile.** Output lands in `RZE/_build/<config>/` (`debug`, `development` or `retail`; see
   [Configurations](#configurations)).
   - Windows: `msbuild RZE.sln /property:Configuration=Development`, or pick the configuration once in Visual Studio,
     which remembers it. Warnings are errors (`/W3 /WX`).
   - Linux: `make -j$(nproc)` in `RZE/` builds Development, `config=debug` or `config=retail` the others, and
     `make Editor` one project. `RZE.make` on its own (`make -f RZE.make`) defaults to Debug, as Sharpmake writes it.
     Warnings are errors here too (`-Wall -Werror`). Executables have no extension (`_build/development/Editor`).
   - **Just the Game:** `RZE/BuildGame.bat` on Windows finds the 64-bit MSBuild through `vswhere` and builds
     the Game through `RZE.sln` as Development|x64, as Visual Studio does, so neither makes the other rebuild the
     libraries the Game and the Editor share. `RZE/BuildGame.sh` on Linux runs
     `make config=development -j$(nproc) Game`. The Editor's **Build Game** and **Launch Game** run whichever one
     belongs to the platform (see [Editor-Camera-And-Build-Launch.md](../07-Editor/Editor-Camera-And-Build-Launch.md)).

3. **Burn assets** (offline asset conditioning; see
   [05-AssetPipeline/Asset-Burning-Pipeline.md](../05-AssetPipeline/Asset-Burning-Pipeline.md))
   ```
   _build/<config>/SourceAssetBurner
   ```
   With no argument, this walks `Assets/3D/` and converts every `.obj` into RZE's binary `.meshasset` and
   `.materialasset` formats under `ProjectData/` (about 15 seconds on Windows, 4 on Linux). `ProjectData/` **isn't
   tracked in git**, so do this once after cloning, and again after pulling importer changes (for example the
   2026-10-10 change that stopped models being mirrored; see [World-Conventions.md](../02-Architecture/World-Conventions.md)).
   Linux's file system is case-sensitive, so a texture a model names in another case is found the way Windows would
   find it (`FileNames::FindIgnoringCase`).

4. **Where the executables find their data.** Nothing is copied into `_build`. The Editor, the Game and
   `SourceAssetBurner` all set `EDirectoryContext::Source` at start-up, so their relative paths (`Assets/`, `Config/`,
   `ProjectData/`, and `Logs/` for their logs) resolve against the **source tree**: the folder above `_build/`, or
   beside the executable when it isn't under `_build/`. Shader, asset, config and scene edits show up on the next
   launch, in either app. The other context, `EDirectoryContext::Runtime` (beside the executable), is kept for a
   future packaged game. See [Utils-Library-Reference.md](../06-Platform-And-Infrastructure/Utils-Library-Reference.md).

   A `Filepath` built during static initialisation resolves before `main` sets the context, so build paths when
   they're used, not in globals.

5. **Run.** `_build/<config>/Game` (`Game.exe`) or `_build/<config>/Editor` (`Editor.exe`), optionally with
   `-scene Sponza.scene` (a scene in `Assets/Scenes`).

## Configurations

| | Debug | Development | Retail |
|---|---|---|---|
| For | Stepping through code the optimizer rearranges | Everyday work and testing | The build that ships |
| Optimization, Linux | Off (`-O0`) | `-O2`, with frame pointers (`-fno-omit-frame-pointer`) | `-O3 -mavx2` |
| Optimization, Windows | Off, no inlining | On, any inlining (`/Ob2`) | Maximize speed, any inlining, AVX2 |
| Windows CRT | Debug (`/MDd`) | Release (`/MD`) | Release (`/MD`) |
| Symbols | ✓ | ✓ | ✓ |
| Asserts, logging, the Game's ImGui, `START_TIMED_BLOCK`, `RZE_DISABLE_OPTIMIZATION` | ✓ | ✓ | — (`RZE_RETAIL`) |
| Graphics validation (the D3D11 debug layer, a GL debug context) | On (`-gfxvalidation 0` turns it off) | Off (`-gfxvalidation` turns it on) | — |

- **Development is the default:** `make` in `RZE/`, both `run-rze` drivers, VS Code's default build task and its first
  launch configurations, and the Editor's Build Game and Launch Game. Use Debug when the debugger's view of an
  optimized function isn't enough, or wrap just that function in `RZE_DISABLE_OPTIMIZATION`
  ([Debug-Services-And-Logging.md](../06-Platform-And-Infrastructure/Debug-Services-And-Logging.md#reading-an-optimized-function-in-the-debugger)).
- **What each has** is decided in `Utils/Src/Utils/DebugUtils/DebugConfig.h` (Debug and Development have every
  debugging aid, Retail none), and the compiler settings in `Make/Sharpmake/BaseProject.sharpmake.cs`. Besides
  optimization and validation's default, the debug CRT's own checks (on the heap and in the standard library, which
  report through its hook) are all Debug has that Development doesn't: Development links the release CRT.
- **Formerly Release.** Development was called Release until 2026-11-08 (`7439d711`), and only had asserts from
  `139bfcb1`, the same day. Measurements in these pages that say "Release (now Development)" were taken in it before
  then.

## Unit tests

`_build/<config>/UnitTests` runs the unit tests ([doctest](https://github.com/doctest/doctest) 2.4.11, vendored in
`ThirdParty/Include/doctest/`). It exits non-zero if any fail; doctest's options apply (`--help`, `-tc="name*"` to
pick test cases, `-s` to show passing checks). Only the "Real device" suite (below) needs a display. Without one, those
tests skip themselves with a message, and with `RZE_TEST_DEVICE=required` (for CI) they fail instead.

Each test case prints `start: <name>` as it starts, so the last such line names the test that's running, or the one that
hung. Otherwise it prints only failures, engine log lines and the summary. A doctest listener prints it
(`TestStartListener.cpp`), beside whichever reporter is active. It writes to stdout even with `--out`, so on CI the names
are in the Jenkins console log and `unittests.xml` holds only the report. `-q` turns it off. `rz-workflow test` prints
the names too, and `-v` adds each test's duration.

- **Project:** `UnitTests/` (`UnitTests.sharpmake.cs`). It links `EditorLib`, the Editor's code as a static library,
  and through it `Engine`, so tests can cover either. Generate again after adding a test file.
- **Layout:** `UnitTests/Src/Editor/`, `Src/Engine/`, `Src/Rendering/` and `Src/Utils/` mirror the code under test. A `Linux` or `Windows` folder in them is built only on that platform, as in the code (e.g. `Src/Utils/Linux/ShellLinuxTests.cpp`). Shared helpers:
  - `TestComponents.h`: a test component with one property of each kind (`EditorOnly`, `Exclusive`, `ReadOnly`, computed), registered with `RegisterTestComponents()`.
  - `TestFolder.h`: `ScopedTestFolder`, a scratch folder beside the executable that's emptied at the start and removed at the end; and `RemoveEmptyFolders(folder)`, which removes a folder and the empty ones above it, up to the executable's, for tests that write where the editor keeps its own files (the trash, thumbnails).
  - `TestOperation.h`: an `AsyncOperation` a test can drive step by step.
  - `TestDevice.h`: for the "Real device" suite. `TestDevice::IsAvailable()` (the skip), `TestWindow` (a hidden window for the build's graphics API), `ScopedTestRenderer` (the `Renderer`, started and shut down for one test) and `ScopedTestRenderThread` (a `RenderThread` of the test's own).
- **What's covered:**
  - Editor: `UndoHistory` (steps, merging, the cap, the redo branch, `OnDropped`, the save point), `ParkedSubtree`, `GameObjectSnapshot` and the clipboard, `EditorSelection` and `InteractionTracker`; the file browser's listing and save names (`FolderListing`); thumbnails (`Thumbnails`, `ThumbnailQueue`) and `MeshFraming`; the status bar's `TaskTracker`; settings pages; `AssetFiles` and its commands (renames, the trash, and what goes to the Recycle Bin from where, with a stand-in for it).
  - Engine: `ComponentPropertyRegistry`, `GameScene` (including components loading and saving in the scene file's order), `HeadlessScene`, `AsyncOperationManager` and `JobScheduler` (lanes, budgets), `ResourceHandler` (shared loads, deferred destroys), `TextureFile` (PNG round trip, atomic writes), `TransformComponent`, lights, object and render scene bounds, `SceneChangeLog`, and `CubeMap` (each face renders what sampling the cube reads).
  - Rendering, on a real device (the "Real device" suite, `-ts="Real device"`): texel and texture readbacks (when each is ready, what it holds, D3D's depth layout on both APIs, one still waiting when the device shuts down), the `RenderThread` hand-off (`SignalProcess`, `RunWhileIdle`, `Shutdown`, starting again), and two `TextureFile::SaveToPNG` calls into one target in a frame. Without a device: `StateTracker`, `GPUProfiler`, `TexelBuffer` and, on Linux, the shader translation.
  - Utils: `BoundingBox`, `Frustum`, `Ray`, `MemArena`, file and string helpers, `FileNames` (including names that differ only in case), `TypeNames`, `Folders`; on Linux, `Shell::MoveToRecycleBin` (the Trash spec, in a test `XDG_DATA_HOME`); on Windows, `Shell::CheckRecycleBin` (with test registry settings in place of the user's).
- **No running engine.** Tests build their own `GameScene` and `EditorContext`; `main` (`TestMain.cpp`) only does what tests rely on from start-up: `MainThreadDispatcher::Initialize()` and `RZE_Application::RegisterEngineComponents()`. The "Real device" tests make a window and a renderer of their own, with nothing else of the engine. Code that needs the render engine or the active scene (e.g. `CameraComponent::OnAddToScene`, finding objects through `RZE().GetActiveScene()`) can't be tested this way.
- **Asserts fail the test.** In Debug and Development, `Debug::SetAssertFailureHook` turns an engine assert into a failed check in the running test, with the assert's text, instead of a dialog (Windows) or a break into a debugger (Linux), so a run never waits for input. On Windows Debug builds it also catches the debug CRT's own reports.

## VS Code on Linux

`Tools/Linux/VSCode/RZE.code-workspace` (open the workspace, not the repository folder) builds, runs and debugs with
gdb: Ctrl+Shift+B builds Development, and F5 starts the Editor, the Game, the unit tests or SourceAssetBurner (every
source model, or one file it asks for) in Development, Debug or Retail, each building its configuration first. Its
IntelliSense reads `compile_commands.json` at the repository root, which `Tools/Linux/GenerateCompileCommands.py`
writes from the Makefiles (Development's flags unless told otherwise), so it sees the build's own defines and include
paths; the file is gitignored and the build task regenerates it. Setup is in `Tools/Linux/VSCode/README.md`.

## Driving the running Editor

The `run-rze` skill (`.claude/skills/run-rze/`) builds, runs and drives the Editor for automated checks:
`driver.ps1` on Windows, `driver.py` on Linux. Open it with `rz-workflow run`, which waits until no other worktree has an
Editor open, and close it with `rz-workflow stop`
([One Editor at a time](../07-Editor/EditorHarness-And-Drivers.md#one-editor-at-a-time)). Unless told otherwise, it opens
**EditorHarness**, the Editor with a harness beside it that takes input, screenshots and state queries as JSON lines on
stdin, so the real cursor and focus are left alone. On Linux, that session is off-screen, in a KWin of its own, so the
machine stays usable. `rz-workflow run --desktop` opens the plain Editor on the desktop, for real input. Both drivers put
`RZE/Config/imgui.ini` back after a session.

The checks a Windows machine still has to run for changes made on Linux are issues in the Linear **Windows** project,
and `.claude/WindowsChecks.md` says how to run them. See
[EditorHarness-And-Drivers.md](../07-Editor/EditorHarness-And-Drivers.md#windowschecksmd).

## CI

CI is the Jenkins job `RZE` on the build machine. Its pipeline is `.ci/Jenkinsfile`, read from the commit being built
("Pipeline script from SCM"), so a change to CI is a commit like any other. The job itself names only the repository,
the branch and the script path. The steps are `.ci/windows.ps1` and `.ci/linux.sh`: one argument picks the step.

- **Trigger:** it polls `look-what-claude-can-do` on the GitHub remote every minute and builds a new commit when it
  sees one, so it builds only what was pushed, and only that branch. Pull requests and other branches aren't built.
  One build runs at a time; pushes made during a build are built after it.
- **Skipped commits:** polling ignores a commit that only changes `Docs/`, Markdown files or `.claude/`, and one whose
  message has a line `CI: skip` (the trailer, beside `Bump:`; `.claude/workflow/commit.md`, "Skipping the CI build",
  says when). A push builds if any of its commits isn't ignored, and "Build Now" always builds. Both rules are the
  checkout step's `MessageExclusion` and `PathRestriction` in the Jenkinsfile; a change to them takes effect from the
  build after the one that brings it. Polling with them reads the agent's workspace, so while the agent is offline,
  Jenkins queues one build for it. An ignored commit gets no GitHub status, and the badges keep the last build's.
- **Machine:** one Windows agent (label `rze`), running in the signed-in desktop session. The Linux steps run in WSL,
  in the `FedoraLinux-45` distribution as the user `builder`, with a clone of their own checked out at the same
  commit. WSL gets none of the Windows environment unless `WSLENV` names it: the variables every step gets are one
  list in the Jenkinsfile (`stepVariables`), which `runStep` also puts in `WSLENV`: `CI=true`, which tells
  `GenerateSolutions` to leave the clone's git config alone, and `RZE_TEST_DEVICE=required`, so the "Real device"
  unit tests fail rather than skip without a device.
- **Order:** Windows, then Linux. Each platform starts from a clean tree (`git clean -ffdx`) and generates once, then
  runs `debug`, `development` and `retail` one after another, since each compile uses every core.
- **Per configuration:** build, `UnitTests` (its JUnit results are recorded on the build), `SourceAssetBurner`, then
  the smoke test (below). A failing step fails its stage and the build, and the other configurations still run.
- **Time:** a time limit of 2 hours. A build of both platforms takes about 6 minutes.
- **Kept:** the last 50 builds, and the archives of the last 10.

| | Windows | Linux |
|---|---|---|
| Generate | `GenerateSolutions.bat` | `GenerateSolutions.sh` |
| Build | `MSBuild.exe RZE/RZE.sln /m /nodeReuse:false /p:Configuration=<config> /p:Platform=x64`, from the newest Visual Studio (`vswhere`) | `make -C RZE config=<config> -j$(nproc)` |
| Then | `UnitTests.exe`, `SourceAssetBurner.exe`, the smoke test | `UnitTests` and the smoke test under `xvfb-run` (below), `SourceAssetBurner` under gdb (below) |
| Smoke test display | The agent's desktop, on the GPU | `xvfb-run` with `SDL_VIDEO_DRIVER=x11` (1600x900 client). OpenGL 4.6 core from Mesa's D3D12 driver, on the same GPU through WSL |
| Archive | `.zip` without `.lib`/`.exp`/`.map`/`.log`. The `.pdb` files stay in, to debug a crash of that exact build | `.tar.gz` without `.a`/`.log`. The debug information is in the programs |

**A crash in the Linux burn** leaves evidence. `.ci/scripts/burn.py` runs the burner under gdb, because a burn once ended
with a damaged heap that nothing could repeat, and the build machine keeps no core dumps of its own. After a crash, the
build's `results/linux-<config>/burn` holds:
- `gdb.log`, the backtrace with locals, and `core.gz`, the memory dump, with the `SourceAssetBurner` that crashed;
- `burn.log`, what it logged up to the crash, and `system.txt`, the library versions, kernel and CPU;
- `summary.txt`, how many of 20 more burns failed too, and `valgrind.log`, one more burn under valgrind.

The step fails however the later burns go. The evidence goes with the build's archives, which only the last 10 builds
keep: mark the build "Keep this build forever", or download it. The build machine's Fedora needs `gdb` and `valgrind`
(`sudo dnf install gdb valgrind`). Without gdb the burn runs as usual and logs that a crash would leave nothing.

Each platform's configurations that passed go into one archive, `RZE-v<version>-build<build number>-<commit>-<platform>`
(e.g. `RZE-v0.10.2-build10-ced5ffc7-windows.zip`), with the first 8 characters of the commit hash:
`RZE/_build/<config>` for each, `RZE/Assets`, `Config`, `ProjectData` and `logo.png`. The executables read their data
from the source tree, so the archive keeps that layout, `logo.png` included (the splash image and the title bar's logo;
the title bar draws the version only after it). It has no `Engine/Src`, so the title bar shows no
[version status icon](../07-Editor/Editor-Overview.md#the-version-status-icon) there.

**Version:** right after the checkout, the Jenkinsfile runs `Tools/version.py read`, which reads the version from
`RZE/Engine/Src/EngineCore/Version.cpp` by the rule the editor uses (`Version::ParseSource`). It fails the build there,
before anything compiles, if a part is missing or appears twice. The build is named `#<build number> v<version>` in the
job's history, and both packages carry the version. Jenkins builds only pushed commits, and a pushed commit's
`Version.cpp` holds the version that push published (each landing sets it, the pre-push hook checks it), so the name
is the published version. Pushes with no bump share a version: the build number and the commit tell their builds apart.

**On GitHub:** the build sets a commit status per platform, the contexts `Windows` and `Linux`, so the commit list
shows whether each built commit passed. Both go pending after the checkout, and each turns to success or failure when
its platform finishes (described as e.g. `v0.10.2 build 11: passed`). An abort, or the time limit, leaves `error`. The
statuses carry no link, since the Jenkins server isn't public. The README's Windows and Linux badges are shields.io
endpoint badges, read from a public gist (`badgeGist` in the Jenkinsfile, the files `RZE-windows.json` and
`RZE-linux.json`). The Jenkinsfile rewrites a platform's file when that platform finishes (`passing · v0.10.2` or
`failing · v0.10.2`). The gist's cache and shields.io's cache can hold an old badge for a few minutes. The token
is the Jenkins credential `github-rze-status`, a fine-grained token with Commit statuses (this repository) and Gists,
read and write. When a request fails (an expired token, GitHub unreachable), the build logs a warning and its result
stays as it was.

Every build also keeps each configuration's results, `results/<platform>-<config>`: `unittests.xml` and the smoke
test's output.

### Editor smoke test

`.ci/scripts/editor_smoke.py` starts EditorHarness ([EditorHarness-And-Drivers.md](../07-Editor/EditorHarness-And-Drivers.md))
on `Sponza.scene` and talks to it over its JSON protocol. It fails the job if:

- the harness isn't ready, or the scene hasn't loaded, within 120 s;
- the scene open isn't the one asked for, lacks one of its objects (Camera, DirectionalLight, Sponza, Nyra, Nanosuit,
  NeckMechWalker, Tank), or shows unsaved changes;
- fewer than 10 frames follow the load (a hung render thread or main loop);
- the shot fails, or its PNG isn't the client area's size;
- the Editor doesn't exit with code 0 within 120 s of `quit`, which closes it as the close button does;
- in Debug on Windows, a D3D11 object outlives shutdown, or the report saying so never comes. Debug runs with
  `-gfxliveobjects` ([objects alive at shutdown](../06-Platform-And-Infrastructure/Debug-Services-And-Logging.md#objects-alive-at-shutdown)),
  and the run logs `no D3D11 objects outlived shutdown` when it passes. The report's line for each object is left out
  of the warnings below. On Linux the flag only logs that OpenGL has no such report.

Errors and warnings the Editor logs don't fail it: each distinct line is listed once with its count in the build's
log, and written to `issues.json` in Warnings NG's native format. Errors are `ERROR` and warnings `NORMAL`, the
category is the line's source (`AssimpSourceImporter`, or `Editor` when it has none), the module is
`<platform>-<config>`, and the line number is where it first came in `app.log`. A failure is an `ERROR` too. The
Jenkinsfile records every `issues.json` as **Editor smoke test** (Warnings NG, no quality gate, so they never change
the result). Every build keeps the smoke test's output, `app.log` (the Editor's output), `shot.png` (the frame) and
`issues.json`, under `results/<platform>-<config>/smoke`. On the build machine the ten frames come
4-8 s after the start, and the Editor exits within 2 s of `quit`. A heavier scene, or one whose objects change, needs
`--expect` (and maybe `--timeout`) to match.

Run it locally the same way, after a build (it puts `RZE/Config/imgui.ini` back afterwards):

```bash
python3 .ci/scripts/editor_smoke.py --config debug --out /tmp/smoke-out
```

It opens the Editor's window on your desktop. Options: `--scene`, `--expect` (the objects it must have), `--frames`,
`--timeout`, `--exit-timeout`.

## Key files

- `README.md`
- `RZE/GenerateSolutions.bat`, `RZE/GenerateSolutions.sh`, `RZE/BuildGame.bat`, `RZE/BuildGame.sh`
- `Utils/Src/Utils/Platform/Filepath.h/.cpp` (`EDirectoryContext`)
- `.ci/Jenkinsfile`, `.ci/windows.ps1`, `.ci/linux.sh`
- `.ci/scripts/editor_smoke.py`, `Tools/version.py`
- `.claude/skills/run-rze/`, `.claude/WindowsChecks.md`
