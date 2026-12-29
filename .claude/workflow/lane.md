<!-- What RZE adds to the shared lane prompt (the `lanes` skill). To see the result:
rz-workflow lane start RZE-1 --dir . --dry-run -->

## About

RZE is a C++17 engine with a Dear ImGui editor, RZEStudio: DX11 on Windows, OpenGL on Linux. The main checkout holds files the user keeps uncommitted (imgui.ini, Editor.args.json, scene edits).

## Setting up the worktree

Generated projects and ProjectData are gitignored, so a new worktree has neither. `rz-workflow setup` generates, builds Development and burns the assets. After that, `rz-workflow build` builds.

Generate again (`rz-workflow do generate`) after adding or removing a source file. Other lanes build at the same time, so builds are slower than usual.

Every UnitTests run goes through the runner, including targeted runs while building (name the test cases, as doctest's -tc), so your tab shows the count: `rz-workflow test --runs 1 [-v] ["<test case>" ...]`. Never start UnitTests directly.

Specs in Docs/Plans/ are gitignored, so your worktree doesn't have them: read them from {{MAIN}}/Docs/Plans/. Write a new spec there only if the user asks, and never commit it.

## Read first

3. The run-rze skill (.claude/skills/run-rze/SKILL.md, the section for your platform), for building and driving the editor.

## After landing

- The lane isn't free until the question about Docs/Generated/Engine (commit.md) is answered and done.

## Rules

- Never `git stash` (push, pop or apply). Scope checkouts and restores to exact files. Never stage imgui.ini, Editor.args.json or Docs/Plans/.
- Follow CLAUDE.md's code conventions. Both platforms must build: a lane builds the one it's on, and names what the other needs checked.
- No A/B performance numbers while other lanes run: offer the A/B for after the lanes are done.
