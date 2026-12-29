<!-- What RZE adds to the shared lane prompt (the `lanes` skill). To see the result:
rze-workflow lane start RZE-1 --dir . --dry-run -->

## About

RZE is a C++17 engine with a Dear ImGui editor, RZEStudio: DX11 on Windows, OpenGL on Linux. The main checkout holds files the user keeps uncommitted (imgui.ini, Editor.args.json, scene edits).

## Setting up the worktree

Generated projects and ProjectData are gitignored, so a new worktree has neither. From your worktree root, generate, build Development and burn the assets:

- **Linux:** `(cd RZE && ./GenerateSolutions.sh)`, then `make -C RZE -j"$(nproc)"`, then `./RZE/_build/development/SourceAssetBurner`
- **Windows:** the commands under "Build" in the run-rze skill

Generate again after adding or removing a source file. Other lanes build at the same time, so builds are slower than usual.

Every UnitTests run goes through the runner, including targeted runs while building (name the test cases, as doctest's -tc), so your tab shows the count: `python3 .claude/workflow/run_tests.py --runs 1 [-v] ["<test case>" ...]` (`python` on Windows). Never start UnitTests directly.

Specs in Docs/Plans/ are gitignored, so your worktree doesn't have them: read them from {{MAIN}}/Docs/Plans/. Write a new spec there only if the user asks, and never commit it.

## Read first

3. The run-rze skill (.claude/skills/run-rze/SKILL.md, the section for your platform), for building and driving the editor.

## Report

- Ask the user to call the version bump, MINOR, PATCH or none, as a prompt with your recommendation (linear.md, "The version"), and put the call in the description as a `Bump: minor` or `Bump: patch` line directly above the Co-Authored-By line, where git reads it as a trailer (none: no line). If the commit changes only tests, tools, CI or docs, don't ask: say "no bump: tests, tools or docs only".
- In the same prompt, recommend whether the commit carries `CI: skip` (linear.md, "Skipping the CI build"), unless Jenkins already skips it by path.

## Commit

- One commit in RZE's style, `<Area>: <subject>` (no issue ID in the subject), whose description ends with a link to the issue, then a last paragraph of the user's `Bump:` and `CI: skip` lines (if any) and the Co-Authored-By line you're given.

## Before the fast-forward

- Rebuild and rerun the tests once (verify.md, stages 1 and 2: the rerun before landing).
- Set the pending version: `python3 Tools/version.py sync --base {{BASE}} --amend` (`python` on Windows; linear.md, "The version"). It puts the version the next push will publish into your commit, or says it stays. Rebuild if it changed (it recompiles one file). Never edit `Version.cpp` by hand.

## After landing

- The Result note also gives the call and the version: `**Result (date, <hash>, bump: minor|patch|none, v<version>):**`.
- Ask whether to update Docs/Generated/Engine, naming the pages likely affected. The lane isn't free until that's answered and done.

## Rules

- Never `git stash` (push, pop or apply). Scope checkouts and restores to exact files. Never stage imgui.ini, Editor.args.json or Docs/Plans/.
- Follow CLAUDE.md's code conventions. Both platforms must build: a lane builds the one it's on, and names what the other needs checked.
- No A/B performance numbers while other lanes run: offer the A/B for after the lanes are done.
