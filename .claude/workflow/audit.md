# Audit: RZE

Read by the `audit` skill (`.claude/skills/audit/SKILL.md`), which holds the method. Per repository, never synced. It points at the rules instead of copying them.

## Principles

Where they're written. Read them before the Architecture pass:

1. `CLAUDE.md`, in full. "Both platforms must build", "Code conventions" and "Repository" are the main source.
2. `Docs/Generated/Engine/02-Architecture/`: always the module graph. The app shell, start-up and the frame loop, and world conventions (units, axes) when the code touches them.
3. The page in `Docs/Generated/Engine` for the system being audited (`index.md` lists them).
4. The issue's Decisions in Linear, and its parent's, for a change made under an issue.

If two of these disagree, that's a contradiction to report, not a ranking to apply.

**Docs follow later.** `Docs/Generated/Engine` is updated after an issue lands, so a page that a change makes out of date isn't a defect in it. List those pages in one line, for the docs question. A page that was already wrong goes under "Already there".

## Layers

`Docs/Generated/Engine/02-Architecture/Module-Dependency-Graph.md` has the graph. In short: Utils and Externals depend on nothing of RZE's, Rendering on those two, Engine on all three, and the Editor, Game and tools on Engine. The build doesn't catch every upward include, so check each new `#include` against it.

## Security

A light pass: RZE runs on the user's own machine and opens no network connections. Two places to check:

- **Files made elsewhere:** scenes, `.meshasset` and material files, textures. Is a count or size read from one checked against the file's real size, before it's used to allocate or index memory? A check that only an assert makes is gone in Retail.
- **Programs it starts:** the process and shell calls in `Utils/Platform`. Can a file's name or contents choose the program, or become part of a shell command?

## Formatting

There's no formatter, so these come from the code. Where a file differs, follow the file.

- Tabs, LF line endings, lines up to about 120 columns with a tab as 4, braces on their own line, and braces around single statements.
- Types, functions and namespaces are `PascalCase`; locals and parameters `camelCase`. Prefixes: `m_` members, `s_` statics, `k_` constants, `E` enums, `I` interfaces. Booleans read as a question (`isRunning`, `hasFinished`).
- `U32`, `U8` and the rest from `Utils/PrimitiveDefs.h`.
- A .cpp includes its own header first. Then come groups, separated by blank lines: Engine, Utils, third party, standard.
- Classes repeat `public:` and `private:` to separate types, constructors, functions and data.

Linux builds Debug, Development and Retail with clang. MSVC runs only on Windows, so look for what only it rejects. In Retail, look for a variable that only an assert reads.

## Hot paths

Per frame or more often, so performance matters here:

- the main loop: `RZE_Engine::RunFrame`, and the `Update`, `UpdateUI` and `AsyncOperationManager::Tick` it leads to
- recording: `RenderEngine::Render` and the render stages, per view and per draw
- the render thread: `RenderThread::ProcessCommands`, per command
- worker jobs in a scene load: per texture, mesh and vertex

Start-up, shutdown, opening a menu, and saving run once. They matter only if a person notices the wait.

Budgets: a frame is 4.2 ms at 240 Hz and 16.7 ms at 60. Async work gets 8 ms and 16 MB of uploads a frame (`AsyncOperationManager`). Sizes: `Sponza.scene` is a typical scene, and `RenderPerfTest.scene` stresses probes and shadows.

How to run an A/B is in `CLAUDE.md`, "Performance". More memory for a feature that needs it is acceptable for now: report the number, and don't propose work only to win a little back.

## Known exceptions

- `CLAUDE.md` names its own, beside each rule. They aren't findings.
- `Docs/Generated/Engine/10-KnownIssues/Architectural-Notes-And-TODOs.md` lists known problems. Search it, and Linear (the `linear` skill), before reporting something as new. Closed issues count too: one may say why the code is as it is. An entry there that's no longer true is a contradiction.
