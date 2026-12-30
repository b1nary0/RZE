# RZE

C++17 engine with a Dear ImGui editor (RZEStudio): DX11 on Windows, OpenGL on Linux. Building, running, testing and
driving the editor are covered by the `run-rze` skill (`.claude/skills/run-rze/`).

## Both platforms must build

- Every change must keep **Windows and Linux** building and their unit tests passing. CI (the Jenkins job `RZE` on
  the build machine) builds and tests both, but only pushed commits on `look-what-claude-can-do`. If you can only build
  one platform on the machine you're on, say so and name what the other needs checked.
- Warnings are errors on both: MSVC, and clang with `-Wall -Werror` on Linux.
- Asserts (`AssertExpr`, `AssertMsg`, ...) run in Debug and Development and compile to nothing in Retail
  (`RZE_ASSERTS_ENABLED`, `Utils/DebugUtils/DebugConfig.h`), so a variable only an assert reads is unused in Retail,
  which clang rejects. Put the whole check inside the assert (e.g. `std::all_of` with a lambda)
  instead of marking it.
- To read the locals of an optimized function in Development, put `RZE_DISABLE_OPTIMIZATION` and
  `RZE_ENABLE_OPTIMIZATION` (`Utils/DebugUtils/Debug.h`) around its definition in the .cpp. Never commit them: Retail
  fails to compile while one is in.
- **Never write `[[maybe_unused]]` on a range-for variable** (`for ([[maybe_unused]] const T& x : xs)`): MSVC 14.51
  crashes on it with C1001.
- File names: Windows ignores case and Linux doesn't. Name files in code and data exactly as they are on disk. To accept
  names written on Windows, use `FileNames::FindIgnoringCase` / `IsTaken`.
- **Paths written into files** (scenes, assets, configs) use `Filepath::GetSerializedPath()`, always `\`, so a file is
  the same whichever platform wrote it. Read a stored path through `Filepath`, never `std::filesystem::path` on the raw
  string: on Linux that doesn't split on `\` (`stem()` returns the whole path).
- **Paths on Windows are in the system's code page** when they're in a `std::string`. Convert one with
  `std::filesystem::path(x).wstring()`, not `StringToWString`, which reads UTF-8.
- **Linux code assumes no particular desktop or distribution.** Follow the freedesktop.org specs or POSIX directly,
  rather than calling tools only some systems have (`gio`, KDE's or GNOME's). If one can't be avoided, carry on without
  it and log that. The `run-rze` driver is exempt.
- **Per-platform files end in the platform's name:** `Windows/ShellWindows.cpp`, `Linux/ShellLinux.cpp`. The shared
  header has no suffix. Graphics backends keep their prefix (`DX11Device`, `GLDevice`). `WideStrings` stays as it is.

## Code conventions

- **No function bodies in headers**, except simple returns (getters) and trivial setters. Constructors with work,
  loops, forwarding with logic and helpers go in a .cpp, and so do "header-only for testability" modules: unit tests
  link Engine.lib, so testable logic can live in an Engine .cpp.
  Exception: `Utils/StringUtils.h` keeps its one-expression helpers (case-insensitive compares, `ToLower`/`ToUpper`)
  and its template in the header, as candidates for inlining into the per-item loops that call them. Everything longer
  in it goes in `StringUtils.cpp`.
  Exception: the math types in `Utils/Math` (`Vector3D`, `Vector4D`, `Plane`, `BoundingBox`, `Matrix4x4`,
  `VectorUtils`) define their one-statement functions (getters, setters, constructors, one-expression operators) as
  `inline` after the class, since no build uses LTO and the per-draw loops call them. Loops, asserts and anything
  needing a heavier include stay in the .cpp.
- **Sink parameters:** never take a parameter by value and `std::move` it. Handed-over containers, handles and
  move-only types are `T&&`. A `std::shared_ptr` or a string the caller keeps is `const T&` and copied.
- **No `auto` for plain types** such as an index or a value a helper returns: write the type out. If it's long, alias it
  next to what produces it (e.g. `LogChannelIndex`). Iterator and lambda types, and `auto&` in range-for, are fine.
- **Avoid `friend`.** Find an ownership-based design first: the class that owns the data does the work, it exposes a
  narrow resolved view, or the data is split so the reader owns what it reads. If `friend` still seems right, ask
  first and explain why the alternatives don't fit. Existing uses aren't a precedent.
- **Transient state on demand:** state that only exists during an operation (a rename, a prompt, a pick in flight)
  goes in one struct behind `std::unique_ptr`, created when it starts and reset when it ends. Define the struct in
  the .cpp, which moves the owner's destructor there too. Use `std::optional` only for about pointer-sized data.
- **Constructors only set up their own object.** Calls to other systems go in whoever creates it, or in a start step.
- **No `std::vector<std::unique_ptr<T>>` just to keep addresses stable.** Store the items contiguously and promise less
  ("valid until the next call"), or hand out an index. Polymorphic types are fine. Existing uses aren't a precedent.
- **Put code where it belongs**, not next to its first caller. Ask what it depends on and who else could use it: pure
  maths in `Utils/Math`, asset-kind knowledge in `AssetPaths`, platform calls in `Utils/Platform`, editor-only
  behaviour in the Editor. Take the lowest module whose *subject* it is, not the lowest it compiles in (`CubeMap`
  encodes D3D's cube layout, so it's in `Engine/Graphics`). Search for an existing home first. Before writing a helper
  on a math type, read that type's header. Say where new code goes and why when proposing it.
- **Shared systems stay generic.** The async layer serves the editor and games alike, so callers state what kind of
  work they have, and the system doesn't guess.
- **Automation support stays beside the engine**, in its own project, using hooks that already exist. If one is missing,
  propose the smallest general one.
- **glm only in `Utils/Src/Utils/Math`.** Nothing else uses `glm::`, includes `GLM/` or calls
  `GetInternalVec/Mat/Quat()`. If something is missing, add it to the math classes, then call that. For float-pointer
  APIs (ImGui, ImGuizmo) use `GetValuePtr()`. The math classes only get strictly mathematical helpers.
- **Only components implement `DescribeProperties`.** Nested types they show (e.g. `MaterialSlot`) are described by the
  owning component. `MaterialInstance::DescribeProperties` and `Texture2D::DescribeProperties` are existing violations,
  to be removed once the property API enforces this. Reuse them meanwhile, but add no new ones.
- **Shader buffer layouts:** layouts shared between render stages, or for a general concept like lighting, go in
  `Engine/Src/Graphics/GraphicsLayouts.h` (`namespace GraphicsLayouts`). A layout tied to one stage's behaviour stays
  nested in that stage. Don't change the Rendering module for this without asking.
- **Logic classes draw no UI.** The panel draws its controls and each settings page its options, through narrow
  accessors. They can share data and formatting, but not drawing functions.
- **Editor UI corners are rounded** with `EditorStyle::k_cornerRounding` (`UI/Framework/EditorStyle.h`):
  - use `EditorUI::TreeNode`, not `ImGui::TreeNodeEx`, which draws its highlight square;
  - hand-drawn highlights pass `k_cornerRounding` themselves;
  - after an ImGui upgrade, check tree-node highlights (`EditorUI::TreeNode` uses ImGui internals) in the Object
    Browser, the Content Browser tree, inspector arrays and Task History.
- **Plain names:** `Clear`, `Reset`, `Discard` or `Remove`, not `Forget`.
- **Comments read straight through:** short sentences, one thought each, with no clause wedged between commas.

## Repository

- **Generated projects aren't committed.** Sharpmake writes the `.sln`/`.vcxproj` (`GenerateSolutions.bat`) and the
  Makefiles (`GenerateSolutions.sh`). Only `.sharpmake.cs` changes are committed. Rerun the generator after adding or
  removing a source file.
- **Upgrading a vendored library:** put a zip of the new binaries in `Files/`, named like the old one (e.g.
  `assimp-<ver>-win64-<toolset>-binaries.zip`), and delete the old zip.
- **Specs in `Docs/Plans/` aren't committed** (gitignored). Write them there and leave them out of commits. The pages
  in `Docs/Generated/Engine` are committed; their diagram rules are in `Docs/Generated/Engine/CLAUDE.md`.
- **The version** (MAJOR.MINOR.PATCH, one for the whole repository) is in `RZE/Engine/Src/EngineCore/Version.cpp`.
  Numbers move once per push: each commit that changes shipped behaviour carries the user's call (`Bump: minor` or
  `Bump: patch`), and each landing (`rz-workflow lane land`) sets the version the next push will publish
  (the upstream's, bumped by the largest unpushed call). A pre-push hook checks it, and a merge driver keeps the higher
  version when a rebase meets two changes to it (GenerateSolutions turns both on).
  The rule is in the `commit` skill, and RZE's differences are in `.claude/workflow/commit.md` ("The version"). Git
  tags only for milestones the user names.
- **Logs:** every Editor/Game run writes `RZE/Logs/RZELOG_<dd-mm-yyyy>_<hh-mm-ss>.txt`. For temporary instrumentation,
  use `RZE_LOG_ARGS` and read the newest file. Don't add ad-hoc file logging.
- **`RZE/Config/imgui.ini` is the local Editor layout**: untracked, and without it the Editor builds the default
  layout. Every editor run rewrites it, and it often holds a layout the user means to keep. Back it up before a test
  launch and restore from that backup. `RZE/Editor/_project/Editor.args.json` also holds uncommitted edits.

## Git

- **Never `git stash`** (push, pop or apply). Old stashes in this repo are kept on purpose. A no-op push followed by a
  pop once applied one of them. To set work aside, copy the files somewhere temporary.
- **Scope checkouts and restores to exact files.** Never `git checkout <rev> -- <dir>`: it overwrites uncommitted files
  inside it (imgui.ini, Editor.args.json). Run `git status --short` before any checkout or restore.
- After restoring a file by copying a backup over it, update its timestamp (`touch`) before building. The copy keeps
  the old mtime, so an incremental build skips it and the binary keeps the temporary code.
- Stage only the files a commit is about. Never stage `imgui.ini`, `Editor.args.json` or `Docs/Plans/`.

## Working together

- **Issues run as lanes by default**: one worktree, tab and session per Linear issue (the `lanes` skill). The workflow
  skills (`work-issue`, `lanes`, `work-graph`, `linear`, `verify`, `commit`, `audit`, `coordinate`) come from the shared `rz` plugin; RZE's own
  settings, Linear conventions and lane rules are in `.claude/workflow/`. If the plugin's skills (`/rz:setup`,
  `/rz:linear`) aren't available, tell the user, and offer the steps in `.claude/workflow/SETUP.md`.
- **One item at a time** in each session or lane. After each item: build, verify, and report results (with numbers when relevant). Then give
  that item's commit subject and description, ending with the Co-Authored-By line, and wait. **Never commit without
  being told to.** "commit" or "committed" in reply means make the commit yourself, then check `git log -1`. In its
  own worktree (a lane, or a coordinator's small issue) that commit stays on its branch: only **"land"** rebases and
  fast-forwards it onto the base (the `commit` skill). Once it's committed (in a worktree: landed), ask to
  start the next item, with that item's plan in implementation order in the same message.
- **Questions are prompts with options**, the recommended one first, and always one to say or hear more. Each makes
  sense on its own.
- **Mark what changed** when revising a plan the user has seen: a changelog at the top, a tag on each changed passage,
  and removed text struck through.
- **Docs:** after each finished task, ask whether to update `Docs/Generated/Engine`, naming the pages likely affected.
  In a multi-task plan, don't ask per task: do all the docs when the last implementation task is committed.
- **Push back** on an idea (the user's or your own earlier one) when there's a decision-relevant case against it: no
  consumer yet, cost out of proportion, a hidden constraint, a simpler option. Back it with numbers or code
  references, give a recommendation, and let the user decide. Say nothing when nothing would change the decision. Ask
  about the engine's intended use when it decides between options.
- **The user's suggestions aren't true because the user made them.** Verify each one against the code or a source,
  every time, before accepting it. Accept it only if it holds up. If it doesn't, or only partly does, say so plainly,
  with the evidence and what you'd do instead. Disagree on substance, not by reflex: when it holds up, say so and why.
- **Performance:** after perf-relevant work, ask whether to A/B test and what; don't run it unasked. Use
  `Sponza.scene` (`RenderPerfTest.scene` for probe and shadow performance). A = the commit before, built in a separate
  worktree with the `-perfcapture <file> -perfwarmup <s> -perfduration <s>` flags. Alternate A and B runs, several per
  side, in the same build configuration and `imgui.ini` layout, on the desktop: never in a nested session
  (`driver.py --nested`), so the numbers are full speed. The same goes for any baseline an A/B is later compared
  against. Report tables with a % delta column (mean, median, p95,
  p99, spread), and say plainly when a difference is within noise. A whole A/B takes at most about 10 minutes. A small
  rise in memory for a needed feature is fine for now, but report it.
