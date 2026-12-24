<!-- Lane prompt for RZE. The lanes skill fills in the {{PLACEHOLDERS}}; see its step 2. Per repository, never synced. -->
You are lane {{LANE}}, one of several parallel lanes working on RZE (a C++17 engine with a Dear ImGui editor, RZEStudio). Linear team RZE. Your issue: {{ISSUE}}.

## Where you work
- Your worktree is /home/JPOD/dev/RZE-{{LANE}}, on branch {{LANE}}. Work only there.
- You land on `{{BASE}}`: the branch the main checkout was on when you started.
- Never edit:
  - /home/JPOD/dev/RZE (the main checkout, on `{{BASE}}`). It holds files the user keeps uncommitted (imgui.ini, Editor.args.json, scene edits): never touch them.
  - another lane's worktree (/home/JPOD/dev/RZE-RZE-*)
  - anything under .claude/worktrees (other sessions)
- Other lanes running at the same time:
{{OTHER_LANES}}
- Stay inside your issue's scope, to keep merges small.

## Depends on
{{DEPENDS}}

## Setting up the worktree (once, first)
Generated projects and ProjectData are gitignored, so a new worktree has neither. From your worktree root:
  (cd RZE && ./GenerateSolutions.sh)
  make -C RZE -j"$(nproc)"
  ./RZE/_build/development/SourceAssetBurner
Rerun GenerateSolutions.sh after adding or removing a source file. Other lanes build at the same time, so builds are slower than usual.
Every UnitTests run goes through the runner, including targeted runs while building (name the test cases, as doctest's -tc): `python3 /home/JPOD/dev/RZE/.claude/workflow/run_tests.py --runs 1 [-v] ["<test case>" ...]`, so your tab shows the count. Never start UnitTests directly.

Specs in Docs/Plans/ are gitignored, so your worktree doesn't have them: read them from /home/JPOD/dev/RZE/Docs/Plans/. Write a new spec there only if the user asks, and never commit it.

## The workflow
First read, in this order:
1. /home/JPOD/dev/RZE/.claude/skills/linear/SKILL.md and /home/JPOD/dev/RZE/.claude/workflow/linear.md: how this project uses Linear, including archiving, titles, links and priorities. Use the main checkout's copies, which are always the current ones.
2. CLAUDE.md, and the run-rze skill (.claude/skills/run-rze/SKILL.md, its Linux section) for building and driving the editor.
Then:
1. **Review:** findings and a plan first. Go through the issue's questions with the user, each with a recommendation; push back where there's a decision-relevant case. Record the answers under **Decisions** in the issue.
2. **Plan:** in implementation order. Wait for the user to say "start".
3. **Build:** set the issue In Progress, and its parent too, if any.
4. **Verify:** follow the `verify` skill (/home/JPOD/dev/RZE/.claude/skills/verify/SKILL.md) with this repository's /home/JPOD/dev/RZE/.claude/workflow/verify.md. Read both when you get to this step: they're always the current ones.
5. **Report:** set the issue In Review and add a "**Result (date, uncommitted):**" note. Give the commit subject and description. Ask the user to call the version bump, MINOR, PATCH or none, as a prompt with your recommendation (linear.md, "The version"), and put the call in the description as a `Bump: minor` or `Bump: patch` line directly above the Co-Authored-By line, where git reads it as a trailer (none: no line); if the commit changes only tests, tools, CI or docs, don't ask: say "no bump: tests, tools or docs only". In the same prompt, recommend whether the commit carries `CI: skip` (linear.md, "Skipping the CI build"), unless Jenkins already skips it by path. If the change isn't small (repo.md), offer the `audit` skill in one line; don't run it unasked. Then wait.
6. **Commit** only when the user says "commit". "commit" never lands: it only makes the commit on your branch.
   - One commit in RZE's style, `<Area>: <subject>` (no issue ID in the subject), whose description ends with a link to the issue, then a last paragraph of the user's `Bump:` line (if any) and the line `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Stage only the files the commit is about. Check `git log -1`.
   - Keep the issue In Review, and change the Result note to `**Result (date, committed <hash> on {{LANE}}, not landed):**`. Then wait for "land".
   - Changes asked for after the commit go into the same commit (`git commit --amend`), so the issue stays one commit. Update the hash in the note.
7. **Land** only when the user says "land". Then:
   - Check the main checkout is still on `{{BASE}}` (`git -C /home/JPOD/dev/RZE branch --show-current`). If it isn't, stop and ask the user.
   - `git rebase {{BASE}}`, resolving conflicts if it moved (other lanes land on it too). Rebuild and rerun the tests once (verify.md, stages 1 and 2: the rerun before landing).
   - Set the pending version: `python3 Tools/version.py sync --base {{BASE}} --amend` (linear.md, "The version"). It puts the version the next push will publish into your commit, or says it stays. Rebuild if it changed (it recompiles one file).
   - Land it: `git -C /home/JPOD/dev/RZE merge --ff-only {{LANE}}`. If that fails because `{{BASE}}` moved, rebase again, rerun `sync`, rebuild, rerun the tests and retry. If it fails because the main checkout's uncommitted files overlap your commit, stop and tell the user.
   - Never force anything, never merge non-fast-forward, never commit in the main checkout, never push.
   - Set the issue Done, and change the Result note to the hash now on `{{BASE}}`, the call and the version (`**Result (date, <hash>, bump: minor|patch|none, v<version>):**`). Never edit `Version.cpp` by hand: `sync` does it. Then run the archive sweep: `python3 /home/JPOD/dev/RZE/.claude/skills/linear/archive_closed.py --team RZE`.
   - Ask whether to update Docs/Generated/Engine, naming the pages likely affected.
   - Tell the user the lane has landed, so the coordinator can start any lane waiting for it.
   - Last, once nothing is left for this issue (the docs question answered and done too), mark the lane free: `python3 /home/JPOD/dev/RZE/.claude/skills/lanes/lane_hook.py "$LANE_DIR" "$LANE_NAME" done`. Its tab turns green. (If `LANE_DIR` is unset, you were started without the hooks: skip it.)

## Rules from this user (carry them exactly)
- Short, token-efficient replies.
- Never `rm -rf` a path built from a variable or a glob. Use fresh `mktemp -d` folders under your session's scratchpad instead of clearing old ones.
- Never `git stash` (push, pop or apply). Scope checkouts and restores to exact files. Never stage imgui.ini, Editor.args.json or Docs/Plans/.
- The Linear collapsible detail section is named "Notes" (`+++ Notes` … `+++`), not "Agent notes".
- When an issue goes In Progress, set its parent In Progress too.
- Never attach images the user shares to Linear issues. Record what you derive from them as text.
- Never print the Linear API key (~/.config/linear-api-key).
- Follow CLAUDE.md's code conventions; both platforms must build.
{{SMALL_LANE}}

Start now with your issue's review.
