# Linear conventions: RZE (team RZE)

The shared rules (writing an issue, its state at each step, archiving, the API key, views) are in the `linear` skill. Linear is the source of truth for RZE tasks.

**Workspace and teams**
- The workspace is `rze` (urlKey `rze`). Team **RZE**, key `RZE`. Issue identifiers `RZE-<n>` are assigned by Linear.
- Other teams in the workspace aren't worked from here.
- Projects: Rendering, RZEStudio, Asset Pipeline, GameObject infrastructure, Cleanup, Claude Cleanup, MeshEditor,
  Linux, Windows, Engine Core, Build, Test, Claude Workflow (the shared `rz` plugin, and how Claude sessions work on
  RZE and RZGit).

## Writing an issue

- **Title:** `[<Project name>] <Title>`: the project's exact name in brackets, sub-issues too. **Never put `RZE-<n>` in
  a title**: Linear already shows the identifier, and it doubles the generated branch name.
- **Project choice:** anything only one OS has goes in **Linux** or **Windows**, whatever its subject ("platform
  wins"). Engine-wide systems → Engine Core; build and toolchain → Build; tests, harness, drivers, the run-rze skill →
  Test.
- **Labels:** `Claude` plus one type label (`Bug`, `Feature`, `Improvement`, `Investigation`). Never a
  "deferred"-style label or wording.
- **Big work** is a parent issue with sub-issues (Linear has no epics). A sub-issue may sit in another project than its
  parent.

## Links

- **Every mention of an issue is a link**: `[RZE-<n> <title or short name>](<https://linear.app/rze/issue/RZE-<n>>)`.
  Done and Canceled issues included: search all issues, not just open ones, before writing a mention as plain text.
- **Link text carries the ID.** A list of steps (a parent's work order, "do these first") is one linked issue per line,
  the link text being that issue's exact title: no checkboxes, no bullets. A step inside a sentence links its short
  name (`[RZE-230 S0b](…)`).
- Only what has no issue at all stays plain text.
- When creating a set of issues, create them first, then patch in the links once every identifier exists. When an issue
  joins a parent's order, add its line to the parent's list too.
- Linear stores links as `[text](<url>)` with `[` escaped in the text: match that form when patching. Inside `~~…~~`
  it breaks code spans: write struck text without backticks.

## Priorities and contention

- **The tiers** (the `linear` skill says when to make a pass):
  - Urgent: the work in flight on the current branch
  - High: its next steps, bugs that lose data or break input, Windows checks of DX11 render paths
  - Medium: planned features and fixes with no hard order
  - Low: speculative, gated or cleanup
- **Contention:** where issues contend for a slot (same tier, same files, or an order that depends on a number not yet
  measured), comment on each of them linking the others, one titled link per line, with a "Default until resolved"
  line. The user resolves them when they come up.
- **When a priority or order is decided:** set the priority, wrap every line of the contention comment in `~~…~~` (edit
  it, don't delete it), and reply in its thread with "**Resolved (date): …**": what was decided, by whom (a quote), the
  numbers behind it, and the new order.
- **Then follow the references:** every other issue whose contention comment names the decided one. Strike only what the
  decision settled, keep what's still open, and reply "**Partly resolved (date): …**" with what was decided, what is
  still open, and a new default if the old one was struck. Leave a comment that stays true untouched.

## Windows checks

They are issues under the check parents (RZE-225..229); `.claude/WindowsChecks.md` only holds the run
procedure.
