# Editor Overview

The Editor ("RZEStudio", `RZE\Editor\`) is the scene-authoring app. It's a Dear ImGui app built on exactly the same `Engine` and `Modules\Rendering` stack as the Game. It has no renderer or scene model of its own: `EditorApp` is just another `RZE_Application` (see [App-Shell-Pattern.md](../02-Architecture/App-Shell-Pattern.md)) that adds panels, an editor camera and some tooling.

Its UI code is organised around an `EditorContext` that panels share, self-registering panels with a separate data step and draw step, commands and events for changing the scene, and undo/redo built on the commands; see [Editor-Framework.md](Editor-Framework.md). The Editor's code is built as the `EditorLib` static library, which the `Editor` executable (just `EditorMain.cpp`) and the unit tests link.

## What you see

```
+---------------------------------------------------------------------------------+
| File Edit View Help      RZEStudio - Assets/Scenes/<scene>.scene       _  []  X |
+---------------------------------------------------------------+-----------------+
| SceneView  (gizmo | snap | grid toolbar)                      | Scene           |
|                                                               |  Camera         |
|      3D viewport: the scene, gizmo, light and camera          |  NeckMech ...   |
|      icons, bounds boxes, marquee                             |                 |
|                                                               +-----------------+
|                                                               | Object          |
|      ground grid                                              | Inspector       |
+---------------------------------------------------------------+-----------------+
| Content Browser   Log      (the bottom dock area, auto-hidden)            [pin] |
+---------------------------------------------------------------------------------+
| Ready  MemArena: 4 KB / 256 MB    16.7 ms ...   (o) [Rendering thumbnails  33%] |
+---------------------------------------------------------------------------------+
```

The layout is an ImGui dockspace, saved in `Config\imgui.ini`; without one, each panel docks where its `PanelDesc::DefaultDock` says. Nothing docks into the scene view itself. The panels along the bottom (Content Browser and Log) are in the **bottom dock area**, which starts auto-hidden: a strip of tabs, where clicking one opens the area over the bottom of the scene view until focus goes elsewhere. Its pin keeps it open instead ([Editor-Framework.md](Editor-Framework.md#the-bottom-dock-area)). Each panel is described in [Editor-Panels.md](Editor-Panels.md), and the inspector in [Object-Inspector-And-Properties.md](Object-Inspector-And-Properties.md); the camera and the build/launch tools are in [Editor-Camera-And-Build-Launch.md](Editor-Camera-And-Build-Launch.md); gizmo snapping and the ground grid are in [Gizmo-Snapping-And-Grid.md](Gizmo-Snapping-And-Grid.md). Every keyboard and mouse shortcut is in [Editor-Shortcuts.md](Editor-Shortcuts.md).

- The **status bar** along the bottom shows the render command arena's use, the frame time, frames a second and idle time, and background tasks, their progress and their history; Edit > **Settings** opens the Settings window, whose Frame Rate page sets vsync, the frame rate caps and how often the UI updates. Both are in [Status-Bar-And-Settings.md](Status-Bar-And-Settings.md).
- Scenes and meshes are picked in a **file browser** of thumbnails, which the editor renders in the background, and the **Content Browser** panel shows the project's files the same way, with meshes that can be dragged into the scene: [Thumbnails-And-File-Browser.md](Thumbnails-And-File-Browser.md).

## Launching

`Editor\Src\EditorMain.cpp` sets `Filepath::SetDirectoryContext(EDirectoryContext::Source)`, constructs `Editor::EditorApp`, and calls `Run()`. The Source context means paths resolve against the **source tree** (`RZE\Assets\...`), so shader and asset edits show up on the next launch with no copy step. The Game does the same, so it sees saved scenes straight away.

While it starts, the Editor shows a splash screen with the logo and what start-up is doing, then a progress bar while the start scene loads. Its window appears once the scene has loaded and the first frames are drawn, so it opens ready to use rather than behind a loading dialog ([Engine-Startup-And-Frame-Loop.md](../02-Architecture/Engine-Startup-And-Frame-Loop.md#startup-sequence)).

| Argument | Effect |
|---|---|
| `-scene <file>` | Opens `Assets/Scenes/<file>` (e.g. `-scene Sponza.scene`). Without it, the Editor opens `Assets/Scenes/RenderTest.scene`. |
| `-launchMonitor <n>` | Opens the window on monitor *n*, overriding the config's launch monitor. Handled by the engine, so the Game accepts it too. Does nothing on Wayland, where the compositor places windows; there, `driver.py launch --output` picks the monitor ([EditorHarness-And-Drivers.md](EditorHarness-And-Drivers.md#picking-the-monitor---output-linux)). |
| `-console` | Opens a console showing the log (stdout and stderr). Handled by the engine, so the Game accepts it too. |
| `-gfxvalidation [0]` | Turns the graphics API's validation on, or off with `0` (on by default in Debug only; never in Retail). Handled by the engine, so the Game accepts it too. See [Debug-Services-And-Logging.md](../06-Platform-And-Infrastructure/Debug-Services-And-Logging.md#graphics-validation). |
| `-gfxliveobjects` | Logs the D3D11 objects still alive at shutdown, and a count; turns validation on. Does nothing on OpenGL or in Retail. Handled by the engine, so the Game accepts it too. See [Debug-Services-And-Logging.md](../06-Platform-And-Infrastructure/Debug-Services-And-Logging.md#objects-alive-at-shutdown). |

`Editor\_project\Editor.args.json` holds presets for these in Visual Studio.

On Windows the Editor is built as a windowed app, like the Game, with `main` kept as its entry point (`/ENTRY:mainCRTStartup`), so it has no console unless `-console` asks for one. As a console app it opened unfocused: Windows Terminal hosted its console, and that window came up after the Editor's and took the foreground. Linux has no console/windowed split (`ConfigureAsWindowedApp` does nothing there): the log goes to the terminal it was started from, if any, and `-console` changes nothing. See [Debug-Services-And-Logging.md](../06-Platform-And-Infrastructure/Debug-Services-And-Logging.md#the-console).

## How the Editor fits together

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    App["EditorApp"] --> Ctx["EditorContext<br/>selection, settings, services"]
    App --> RT["Offscreen render target"]
    Ctx --> Panels["Panels: Object Browser,<br/>SceneView,<br/>Object Inspector, Log, ..."]
    Ctx --> Doc["SceneDocument<br/>load, save"]
    Doc --> Cam["'EditorCam' GameObject<br/>+ EditorCameraComponent"]
    Cam -->|"fills the main view's camera"| RE["RenderEngine"]
    RT -->|"main view's Target"| RE
    RE -->|"finished image"| RT
    RT -->|"ImGui::Image"| Panels
    Panels -->|"commands"| Scene["Active GameScene"]
```

- **Offscreen viewport.** `CreateRenderTarget()` makes a `RenderTargetTexture` the size of the window and sets it as the main view's `Target`. The scene renders into it, and `SceneViewPanel` shows it with `ImGui::Image`, cropping the UVs to the panel's size. The Editor never draws the scene straight to the back buffer; ImGui owns the back buffer.
- **Render stages.** On top of the engine's stages, the Editor adds `ImGuiRenderStage(withEditor = true)`. The `PickRenderStage` that click selection uses is part of the engine and idle unless the Editor asks for a pick. See [Render-Stages.md](../04-Rendering/Render-Stages.md).
- **Editor camera.** After each load, `SceneDocument::CreateEditorCamera()` adds an `"EditorCam"` object at `(-4, 10, 4)`, aimed at the scene's centre, and hands it to the context (`EditorContext::GetEditorCamera`). It's excluded from saves (`SetIncludeInSave(false)`), hidden from the Object Browser and never copied. It drives the viewport: the scene's main camera is told not to (`GameScene::SetMainCameraDrivesView(false)`), though its exposure still applies.
- **Input.** `ProcessInput()` forwards mouse and keyboard to ImGui (`ImGuiInput::SubmitInput`, including the wheel and text input) and returns whether the scene view is hovered (`SceneViewportState::IsHovered`). Engine input actions, including the camera controls, only fire while it is, so typing in a panel doesn't fly the camera.
- **Window title.** `RZEStudio - <scene file>`, with a `*` while the scene has unsaved changes, or `RZEStudio - Untitled` for a new scene. `EditorApp` keeps it up to date from the scene document's events. Undoing back to the last save clears the `*`. It's drawn in the [menu bar](#menu-bar), which is the window's title bar, and shown on the taskbar.
- **Unsaved changes.** New, Load, Exit and closing the window ask Save / Don't Save / Cancel first while there are unsaved changes ([Editor-Framework.md](Editor-Framework.md#the-unsaved-changes-prompt)).

## Loading a scene

Scene loading is **asynchronous**, so the Editor stays responsive and shows progress while big scenes like Sponza stream in.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
sequenceDiagram
    participant User
    participant App as SceneDocument
    participant Op as SceneLoadOperation
    participant Modal as AsyncOperationModal
    User->>App: File > Load Scene..., picked in the file browser<br/>(or -scene at start-up)
    App->>App: ResetSceneState - selection, camera,<br/>pending commands, undo history, panels
    App->>Op: start (via AsyncOperationManager)
    Op->>Op: 1. Parsing (worker thread)<br/>read the file, list needed resources
    Op->>Op: 2. LoadingResources (workers + main, time-sliced)
    Op->>Op: 3. Instantiating (main, time-sliced)<br/>create game objects in file order
    Modal-->>User: progress dialog while blocking operations run
    Op-->>App: completed
    App->>App: create the editor camera last,<br/>which drives the viewport
    App->>App: mark unmodified, publish SceneLoadedEvent<br/>(the window title follows)
```

- Only one load runs at a time; the File menu disables New/Load while one is in progress.
- If loading fails, the partial scene is unloaded, the error is logged, and the next Save prompts for a path rather than overwriting the file.
- Scene files are format version 2 (objects keyed by GUID); older files are converted as they load. See [Scene-And-GameObject-Model.md](../03-SceneAndGameObjects/Scene-And-GameObject-Model.md#scene-files).
- `AsyncOperationModal` (`UI\Modals\`) is a generic progress dialog. It watches `AsyncOperationManager` and appears for the oldest operation flagged `Blocking`. Background work, such as thumbnails, shows in the status bar instead and never blocks.
- Once a scene has loaded, its thumbnail is rendered in the background if it's missing or older than the file ([Thumbnails-And-File-Browser.md](Thumbnails-And-File-Browser.md)).

## Menu bar

| Menu | Items |
|---|---|
| File | New Scene..., Load Scene... (the file browser, on `Assets\Scenes`), Save Scene (Ctrl+S; the file browser in Save mode if the scene is new), Build Game..., Launch Game... (builds, then starts the Game in the open scene), Exit. New, Load, Launch Game and Exit ask about unsaved changes first. |
| Edit | Undo "<step>" (Ctrl+Z), Redo "<step>" (Ctrl+Y), Copy (Ctrl+C), Paste (Ctrl+V), Duplicate (Ctrl+D), then the panels registered under Edit: Settings |
| View | Windows: Log, Object Inspector, Resource Monitor, Scene (built from each panel's `MenuPath`, checked while open) |
| Help | ImGui Demo |

`MainMenuBar` (`UI\MainMenuBar.h/.cpp`) draws the menus and handles the Edit shortcuts. File items call `SceneDocument` and `GameBuilder`, through `UnsavedChangesPrompt` where changes could be lost; New, Load and Launch Game are disabled while a load runs, Build and Launch while a build does. Undo and Redo name the step they'd undo ("Undo Delete GameObject") and are greyed out when there's nothing to undo or redo.

### The title bar

The menu bar is also the window's title bar: `EditorApp` turns off the OS's (`Window::SetCustomTitleBar`, [Windowing.md](../06-Platform-And-Infrastructure/Windowing.md#custom-title-bar)) before maximizing. On Windows a subclass of the window answers the OS's hit tests; on Linux the window is borderless and SDL's hit test asks the same `TitleBarLayout`. From left to right it has the logo, the version (dimmed, `Version::GetDisplayString()`), its [status icon](#the-version-status-icon), a divider, the menus, the window's title centred in the space left, and minimize, maximize (restore while maximized) and close buttons, the size of Windows' own. It's 40 px tall at 96 DPI, taller than the OS's title bar (31), to give the logo room, and never shorter than the OS's.

- **Moving and sizing.** Dragging the bar's free space moves the window, double-clicking it maximizes, and its top edge resizes, as with a normal title bar. Hovering the maximize button shows Windows 11's Snap Layouts. On Linux the other edges resize from a band just inside the window, and on Wayland double-clicking the bar does nothing ([known issue 36](../10-KnownIssues/Architectural-Notes-And-TODOs.md#36-wayland-limits-the-custom-title-bar-and-the-window)). While a menu is open the whole bar takes clicks, so a click on it closes the menu rather than moving the window.
- **`Editor::TitleBar`** (`UI\TitleBar.h/.cpp`), which `MainMenuBar` owns and calls first and last in the bar, draws the logo, the version, its status icon, the divider, the title and the buttons. It collects where the menus and buttons are as they're drawn and gives the window that `TitleBarLayout` at the end of the bar. The title and the button glyphs dim while the window isn't focused.
- **The logo** is `RZE\logo.png`: the gizmo hexagon, "RZE" and a divider. It's authored at twice the 24 px it's drawn at (ImGui only samples a texture's top mip). The bar draws only its letters part (the first 108 of its 127 pixel columns), then the version, then its own divider (`EditorUI::AddVerticalDivider`) at the size and colour of the image's, so the version can sit between them. The divider has the image's gap either side, and the menus start past it. The splash screen still shows the whole image. Its source is `RZE\Assets\Editor\logo.svg`, which says how to render it again.
- **Menu highlights.** A menu's header is hovered anywhere up and down the bar. `MainMenuBar` draws its highlight in place of ImGui's, inset from the bar a little, with [rounded corners](Editor-Framework.md#rounded-corners) and a dark grey edge.

The Game keeps the OS's title bar.

### The version status icon

A small icon right of the version says whether this build is the newest. Each has a tooltip, and a click checks again.

- **Up to date:** a white check on a green circle.
- **Update available:** a white up arrow on an orange circle. The branch's upstream has a newer `Version.cpp` than the
  running build, or this checkout has one on disk that hasn't been rebuilt yet. The tooltip says which.
- **Couldn't check:** a yellow triangle with a dark "!". The tooltip says why: no git, offline, a timeout, no upstream
  (every lane branch) or a detached HEAD. A newer local version is still mentioned.
- **Checking:** a spinner, at startup and after a click.
- **Nothing to check against:** no icon, no tooltip, nothing to click, as before the first check. A build with no
  source tree beside it (no `Engine\Src\EngineCore\Version.cpp`, as in CI's archives) has nothing to compare, and
  nothing failed.

`Editor::VersionCheck` (`Services\VersionCheck.h/.cpp`, owned by `EditorContext`) holds the status and draws nothing.
`EditorApp` starts it once the editor is up. It runs as a background task (`EAsyncOperationFlags::Background`), so it
shows in the status bar and Task History. It asks `Editor::VersionSource` (`Services\VersionSource.h/.cpp`), the one
place that knows the source is git, so a later source only replaces that file:

- `for-each-ref` finds the checked-out branch and its upstream, `ls-remote` gets the upstream's commit, a fetch by hash
  gets it if it isn't here (`--no-write-fetch-head --refmap=`), and `show` reads its `Version.cpp`.
  `Version::ParseSource` reads the numbers by the rule `.github/scripts/read_version.py` uses.
- Nothing is written to the repository: no refs and no `FETCH_HEAD`, so a git tool's ahead/behind doesn't change.
- Every call runs through `Process::Run` with a 15 s timeout and nothing that could prompt: no terminal, the askpass
  variables and `core.askPass` emptied, `GCM_INTERACTIVE=never`. Closing the editor stops a running call at once.
- The local version is read from `Engine\Src\EngineCore\Version.cpp` in the source tree the editor runs from. When
  that file isn't there, `Query` sets `VersionReport::bUnavailable` and runs no git.

`GetVersionStatus(const VersionReport&)` (`VersionCheck.h`) turns what the source found into the status, in this
order: `bUnavailable` → `Unavailable`, a `FailureReason` → `CheckFailed`, a newer upstream or local version →
`UpdateAvailable`, else `UpToDate`. `UnitTests\Src\Editor\VersionCheckTests.cpp` tests it.

## Edit: copy, paste and duplicate

Copy, paste and duplicate work on the selected GameObjects, with their components and children. Copies are taken **in memory**, not through the scene file format, so they include unsaved changes.

- **Copy** (`GameObjectClipboard::Copy`) takes a `GameObjectSnapshot` of each selected object, as it is at that moment, into the editor's own clipboard (not the system clipboard). Editing the original afterwards doesn't change what's pasted, and the clipboard survives loading another scene. An object whose ancestor is also selected is copied with that ancestor, and the editor camera is left out. It also records the copied objects' **width**: their combined world bounds along X, children included.
- **Paste** pushes a `PasteGameObjectsCommand`, which creates new objects from the snapshots and selects the top-level ones. Undo removes them again.
- **Duplicate** snapshots the selection straight into a paste, leaving the clipboard alone, and selects the copies.
- The shortcuts are routed globally, but a focused text field keeps its own Ctrl+C/V.

What a snapshot holds (`Services\GameObjectSnapshot`):

| | |
|---|---|
| **Components** | Which components the object has, and the value of every property with a setter, read through the [property descriptors](Object-Inspector-And-Properties.md). `ReadOnly` properties are copied; computed ones (no setter) aren't needed, since they follow from the rest. `Exclusive` properties aren't copied (a pasted camera is never the main one), and neither are `EditorOnly` view settings (bounds toggles). |
| **The object itself** | Its name and `IncludeInSave` (an object that isn't saved copies as one that isn't either), its parent's GUID, and its children in order. Each of the object's own fields is handled one by one, so a new `GameObject` field or `GameObjectStateFlags` flag needs a decision in `GameObjectSnapshot`. |

What a paste does to the copies:

| | |
|---|---|
| **Identity** | Each pasted object is new, with a new GUID. Copied children are created under their pasted parents in their original order, and a copied child whose original parent is still in the scene is pasted under that parent. |
| **Names** | Numbered so copies are easy to tell apart: "Tank" pastes as "Tank (1)", a copy of "Tank (1)" as "Tank (2)". Purely cosmetic; names don't have to be unique. |
| **Position** | The top-level copies move along world **+X** by the copied width **plus the snap size** (`EditorSettings`), so they sit beside the originals with a gap. Each further paste of the same clipboard goes one more step; Copy starts the count again. Duplicate always moves one step, and since the copies end up selected, duplicating again steps on from them. Objects with no mesh have no width, so they step by the snap size. |
| **Parents** | The offset is converted into each copy's parent space (the inverse of the parent's world matrix, applied as a direction, so only its rotation and scale count), so it's a world-space step whatever the parent. |

## Editor vs Game: where the picture goes

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    subgraph Editor
        direction TB
        E_RE["RenderEngine<br/>main view"] --> E_RTT["Offscreen target"]
        E_RTT --> E_Panel["SceneView panel<br/>(ImGui::Image)"]
        E_Panel --> E_BB["Back buffer<br/>(ImGui draws the whole UI)"]
    end
    subgraph Game
        direction TB
        G_RE["RenderEngine<br/>main view"] --> G_RTT["Offscreen target"]
        G_RTT --> G_Final["FinalRenderTargetStage"]
        G_Final --> G_BB["Back buffer"]
    end
```

## Key files

- `Editor\Src\EditorMain.cpp`, `Editor\Src\EditorApp.h/.cpp`
- `Editor\Src\UI\Framework\`, `Editor\Src\Commands\`, `Editor\Src\Services\` — see [Editor-Framework.md](Editor-Framework.md)
- `Editor\Src\UI\MainMenuBar.h/.cpp`, `TitleBar.h/.cpp`, `RZE\logo.png` (source: `RZE\Assets\Editor\logo.svg`)
- `Editor\Src\Services\VersionCheck.h/.cpp`, `VersionSource.h/.cpp` — the version status icon's check
- `Editor\Src\Services\GameObjectClipboard.h/.cpp`, `GameObjectSnapshot.h/.cpp`, `Editor\Src\Commands\SceneCommands.cpp` (`PasteGameObjectsCommand`)
- `Editor\Src\UI\Panels\` — see [Editor-Panels.md](Editor-Panels.md)
- `Editor\Src\UI\Modals\AsyncOperationModal.h/.cpp`, `UnsavedChangesPrompt.h/.cpp`, `FileBrowserModal.h/.cpp`
- `Editor\Src\UI\StatusBar.h/.cpp`, `TaskTracker.h/.cpp` — see [Status-Bar-And-Settings.md](Status-Bar-And-Settings.md)
- `Editor\Src\UI\BottomDockArea.h/.cpp` — see [Editor-Framework.md](Editor-Framework.md#the-bottom-dock-area)
- `Editor\Src\Game\World\GameObjectComponents\EditorCameraComponent.h/.cpp` — see [Editor-Camera-And-Build-Launch.md](Editor-Camera-And-Build-Launch.md)
- `Engine\Src\Game\SceneLoadOperation.h/.cpp`
