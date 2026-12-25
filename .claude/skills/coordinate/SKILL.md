---
name: coordinate
description: Open the two coordinator tabs, "Lane Coordinator" and "Task Coordinator", as Claude sessions in the folder above the repositories, pointed at one repository by its team key or folder. Use when the user runs /coordinate, or asks to set up or restart the coordinators.
argument-hint: "<repo: team key or folder>"
---

# Coordinate

This skill is shared between repositories (kept in step with `sync-workflow`). The coordinators run from the folder
above the repositories, so that folder keeps a small `coordinate` skill of its own, which finds this copy and follows
it. The coordinators also need that folder's `project-context` skill: each one's first message is
`/project-context <team>`.

It opens a Konsole tab for each coordinator, each one a Claude session started in the folder above the repositories.
The session that ran `/coordinate` keeps the focus and stays as it is. The user can close it afterwards.

- **Lane Coordinator** runs the lanes: it plans, starts and cleans them up, does small issues, and answers "what's next".
- **Task Coordinator** is the only session that creates Linear issues, and it re-checks priorities as work moves on.

Each session gets:
- `--name "<role>"`, so other sessions can reach it with `SendMessage` by that name;
- its role brief in the system prompt (`--append-system-prompt`), from `lane-coordinator.md` or `task-coordinator.md`
  beside this file, so the role survives compaction;
- `/project-context <team>` as its first message, which points it at the repository.

The script is `coordinate.py`, beside this file (below: `co`).

## From a shell

`python3 co <repo> here`, run in a terminal, opens the Task Coordinator in a new tab and becomes the Lane Coordinator in
that terminal. It skips a coordinator that's already running. A machine can give it a shorter name, such as a
`claude --coordinate <repo>` shell function. A Claude session can't use it, since its terminal is already taken: the
steps below are for a session.

## Steps

1. **The repository.** With no argument, run `python3 co list` and ask which repository, as a prompt with options.
2. **What's already running.** Call `ListAgents`. A coordinator whose name is listed is already running: skip it. Two
   sessions with the same name would make `SendMessage` to that name ambiguous. If both are listed, open nothing.
   Tell the user they're running, and which repository each one is on if its row says. To move one to another
   repository, they can run `/project-context <repo>` in its tab.
3. **Open the missing ones:** `python3 co <repo> <roles>`, where `<roles>` is `lane`, `task` or both. It opens each
   tab, names it, starts Claude, and checks that Claude started. A start command sent before the tab's shell is ready
   is lost, so it sends the command once more after 10 seconds.
   - It prints `started <role> for <team> in /Sessions/<n>` for each tab.
   - `failed <role>: ...` includes the command to run in that tab by hand.
   - Outside Konsole (exit code 2), it prints the commands to run in new tabs. Give them to the user.
4. **Report** in a few lines: which tabs opened, for which repository, and which were already running. Each new
   session asks for nothing until its first message has run.

## Changing a role

Edit `lane-coordinator.md` or `task-coordinator.md`, then sync them to the other repositories (`sync-workflow`). A
running session keeps the brief it started with. Close its tab and run `/coordinate` again to pick up the change.

The briefs say what each role does and point to each repository's own rules (`lanes`, `linear`, `linear.md`) rather
than repeating them. Keep them short and free of repository details. A rule that every session follows belongs in the
repository's files, not here.
