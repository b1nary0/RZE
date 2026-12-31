#!/usr/bin/env python3
"""RZE's setup, build and Editor commands, as `rz-workflow setup|build|run|stop` run them. The same on Windows and Linux.

    dev.py setup [--config development]    generate the projects, build, and burn the assets: all a new worktree needs
    dev.py generate                        only generate them: after adding or removing a source file
    dev.py build [--config development]
    dev.py run [--scene X.scene] [--config development] [--settle SECONDS] [...] [-- <the app's arguments>]
                                           open the Editor under run-rze's driver, off the desktop's mouse and keyboard
    dev.py threadtest [--threads 4,8,16] [...]
                                           the driver's thread test, which opens one Editor after another
    dev.py running                         print the open session and exit 0, or exit 1 when there's none
    dev.py close                           close it as a user would, and put the layout back. If rz-workflow says it has
                                           closed already, only the layout

Only what has to differ does: the generator, the compiler, and the driver's own argument names. The Editor stays open
after `run`: drive it with the run-rze skill. `run` and `threadtest` need the machine's turn with the Editor, which
rz-workflow gives them (config.json). The driver refuses without it.
"""
import argparse
import base64
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

WINDOWS = sys.platform == "win32"
TOP = Path(__file__).resolve().parents[2]
ENGINE = TOP / "RZE"
CONFIGS = ("debug", "development", "retail")
DRIVER = TOP / ".claude" / "skills" / "run-rze"
# driver.py makes this file at launch and removes or replaces it for the next session, so its time names the session,
# also after the Editor in it has exited. There's one for the machine.
LINUX_SESSION = Path(os.environ.get("XDG_RUNTIME_DIR") or tempfile.gettempdir(), "rze-driver", "helper.sock")
# driver.ps1's name for each option of driver.py's, which dev.py uses too. None: only on Linux.
OPTIONS = {"scene": "-Scene", "config": "-Config", "settle": "-SettleSeconds", "timeout": "-TimeoutSeconds", "cpus": "-Cpus",
           "keep-imgui-ini": "-KeepImguiIni", "output": None, "refresh": None, "renderdoc": None,
           "threads": "-Threads", "runs": "-Runs", "phase": "-Phase", "workers": "-Workers", "folder": "-Folder",
           "nested": None}
# Set by rz-workflow, from plugin 0.13.0
TURN = "RZ_WORKFLOW_TURN"
STARTS = "RZ_WORKFLOW_STARTS"
APP = "RZ_WORKFLOW_APP"


def run(*command, cwd=TOP):
    code = subprocess.run([str(part) for part in command], cwd=cwd).returncode
    if code:
        sys.exit(code)


def generate():
    # By its whole path: Windows may be set not to look for programs in the current folder
    run(*(["cmd", "/c", ENGINE / "GenerateSolutions.bat"] if WINDOWS else [ENGINE / "GenerateSolutions.sh"]), cwd=ENGINE)


def build(config):
    if not WINDOWS:
        return run("make", "-C", ENGINE, f"-j{os.cpu_count()}", f"config={config}")
    vswhere = Path(os.environ["ProgramFiles(x86)"], "Microsoft Visual Studio", "Installer", "vswhere.exe")
    found = subprocess.run([str(vswhere), "-latest", "-find", r"MSBuild\**\Bin\MSBuild.exe"], capture_output=True,
                           text=True).stdout.splitlines() if vswhere.is_file() else []
    if not found:
        sys.exit("MSBuild isn't here: install Visual Studio with the C++ workload (README.md)")
    run(found[0], ENGINE / "RZE.sln", f"/p:Configuration={config.capitalize()}", "/p:Platform=x64", "/m", "/v:minimal",
        "/nologo")


def driver(action, *flags, **options):
    """The driver's command line. flags go to it as they are. An option that's None or False is left out."""
    command = (["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(DRIVER / "driver.ps1")] if WINDOWS
               else [sys.executable, str(DRIVER / "driver.py")]) + [action, *flags]
    for name, value in options.items():
        name = name.replace("_", "-")
        if value is None or value is False:
            continue
        if WINDOWS and OPTIONS[name] is None:
            sys.exit(f"--{name} is only for Linux")
        command.append(OPTIONS[name] if WINDOWS else f"--{name}")
        command += [] if value is True else [str(value)]
    return command


def launch(desktop, app_arguments, **options):
    if WINDOWS:
        command = driver("launch", *([] if desktop else ["-Harness"]), **options)
        # Encoded: powershell -File could take one that starts with - for an option of the driver's
        text = subprocess.list2cmdline(app_arguments).encode()
        return command + (["-EncodedAppArgs", base64.b64encode(text).decode()] if text else [])
    command = driver("launch", *([] if desktop else ["--harness", "--nested"]), **options)
    return command + (["--", *app_arguments] if app_arguments else [])


def check_turn(command):
    """The driver checks too, but would only name the command again, which goes round in circles with an older plugin."""
    if os.environ.get(TURN) != "editor":
        sys.exit(f"The Editor needs its turn, which rz-workflow gives. Run this as a background command: {command}. If that "
                 "is what you ran, this session's rz plugin is older than 0.13.0: ask the user to update it and to start "
                 "a new session.")


def opens_on_linux_desktop(starts):
    """starts: the command line that waits for its turn, as rz-workflow gives it. Empty when none does."""
    own = starts[:starts.index("--")] if "--" in starts else starts
    return not WINDOWS and ("run" in own and "--desktop" in own or "threadtest" in own and "--nested" not in own)


def running():
    """A line that names the open session, or nothing. On Windows any worktree's Editor counts, and one opened by hand.
    On Linux the driver's session does, and one opened by hand only for a command that opens on the desktop too: the
    others are off-screen, so it isn't in their way."""
    action = "editors" if WINDOWS else "alive"
    out = subprocess.run(driver(action), cwd=TOP, capture_output=True, text=True, encoding="utf-8", errors="replace")
    state = out.stdout.strip()
    known = r"none$|Editor(Harness)? pid" if WINDOWS else r"(running|exited) \S+( app=\S+ in .+)?$|not running$"
    if out.returncode or not re.match(known, state):
        sys.exit(f"the driver can't say whether the Editor is open: {(out.stderr or state).strip()}")
    if WINDOWS:
        return "" if state == "none" else state.splitlines()[0]     # this worktree's, or the one that's open longest
    if state == "not running":
        if opens_on_linux_desktop(json.loads(os.environ.get(STARTS) or "[]")):
            pids = subprocess.run(["pgrep", "-x", "Editor|EditorHarness"], capture_output=True, text=True).stdout.split()
            return f"Editor pid {pids[0]}, opened by hand" if pids else ""
        return ""
    try:
        session = f"session {LINUX_SESSION.stat().st_mtime_ns}"
    except FileNotFoundError:       # it has just been closed
        return ""
    app, _, worktree = state.partition(" app=")[2].partition(" in ")
    # rz-workflow never opens a Game, so one is nobody's to stop
    return session + (f": {app} in {worktree}" if app else "") + (", opened by hand" if app == "Game" else "")


def main():
    # What follows -- is the app's own, also when it looks like one of these options
    arguments = sys.argv[1:]
    split = arguments.index("--") if "--" in arguments else len(arguments)
    arguments, app_arguments = arguments[:split], arguments[split + 1:]

    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    actions = parser.add_subparsers(dest="action", required=True)
    for name in ("setup", "build", "run"):
        # Whole names only: opens_on_linux_desktop looks for them
        actions.add_parser(name, allow_abbrev=False).add_argument("--config", default="development", choices=CONFIGS)
    add = actions.choices["run"].add_argument
    add("--scene", default="DrawLineTest.scene")
    add("--settle", type=int, default=5, help="seconds for assets to load in")
    add("--timeout", type=int, help="seconds to wait for the window")
    add("--desktop", action="store_true", help="without the harness: real input, on the screen")
    add("--cpus", help="run on these hardware threads only, e.g. 0-3,16-19 (Windows: not with --desktop)")
    add("--keep-imgui-ini", action="store_true", help="keep the layout the run leaves")
    add("--output", help="Linux, with --desktop: the monitor to open on")
    add("--refresh", type=int, help="Linux, off-screen: the output's refresh rate")
    add("--renderdoc", action="store_true", help="Linux, with --desktop: run under RenderDoc")
    add = actions.add_parser("threadtest", help="the driver's thread test", allow_abbrev=False).add_argument
    add("--config", choices=("debug", "development"), help="Windows: the build to test (development)")
    add("--threads", help="the numbers of hardware threads to test (4,8,16)")
    for name, about in (("runs", "launches for each number (2)"), ("phase", "seconds for each phase (15)"),
                        ("workers", "run this many workers, instead of what the engine would")):
        add(f"--{name}", type=int, help=about)
    add("--scene", help="Sponza.scene, unless given")
    add("--folder", help="the PNG images the jobs decode")
    add("--nested", action="store_true", help="Linux: off-screen, to try the test out")
    actions.add_parser("generate")
    actions.add_parser("running")
    actions.add_parser("close")
    args = parser.parse_args(arguments)
    if app_arguments and args.action != "run":
        parser.error("only run takes arguments for the app")
    if args.action == "threadtest" and args.config and not WINDOWS:
        parser.error("threadtest's --config is only for Windows")

    if args.action == "setup":
        generate()
        build(args.config)
        run(ENGINE / "_build" / args.config / ("SourceAssetBurner.exe" if WINDOWS else "SourceAssetBurner"))
    elif args.action == "generate":
        generate()
    elif args.action == "build":
        build(args.config)
    elif args.action == "run":
        check_turn("rz-workflow run")
        options = {name: value for name, value in vars(args).items() if name not in ("action", "desktop")}
        run(*launch(args.desktop, app_arguments, **options))
    elif args.action == "threadtest":
        check_turn("rz-workflow do threadtest")
        run(*driver("threadtest", **{name: value for name, value in vars(args).items() if name != "action"}))
    elif args.action == "close":
        # On Linux the driver has one session for the machine. If there's one now, it's another lane's, and opening it has
        # put back what was left. On Windows the driver only sees this worktree's.
        if os.environ.get(APP) == "closed" and not WINDOWS and running():
            print("another session is open: nothing to put back")
        else:
            run(*driver("close"))
    else:
        session = running()
        if not session:
            sys.exit(1)
        print(session)


if __name__ == "__main__":
    main()
