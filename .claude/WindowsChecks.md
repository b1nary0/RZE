# Windows checks

Checks that only a Windows machine can do, for changes made and tested on Linux. **The checks themselves are Linear
issues** in the RZE team's **Windows** project, titled `[Windows] Check <ID>: ...`. Each is a sub-issue of one of these
parents (the same groups this file used to hold):

- **RZE-225** Checks, harness: changes made on Linux (the `driver.ps1 -Harness` checks)
- **RZE-226** Checks, hands-on session 1: Visual Studio and the debugger (person)
- **RZE-227** Checks, hands-on session 2: the Game (person)
- **RZE-228** Checks, hands-on session 3: the Editor with real input (person)
- **RZE-229** Checks, hands-on session 4: CubeMap on DX11 (person)

This file keeps how to run them and the steps every run starts with. **Linux Claude maintains both**: it adds a check
issue for every change it can't verify on Windows, and closes it once it passes. **Windows Claude runs them** when the
user asks ("follow `.claude/WindowsChecks.md`"). Windows Claude reads and updates the issues through the Linear MCP
server (`linear`, registered at user scope with `claude mcp add`); if its tools aren't available, stop and ask the user
to set it up rather than working from an old copy of the checks.

## How to run this file (Windows Claude)

1. **If `git ls-files RZE/Config/imgui.ini` prints the file, copy `RZE\Config\imgui.ini` to `%TEMP%` first**, and
   put it back after the pull: the pull that untracks it deletes it (or stops, if it has local changes). Then
   `git pull`, then note the commit you're testing (`git log -1 --oneline`). If a check compares against the old build
   (e.g. a burn's hashes), do its "before" part now, with the binaries already in `_build`, before building.
2. Do **Every run** below, then the open check issues: the sub-issues of RZE-225, then the hands-on sessions
   (RZE-226 to RZE-229), each in identifier order. Use the `run-rze` skill (`driver.ps1`, `-Harness` where a check
   doesn't need the real mouse) for anything in the Editor. `driver.ps1` backs up `RZE/Config/imgui.ini` (local and
   untracked) at `launch` and puts it back after the session; if you start the Editor any other way, back it up first
   and restore it at the end (CLAUDE.md). Group checks that use the same scene and configuration into one session.
3. Record each result as a **comment on its issue**: the date, the commit, `pass` / `fail` / `skipped`, and what you
   saw. For a failure, give the exact error, the screenshot's path, or the log lines. Record **Every run**'s results
   (A1, A2, A3, Smoke) in one comment on RZE-225. Report failures; the user decides who fixes them.
4. Leave the issues open, and their state alone: Linux Claude reads the comments and closes the checks that passed,
   or turns a failure into a work item. If a check's steps no longer match the code, say so in its comment. Don't
   commit unless the user says so (CLAUDE.md).

Hands-on sessions (person) need someone at the machine (judging a picture, a GUI tool, a physical key, a debugger): do
what you can, then list the rest for the user.

Things to know:
- Memory and timing figures only compare on the same machine. Measure a "before" on the one you're on (e.g. a temporary
  revert).
- Measure coordinates from a `shot`: they depend on the monitor.
- `driver.ps1` has no `move` command (`driver.py` has one). To hover the scene view without clicking, use
  `scroll -X <x> -Y <y> -Notches 0`. The Editor only takes keys (W/E/R, Esc) while the pointer is over the scene view.

## Every run

- **A1. Generate and build.** `GenerateSolutions.bat`, then build Debug, Development and Retail (`/W3 /WX`). Expect no
  errors or warnings.
- **A2. Unit tests.** `rz-workflow test --runs 1 --config <config>` (with the Bash tool) for `debug`, `development` and
  `retail`: exit code 0. Afterwards `RZE\_build\debug\ProjectData` and `RZE\_build\development\ProjectData` don't
  exist. Debug and Development run the same number of test cases. Retail runs fewer: it leaves out those behind
  `RZE_DEVEL`, `RZE_ASSERTS_ENABLED`, `RZE_RENDER_STATS` and `RZE_OPTIMIZATION_SWITCH_ENABLED`. Linux also runs those in
  `Utils\Linux` and `Rendering\OpenGL`, which Windows doesn't build. The "Real device" suite makes a hidden window and a
  DX11 device; without a display it skips, passing. The counts in the check issues are Linux's from when each was
  written.
- **A3. Burn.** `RZE\_build\debug\SourceAssetBurner.exe`: exit code 0, no `[Error]` line.
- **Smoke.** `driver.ps1 launch -Harness -Config debug -Scene Sponza.scene -SettleSeconds 20 -AppArgs
  '-gfxliveobjects'`, `shot`, `close`: the scene renders, `closed code=0`, the log has no `[Error]` line and ends
  "encountered 0 live resources". Shaders compile at start-up, so this is where an fxc failure shows. **A8.4:** the log
  also says "No D3D11 objects outlived shutdown besides the device."
