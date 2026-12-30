#!/usr/bin/env python3
"""RZE's setup, build and Editor commands, as `rz-workflow setup|build|run|stop` run them. The same on Windows and Linux.

    dev.py setup [--config development]    generate the projects, build, and burn the assets: all a new worktree needs
    dev.py generate                        only generate them: after adding or removing a source file
    dev.py build [--config development]
    dev.py run [--scene X.scene] [--config development] [--settle SECONDS]
                                           open the Editor under run-rze's driver, off the desktop's mouse and keyboard
    dev.py running                         print the open session and exit 0, or exit 1 when there's none
    dev.py close                           close it as a user would

Only what has to differ does: the generator, the compiler, and the driver's own argument names. The Editor stays open
after `run`: drive it with the run-rze skill.
"""
import argparse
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
# Both drivers make this file at launch and remove or replace it for the next session, so its time names the session,
# also after the Editor in it has exited. driver.ps1 has one in each worktree, driver.py one for the machine.
SESSION = (ENGINE / "_build" / "driver" / "harness-session.json" if WINDOWS else
           Path(os.environ.get("XDG_RUNTIME_DIR") or tempfile.gettempdir(), "rze-driver", "helper.sock"))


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


def driver(action, **options):
    """The driver's command line. An option's name is the Linux driver's; the Windows one spells it its own way."""
    if WINDOWS:
        names = {"scene": "-Scene", "config": "-Config", "settle": "-SettleSeconds"}
        command = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(DRIVER / "driver.ps1"), action]
        command += ["-Harness"] if action == "launch" else []
    else:
        names = {name: f"--{name}" for name in options}
        command = [sys.executable, str(DRIVER / "driver.py"), action]
        command += ["--harness", "--nested"] if action == "launch" else []
    for name, value in options.items():
        command += [names[name], str(value)]
    return command


def running():
    """A line that names the open session, or nothing."""
    out = subprocess.run(driver("alive"), cwd=TOP, capture_output=True, text=True, encoding="utf-8", errors="replace")
    state = out.stdout.strip()
    if out.returncode or not re.match(r"running|exited|not running", state):
        sys.exit(f"the driver can't say whether the Editor is open: {(out.stderr or state).strip()}")
    if state == "not running":
        return ""
    try:
        return f"session {SESSION.stat().st_mtime_ns}"
    except FileNotFoundError:       # a plain Editor on the desktop, without the harness
        return state.split(" responding")[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    actions = parser.add_subparsers(dest="action", required=True)
    for name in ("setup", "build", "run"):
        actions.add_parser(name).add_argument("--config", default="development", choices=CONFIGS)
    actions.choices["run"].add_argument("--scene", default="DrawLineTest.scene")
    actions.choices["run"].add_argument("--settle", type=int, default=5, help="seconds for assets to load in")
    actions.add_parser("generate")
    actions.add_parser("running")
    actions.add_parser("close")
    args = parser.parse_args()

    if args.action == "setup":
        generate()
        build(args.config)
        run(ENGINE / "_build" / args.config / ("SourceAssetBurner.exe" if WINDOWS else "SourceAssetBurner"))
    elif args.action == "generate":
        generate()
    elif args.action == "build":
        build(args.config)
    elif args.action == "run":
        run(*driver("launch", scene=args.scene, config=args.config, settle=args.settle))
    elif args.action == "close":
        run(*driver("close"))
    else:
        session = running()
        if not session:
            sys.exit(1)
        print(session)


if __name__ == "__main__":
    main()
