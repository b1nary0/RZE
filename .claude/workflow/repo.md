# RZE: how work is split

Read with `config.json`, which holds the values commands use. What every lane is told is in `lane.md`.

## Landing

A lane lands on the branch the main checkout is on when the lane starts (`{{BASE}}` in the lane prompt): the current
effort branch (for example `look-what-claude-can-do-batch-refactor`), not necessarily `master`.

The main checkout usually holds files the user keeps uncommitted (`RZE/Config/imgui.ini`, `Editor.args.json`, scene
edits such as `Sponza.scene`, `.vscode/`). They don't block a fast-forward unless a lane's commit touches the same
file; never stage, stash or restore them.

## Small issues

Small means a few files, no new module, no change to the architecture, and about one short sitting. Its lighter verification
is in `verify.md`. Each small issue still gets its own bump call, its own commit and its
own `version.py sync` at landing (`linear.md`, "The version").

## Overlap hints for planning

Issues that edit these overlap and must rebase carefully:
- the Rendering module and its stages, `GraphicsLayouts.h`, the shaders of one stage
- `EditorStyle` and the editor framework (`UI/Framework`), the same editor panel
- Sharpmake files (`*.sharpmake.cs`): any lane that adds or removes a source file reruns `rz-workflow do generate`
- `Docs/Generated/Engine` pages

Builds are heavy: each lane's worktree has its own `_build`, and parallel builds share the CPU. Keep N low (2–3)
unless the user says otherwise.
