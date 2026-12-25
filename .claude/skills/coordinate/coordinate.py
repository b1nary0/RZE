#!/usr/bin/env python3
"""Open coordinator tabs in Konsole, each a Claude session pointed at one repository.

  coordinate.py list                list the repositories it can point a coordinator at
  coordinate.py <repo> lane task    open both coordinators
  coordinate.py <repo> task         open only the Task Coordinator

<repo> is a folder name or Linear team key, as /project-context takes it. A repository is a folder
beside this one's whose .claude/workflow/repo.md names that same folder as its "Main checkout" (lane
worktrees carry a copy of repo.md, so they don't count).

Each tab opens in the folder above the repositories, is named after its role, and starts Claude with:
  --name "<role>"                       so other sessions can SendMessage it by that name
  --append-system-prompt "<the brief>"  the role, from <role>-coordinator.md beside this script
  "/project-context <team>"             its first message (a skill in the folder above the repositories)
The tab that ran this keeps the focus. Needs Konsole's D-Bus API, with "Enable the security sensitive
parts of the DBus API" turned on, as the lanes skill does.
"""
import os
import re
import shlex
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]          # <root>/<repo>/.claude/skills/coordinate/
ROLES = {"lane": "Lane Coordinator", "task": "Task Coordinator"}


def table_value(text, setting):
    """The first `backticked` value in repo.md's table row for setting."""
    m = re.search(r"^\|\s*" + re.escape(setting) + r"\s*\|([^\n]*)", text, re.M)
    if not m:
        return None
    v = re.search(r"`([^`]+)`", m.group(1))
    return v.group(1) if v else None


def repositories():
    repos = []
    for repo_md in sorted(ROOT.glob("*/.claude/workflow/repo.md")):
        folder = repo_md.parents[2]
        text = repo_md.read_text(encoding="utf-8")
        main = table_value(text, "Main checkout")
        if not main or Path(main).resolve() != folder.resolve():
            continue
        repos.append({"folder": folder.name, "team": table_value(text, "Linear team") or folder.name})
    return repos


def qdbus(*args):
    result = subprocess.run(["qdbus-qt6", os.environ["KONSOLE_DBUS_SERVICE"], *args],
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"qdbus-qt6 {' '.join(args)}: {result.stderr.strip()}")
    return result.stdout.strip()


def claude_command(role, team):
    brief = HERE / f"{role}-coordinator.md"
    return (f"claude --name {shlex.quote(ROLES[role])} --append-system-prompt \"$(cat {shlex.quote(str(brief))})\" "
            f"{shlex.quote('/project-context ' + team)}")


def claude_running(session):
    shell = qdbus(f"/Sessions/{session}", "processId")
    children = subprocess.run(["pgrep", "-a", "-P", shell], capture_output=True, text=True).stdout
    return any(line.split()[1:2] == ["claude"] for line in children.splitlines())


def wait_for_claude(session, seconds):
    for _ in range(seconds):
        time.sleep(1)
        if claude_running(session):
            return True
    return False


def open_tab(role, team):
    name = ROLES[role]
    window = os.environ["KONSOLE_DBUS_WINDOW"]
    here = qdbus(window, "currentSession")
    session = qdbus(window, "newSession", "", str(ROOT))
    qdbus(window, "setCurrentSession", here)
    for index in ("0", "1"):
        qdbus(f"/Sessions/{session}", "setTabTitleFormat", index, name)
    qdbus(f"/Sessions/{session}", "setTitle", "1", name)

    command = claude_command(role, team)
    # A command sent before the new tab's shell is ready is lost, so check and send it once more. Wait long enough
    # first: a second copy typed into a Claude that was only slow to start would land in its prompt.
    time.sleep(1)
    for _ in range(2):
        qdbus(f"/Sessions/{session}", "runCommand", command)
        if wait_for_claude(session, 10):
            return session
    raise RuntimeError(f"Claude didn't start in /Sessions/{session}. In that tab, run:\n  cd {ROOT} && {command}")


def main():
    args = sys.argv[1:]
    if args == ["list"]:
        for r in repositories():
            print(f"{r['team']} ({r['folder']})")
        return
    if len(args) < 2 or any(a not in ROLES for a in args[1:]):
        sys.exit(__doc__)
    want = args[0].strip().lower()
    match = [r for r in repositories() if want in (r["team"].lower(), r["folder"].lower())]
    if len(match) != 1:
        names = ", ".join(f"{r['team']} ({r['folder']})" for r in repositories())
        sys.exit(f"No single repository matches '{args[0]}'. Available: {names}")
    team = match[0]["team"]

    if not os.environ.get("KONSOLE_DBUS_SERVICE") or not os.environ.get("KONSOLE_DBUS_WINDOW"):
        print("Not running in Konsole. Open a tab for each and run:")
        for role in dict.fromkeys(args[1:]):
            print(f"  cd {ROOT} && {claude_command(role, team)}")
        sys.exit(2)

    failed = False
    for role in dict.fromkeys(args[1:]):
        try:
            session = open_tab(role, team)
            print(f"started {ROLES[role]} for {team} in /Sessions/{session}")
        except RuntimeError as error:
            print(f"failed {ROLES[role]}: {error}")
            failed = True
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
