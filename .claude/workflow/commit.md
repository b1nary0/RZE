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

## Before the fast-forward

- Rebuild and rerun the tests once (`verify.md`, stages 1 and 2: the rerun before landing).
- Set the pending version: `python3 Tools/version.py sync --base <base> --amend` (`python` on Windows). It puts the
  version the next push will publish into your commit, or says it stays. Rebuild if it changed (it recompiles one
  file). Never edit `Version.cpp` by hand.
- **Working straight on the base:** run `python3 Tools/version.py sync --amend` after the commit.

## After landing

- The Result note also gives the call and the version:
  `**Result (date, <hash>, bump: minor|patch|none, v<version>):**`
- Ask whether to update `Docs/Generated/Engine`, naming the pages likely affected.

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
