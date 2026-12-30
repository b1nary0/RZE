# Verify: RZE

Read by the `verify` skill, which holds the general rules and the order of the stages. Building and driving the editor are covered by the `run-rze` skill (`.claude/skills/run-rze/SKILL.md`, the section for your platform). `rz-workflow` runs the commands named in `config.json`, the same on Windows and Linux. CLAUDE.md's rules apply throughout (both platforms must build, no `git stash`, scoped restores, imgui.ini).

## 1. Build

The Development build, warnings as errors:

```
rz-workflow build
```

After restoring a file from a scratchpad copy, `touch` it before building, or the incremental build skips it.

## 2. Tests

The runner, which runs UnitTests N times and shows the count on a lane's tab:

```
rz-workflow test --runs 1
```

Exit code 0 means every run passed. Each test case's name is printed as it starts. Name test cases to run only those (`rz-workflow test "*Undo*"`, as doctest's `-tc`); `-v` also prints each test case's duration. N is 1 for a full check, for a small issue, and for the rerun after rebasing, before landing.

A run that hangs or uses too much memory ends by itself (`limits` in `config.json`), and its last line names the test case: exit code 124 when none finished for 5 minutes, 137 over 6 GB, 3 for a crash.

## 3. Compare with base

The editor check, which leaves the real cursor and focus alone (off-screen on Linux):

```
rz-workflow run --scene <scene>
```

Then drive it with the `run-rze` skill.

**On Linux, one lane at a time:** the driver keeps one session and one imgui.ini backup for the whole machine. If another lane has the Editor open, `rz-workflow run` refuses and names it: wait. Never `quit` or `close` a session you didn't start, even when the driver's error suggests it.

**On Windows, lanes work side by side:** each worktree has its own harness session and imgui.ini backup. If another lane's launch is under way, `rz-workflow run` says it's busy: try again when that has finished. A session without `-Harness` still needs the desktop to itself, so the driver refuses one while another Editor runs, and refuses a harness launch while another worktree has one: wait.

Take screenshots of the change (read each one), then close it: `rz-workflow stop` on Linux, `driver.ps1 close` on Windows. (With two lanes open, `rz-workflow stop` only knows the last one opened, until RZE-419.) The driver backs up and restores imgui.ini. No side-by-side with the base is required; take one only when the user asks or the change is a visual comparison.

Small issue: only when the change is visible in the editor.

## 4. Real launch

Covered by stage 3's launch. No timing here: A/B performance runs follow CLAUDE.md's Performance rules (on the desktop, never nested), and only when no other lane runs. If the change is perf-relevant, say so and offer the A/B for after the lanes are done.

## 5. Mutation checks

none required today (RZE's workflow doesn't ask for them). When you do one, run only the affected test cases through the runner (`rz-workflow test "<test case>"`, expect exit code 1), then restore from the scratchpad copy, `touch` it, and rebuild.

## 6. Other platforms

A lane builds only the platform it's on. Name what the other needs checked. For Windows: DX11 paths, and MSVC-only rules in CLAUDE.md (for example no `[[maybe_unused]]` on a range-for variable). For Linux: OpenGL paths, clang's warnings, and file names' case. Windows checks are issues under the check parents (see `linear.md`).

## 7. Report

The Result note, before the Notes: what was done, changes from the Decisions, and the results, with numbers when relevant (build, UnitTests, screenshots read, what the other platform needs checked). Then give the commit subject and description, and wait.
