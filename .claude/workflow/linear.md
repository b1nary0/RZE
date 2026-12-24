# Linear conventions: RZE (team RZE)

Per repository, never synced. The shared rules (archiving, the API key, views, editing quirks) are in
`.claude/skills/linear/SKILL.md`. Linear is the source of truth for RZE tasks.

**Workspace and teams**
- The workspace is `rze` (urlKey `rze`). Team **RZE**, key `RZE`. Issue identifiers `RZE-<n>` are assigned by Linear.
- Other teams in the workspace aren't worked from here.
- Projects: Rendering, RZEStudio, Asset Pipeline, GameObject infrastructure, Cleanup, Claude Cleanup, MeshEditor,
  Linux, Windows, Engine Core, Build, Test.
- **If an item's project or shape is unclear, ask before creating it**, not after.

## Writing an issue

- **Check for a duplicate first** (`list_issues` with a `query`), across all states.
- **Title:** `[<Project name>] <Title>`: the project's exact name in brackets, sub-issues too. **Never put `RZE-<n>` in
  a title**: Linear already shows the identifier, and it doubles the generated branch name.
- **Project choice:** anything only one OS has goes in **Linux** or **Windows**, whatever its subject ("platform
  wins"). Engine-wide systems → Engine Core; build and toolchain → Build; tests, harness, drivers, the run-rze skill →
  Test.
- **Labels:** `Claude` plus one type label (`Bug`, `Feature`, `Improvement`, `Investigation`). Never a
  "deferred"-style label or wording. New items start in Backlog unless they're next.
- **Big work** is a parent issue with sub-issues (Linear has no epics). A sub-issue may sit in another project than its
  parent.
- **Body**, for people to read: short sentences, the same word for the same thing. Detail for agents (plans, file
  lists, logs) goes last in a collapsible section named **Notes**: `+++ Notes` … `+++`. Never "Agent notes".
- **Images** the user shares are never attached to issues. Record what you derive from them as text.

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

- **A prioritize pass whenever you create issues, parents or sub-issues.** Set a priority on each and re-check its
  neighbours:
  - Urgent: the work in flight on the current branch
  - High: its next steps, bugs that lose data or break input, Windows checks of DX11 render paths
  - Medium: planned features and fixes with no hard order
  - Low: speculative, gated or cleanup
  - A parent takes its highest child's priority. Done and Canceled issues keep what they had.
- **Contention:** where issues contend for a slot (same tier, same files, or an order that depends on a number not yet
  measured), comment on each of them linking the others, one titled link per line, with a "Default until resolved"
  line. The user resolves them when they come up.
- **When a priority or order is decided:** set the priority, wrap every line of the contention comment in `~~…~~` (edit
  it, don't delete it), and reply in its thread with "**Resolved (date): …**": what was decided, by whom (a quote), the
  numbers behind it, and the new order.
- **Then follow the references:** every other issue whose contention comment names the decided one. Strike only what the
  decision settled, keep what's still open, and reply "**Partly resolved (date): …**" with what was decided, what is
  still open, and a new default if the old one was struck. Leave a comment that stays true untouched.

## Working an issue

The rules in CLAUDE.md ("Working together") apply; in Linear terms:

1. **Review:** findings and a plan first. Go through open questions with the user, each with a recommendation, and
   push back where there's a decision-relevant case. Record the answers under `**Decisions** (date)` in the issue.
2. **Plan:** in implementation order. Wait for "start".
3. **Build:** set the issue **In Progress**, and its parent too.
4. **Verify:** the `verify` skill, with `.claude/workflow/verify.md`.
5. **Report:** set it **In Review**. Add `**Result (date, uncommitted):**` before the Notes: what was done, changes from
   the Decisions, and the results. Give the commit subject and description, ask the user to call the version bump
   and whether to skip the CI build (both below), put the calls above the Co-Authored-By line, and wait. If the
   change isn't a small issue, offer the `audit` skill in one line; don't run it unasked.
6. **Commit** only when told ("commit"). Work in its own worktree (a lane, the small-items lane, a coordinator small
   issue) commits on its own branch and doesn't land:
   - RZE's subject style, `<Area>: <subject>` (e.g. `Mesh pass performance S2: batches sorted by state`), no issue ID
     in the subject; the description ends with a link to the issue and the Co-Authored-By line
   - check `git log -1`; the issue stays **In Review**, and "uncommitted" becomes `committed <hash> on <branch>, not
     landed`
   - changes asked for before landing are amended into the same commit
   - a session committing straight onto the base has nothing to land: it goes on to step 7's Linear steps at once
7. **Land** only when told ("land"); "commit" never lands:
   - rebase onto the base, rerun the checks (`verify.md`), then `python3 Tools/version.py sync --base <base> --amend`
     (below), and rebuild if it changed the version
   - fast-forward the base (`merge --ff-only`)
   - set the issue **Done**, and change the Result note to the hash on the base, the call and the version:
     `**Result (date, <hash>, bump: minor|patch|none, v<version>):**`
   - then **archive** (the linear skill)
   - ask whether to update `Docs/Generated/Engine`, naming the pages likely affected
   - push only when the user asks

## The version

RZE has one version for the whole repository, MAJOR.MINOR.PATCH, in `RZE/Engine/Src/EngineCore/Version.cpp`
(`k_major`, `k_minor`, `k_patch`). A bump means shipped behaviour changed: the engine, the editor or a game behaves
differently (a fix, a new capability, a changed API or file format). **Numbers move once per push**: the version names
what's published, and landings waiting for the same push share one bump.
- **The user calls each commit's bump**, MINOR, PATCH or none, at the Report step, when the diff is known. Ask it as a
  prompt with your recommendation; the issue's type label doesn't decide. The commit records it as a line
  `Bump: minor` or `Bump: patch` (none: no line) directly above its Co-Authored-By line: git reads it as a trailer
  only in the message's last paragraph.
- **A commit that changes only tests, tools, CI or docs has no call**, and isn't asked about: the Report says "no
  bump: tests, tools or docs only". Neither has a commit with no issue (workflow, skill syncs).
- **Each landing sets the pending version**: the base's upstream version, bumped by the largest call among the
  commits not pushed yet (any `minor`: MINOR + 1 and PATCH 0, even with fixes mixed in; only `patch`: PATCH + 1). After
  the final rebase, before the fast-forward, `python3 Tools/version.py sync --base <base> --amend` writes it into the
  landing commit when `Version.cpp` is below it, and changes nothing otherwise: fix, fix gives 0.10.2 once; fix,
  feature gives 0.11.0. If the base moved, rebase again and rerun it: `Version.cpp`'s merge driver
  (`Tools/version-merge.sh`, in `.gitattributes`) keeps the higher version instead of conflicting, and `sync`
  recomputes. It never lowers a version, so one set higher by hand (a milestone) stands. A local build shows the
  version it will publish.
- **A push needs no step.** The pre-push hook (`Tools/git-hooks/pre-push`, `version.py check`) refuses a push whose
  tip is below its pending version, e.g. a hand commit with a call that skipped the landing step: then run
  `python3 Tools/version.py sync` on that branch (a commit of its own) and push again. GenerateSolutions turns the hook
  and the merge driver on in each clone (`core.hooksPath`, `merge.rze-version`); lane worktrees share the main
  checkout's settings.
- **Merges** take the higher version (the merge driver does it). If another branch already published its own bump
  from the same number, bump once more by hand, so one number never names two builds.

MINOR has no set pace. Going to 1.0 is the user's call, a milestone they name, never a commit's call. No git tag per
bump: the user tags milestones they name. No hand-written CHANGELOG: the Result notes carry each call and version. The
file formats (scene, `.materialasset`, `.meshasset`) keep their own versions. Every pushed bump lights the editor's
"update available" icon for anyone behind it, which is why only shipped changes bump.

## Skipping the CI build

Jenkins builds every pushed commit on the effort branch (`.ci/Jenkinsfile`). A commit that changes nothing it builds
or runs can say so with a `CI: skip` line, which Jenkins' polling then ignores.
- **The user calls it at Report**, with the bump: recommend `CI: skip` when the diff changes nothing Jenkins builds,
  runs or reads (no code, `.sharpmake.cs`, shader, asset, config, `.ci/` or `Tools/` file Jenkins uses). When unsure,
  recommend building.
- The line goes in the message's last paragraph, beside `Bump:` and above Co-Authored-By, exactly `CI: skip` on a line
  of its own.
- **No call needed** for a commit that only touches `Docs/`, Markdown files or `.claude/`: Jenkins skips those by
  path, and the Report says "CI skips it by path".
- A push builds if any of its commits isn't skipped, and "Build Now" always builds. A skipped commit gets no GitHub
  status: the badges keep the last build's.

**Windows checks** are issues under the check parents (RZE-225..229); `.claude/WindowsChecks.md` only holds the run
procedure.

**Parents:** when all of a parent's sub-issues are done, ask the user before closing it. Closing it archives it with
all its children.
