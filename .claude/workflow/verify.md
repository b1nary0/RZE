# Verify: RZE

Read by the `verify` skill, which holds the general rules and the order of the stages. Building and driving the editor are covered by the `run-rze` skill (`.claude/skills/run-rze/SKILL.md`, the section for your platform). On Windows, write `python` for `python3`. CLAUDE.md's rules apply throughout (both platforms must build, no `git stash`, scoped restores, imgui.ini).

## 1. Build

The Development build, warnings as errors. On Windows, the MSBuild command under "Build" in the `run-rze` skill. On Linux:

```
make -C RZE -j"$(nproc)"
```

After restoring a file from a scratchpad copy, `touch` it before building, or the incremental build skips it.

## 2. Tests

The runner, which runs UnitTests N times and shows the count on a lane's tab:

```
python3 .claude/workflow/run_tests.py --runs 1
```

Exit code 0 means every run passed. Name test cases to run only those (`run_tests.py "*Undo*"`, as doctest's `-tc`); `-v` also prints each test case's duration. N is 1 for a full check, for a small issue, and for the rerun after rebasing, before landing.

## 3. Compare with base

The editor check. On Linux, off-screen so lanes don't fight over the desktop:

```
.claude/skills/run-rze/driver.py launch --harness --nested --scene <scene>
```

On Windows, `driver.ps1 launch -Harness -Scene <scene>`, which leaves the real cursor and focus alone (the `run-rze` skill).

**One lane at a time, on both platforms:** each driver keeps one session and one imgui.ini backup for the whole machine. Before `launch`, the driver's `alive` must say `not running`; if it doesn't, another lane is using it: wait. Never `quit` or `close` a session you didn't start, even when the driver's error suggests it.

Take screenshots of the change (read each one), then close. The driver backs up and restores imgui.ini. No side-by-side with the base is required; take one only when the user asks or the change is a visual comparison.

Small issue: only when the change is visible in the editor.

## 4. Real launch

Covered by stage 3's launch. No timing here: A/B performance runs follow CLAUDE.md's Performance rules (on the desktop, never nested), and only when no other lane runs. If the change is perf-relevant, say so and offer the A/B for after the lanes are done.

## 5. Mutation checks

none required today (RZE's workflow doesn't ask for them). When you do one, run only the affected test cases through the runner (`run_tests.py "<test case>"`, expect exit code 1), then restore from the scratchpad copy, `touch` it, and rebuild.

## 6. Other platforms

A lane builds only the platform it's on. Name what the other needs checked. For Windows: DX11 paths, and MSVC-only rules in CLAUDE.md (for example no `[[maybe_unused]]` on a range-for variable). For Linux: OpenGL paths, clang's warnings, and file names' case. Windows checks are issues under the check parents (see `linear.md`).

## 7. Report

The Result note, before the Notes: what was done, changes from the Decisions, and the results, with numbers when relevant (build, UnitTests, screenshots read, what the other platform needs checked). Then give the commit subject and description, and wait.
