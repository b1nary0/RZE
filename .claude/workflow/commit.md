# Committing: RZE

Read by the `commit` skill, which holds the shared rules: what "commit", "land" and "push" mean, and how to land.

## The message

- **Subject:** `<Area>: <subject>` (e.g. `Mesh pass performance S2: batches sorted by state`), with no issue ID in it.
- **Description:** it ends with a link to the issue.
- **Last paragraph:** the user's `Bump:` and `CI: skip` lines, if any, then the Co-Authored-By line. Git reads them as
  trailers only there.

## The user's calls

At the Report step, ask for both in one prompt, each with your recommendation:
- the version bump, MINOR, PATCH or none ("The version")
- whether to skip the CI build ("Skipping the CI build")

Each section says when there's no call to ask for. Say that in the report instead.

## After landing

- The Result note also gives the call and the version:
  `**Result (date, <hash>, bump: minor|patch|none, v<version>):**`
- Ask whether to update `Docs/Generated/Engine`, naming the pages likely affected.

## The version

The skill's rule, with these differences. RZE has one version for the whole repository, in
`RZE/Engine/Src/EngineCore/Version.cpp` (`k_major`, `k_minor`, `k_patch`).
- **The user calls each commit's bump**, MINOR, PATCH or none, at the Report step, when the diff is known. Ask it as a
  prompt with your recommendation; the issue's type label doesn't decide. A bump means shipped behaviour changed: the
  engine, the editor or a game behaves differently (a fix, a new capability, a changed API or file format).
- **A commit that changes only tests, tools, CI or docs has no call**, and isn't asked about: the Report says "no
  bump: tests, tools or docs only". Neither has a commit with no issue (workflow, skill syncs).
- **A push is checked.** The pre-push hook (`Tools/git-hooks/pre-push`) refuses one whose tip is below its pending
  version, e.g. a hand commit with a call that never went through a landing. Then run `python3 Tools/version.py sync`
  on that branch (a commit of its own) and push again.
- **Two changes to the version never conflict:** `Version.cpp`'s merge driver (`Tools/version-merge.sh`, in
  `.gitattributes`) keeps the higher one. GenerateSolutions turns the hook and the driver on in each clone
  (`core.hooksPath`, `merge.rze-version`); lane worktrees share the main checkout's settings.
- **`Tools/version.py` is a copy of the plugin's**, because Jenkins, the hook and the driver run without the plugin.
  Never edit it here: change the plugin's, then copy it. `rz-workflow doctor` reports a copy that differs.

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
