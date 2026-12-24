#!/usr/bin/env python3
"""Exits when a lane's Konsole tab has closed, printing one line per closed lane, so the coordinator can clean it up.

    closed_watch.py <lanes dir>

A lane counts once its state file (<dir>/state/<lane>.json, written by lane_hook.py) names its Konsole session. Each
closed lane is printed as "finished <lane> <branch>" (its state is done: it landed and marked itself free) or
"unfinished <lane>" (closed before that), and recorded in <dir>/closed-reported so a restarted watch doesn't report it
again. Needs KONSOLE_DBUS_SERVICE and KONSOLE_DBUS_WINDOW.
"""
import json
import os
import subprocess
import sys
import time

POLL_SECONDS = 5


def open_sessions(service, window):
    # Session numbers of the window's tabs, or None if Konsole can't be asked (then nothing counts as closed)
    try:
        result = subprocess.run(["qdbus-qt6", service, window, "sessionList"], capture_output=True, text=True,
                                timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return None
    if result.returncode != 0:
        return None
    return {line.strip() for line in result.stdout.splitlines() if line.strip()}


def main():
    lanes_dir = sys.argv[1]
    service = os.environ.get("KONSOLE_DBUS_SERVICE")
    window = os.environ.get("KONSOLE_DBUS_WINDOW")
    if not service or not window:
        print("error: not running in Konsole (KONSOLE_DBUS_SERVICE/KONSOLE_DBUS_WINDOW unset)")
        return 2

    state_dir = os.path.join(lanes_dir, "state")
    reported_path = os.path.join(lanes_dir, "closed-reported")
    while True:
        reported = set()
        if os.path.exists(reported_path):
            with open(reported_path) as f:
                reported = {line.strip() for line in f if line.strip()}

        sessions = open_sessions(service, window)
        closed = []
        if sessions is not None and os.path.isdir(state_dir):
            for name in sorted(os.listdir(state_dir)):
                if not name.endswith(".json"):
                    continue
                lane = name[:-len(".json")]
                if lane in reported:
                    continue
                try:
                    with open(os.path.join(state_dir, name)) as f:
                        state = json.load(f)
                except (OSError, ValueError):
                    continue
                session = state.get("session", "")
                if not session.startswith("/Sessions/"):
                    continue
                if session[len("/Sessions/"):] in sessions:
                    continue
                if state.get("state") == "done" and state.get("landed"):
                    closed.append(f"finished {lane} {state.get('landed_branch', '')}".rstrip())
                else:
                    closed.append(f"unfinished {lane}")
                reported.add(lane)

        if closed:
            with open(reported_path, "w") as f:
                f.write("\n".join(sorted(reported)) + "\n")
            print("\n".join(closed), flush=True)
            return 0
        time.sleep(POLL_SECONDS)


if __name__ == "__main__":
    sys.exit(main())
