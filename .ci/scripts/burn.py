#!/usr/bin/env python3
"""The asset burn, for Linux CI: runs SourceAssetBurner under gdb, so a crash leaves evidence.

    python3 .ci/scripts/burn.py --config debug --out burn-out

It's here because of RZE-404: one burn in about 50 ended with a damaged heap, nothing could repeat it elsewhere, and
the build machine kept no core dump. Exits as the burner did, or with 128 + the signal that ended it.

After a crash, --out gets:
    burn.log                what the burner logged, up to the crash (-flushlog)
    gdb.log                 the backtrace, with locals, registers and memory mappings
    core.gz                 the memory dump: gunzip it, then gdb SourceAssetBurner core
    SourceAssetBurner       the program that crashed
    system.txt              library versions, kernel, CPU, memory and the kernel's last messages
    rerun-<n>.log           what a later burn logged, for each that failed too
    valgrind.log            what valgrind found in one more burn, if it's installed
    summary.txt             how the burn ended, and how many of the later ones failed

A crash fails the step however the later burns go. Without gdb it burns as usual, and says so. A failed assert is
logged and passed over, as it is without a debugger. Standard library only."""
import argparse
import gzip
import os
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RERUNS = 20
# Seconds. A burn takes about 4, and many times that under valgrind
RERUN_TIMEOUT = 300
VALGRIND_TIMEOUT = 1800
GDB_TIMEOUT = 1800

# Run by gdb itself, after two lines that set ARGUMENTS and FOLDER. gdb's files are named by their whole path, since the
# burner starts in the folder gdb is in. "ended" is only there once the burn has ended, so without it gdb couldn't run it
GDB_SCRIPT = r'''
import gdb, os, signal

def attempt(command):
    try:
        gdb.execute(command)
    except gdb.error as error:
        print("%s: %s" % (command, error))

for setting in ("pagination off", "confirm off", "debuginfod enabled off", "print thread-events off",
                # Addresses vary from run to run, as they do without gdb
                "disable-randomization off"):
    attempt("set " + setting)

gdb.execute("run " + ARGUMENTS)

def stop_signal():
    if not gdb.selected_inferior().pid:
        return 0
    return int(gdb.parse_and_eval("$_siginfo.si_signo"))

# A failed assert breaks when a debugger is there. It's in the log already
while stop_signal() == signal.SIGTRAP:
    gdb.execute("continue")

number = stop_signal()
if number:
    with open(os.path.join(FOLDER, "ended"), "w") as ended:
        ended.write(str(128 + number))
    for command in ("thread apply all backtrace full", "info registers", "info proc mappings", "info sharedlibrary",
                    "generate-core-file " + os.path.join(FOLDER, "core"), "kill"):
        print("\n==== " + command)
        attempt(command)
else:
    # A signal that gdb passes on ends the program without stopping it, and sets the other variable
    signalled = gdb.convenience_variable("_exitsignal")
    code = gdb.convenience_variable("_exitcode")
    with open(os.path.join(FOLDER, "ended"), "w") as ended:
        ended.write(str(128 + int(signalled) if signalled is not None else int(code)))
'''


def log(message):
    print(message, flush=True)


def print_file(path):
    with open(path, errors="replace") as file:
        shutil.copyfileobj(file, sys.stdout)
    sys.stdout.flush()


def shell_code(code):
    """A subprocess's exit code as a shell gives it: 128 + the signal that ended it."""
    return 128 - code if code < 0 else code


def describe(code):
    if code <= 128:
        return f"exit code {code}"
    try:
        return f"{signal.Signals(code - 128).name} (exit code {code})"
    except ValueError:
        return f"exit code {code}"


def run_logged(command, log_path, timeout):
    """Runs a command with all its output in a file. Returns its exit code as a shell gives it, 124 if it ran out of
    time."""
    with open(log_path, "w") as file:
        try:
            return shell_code(subprocess.run(command, cwd=REPO_ROOT, stdin=subprocess.DEVNULL, stdout=file,
                                             stderr=subprocess.STDOUT, timeout=timeout).returncode)
        except subprocess.TimeoutExpired:
            return 124


def burn_under_gdb(burner, folder):
    """Burns once under gdb, with its files in the folder. Returns the exit code, or None if gdb couldn't run it."""
    burn_log = os.path.join(folder, "burn.log")
    script = os.path.join(folder, "burn_gdb.py")
    # gdb starts the program through a shell, so its output goes in a file of its own, apart from gdb's
    arguments = f"-flushlog > {shlex.quote(burn_log)} 2>&1"
    with open(script, "w") as file:
        file.write(f"ARGUMENTS = {arguments!r}\nFOLDER = {folder!r}\n{GDB_SCRIPT}")
    run_logged(["gdb", "-q", "-nx", "-batch", "-x", script, burner], os.path.join(folder, "gdb.log"), GDB_TIMEOUT)
    try:
        with open(os.path.join(folder, "ended")) as file:
            return int(file.read())
    except (OSError, ValueError):
        return None


def write_system(path):
    commands = [
        ["rpm", "-q", "assimp", "glibc", "libstdc++", "pugixml", "poly2tri", "zlib-ng-compat", "SDL3", "libshaderc",
         "clang", "gdb", "valgrind"],
        ["uname", "-a"],
        ["lscpu"],
        ["free", "-m"],
        ["df", "-h", REPO_ROOT],
        ["dmesg", "--ctime"],
    ]
    with open(path, "w") as file:
        for command in commands:
            file.write(f"==== {' '.join(command)}\n")
            try:
                output = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                        errors="replace", timeout=60).stdout
            except (OSError, subprocess.TimeoutExpired) as error:
                output = f"{error}\n"
            file.write("".join(output.splitlines(keepends=True)[-200:]) + "\n")


def save_evidence(burner, folder, out, code):
    os.makedirs(out, exist_ok=True)
    for name in ("burn.log", "gdb.log"):
        shutil.copyfile(os.path.join(folder, name), os.path.join(out, name))
    shutil.copy(burner, os.path.join(out, "SourceAssetBurner"))
    core = os.path.join(folder, "core")
    if os.path.exists(core):
        with open(core, "rb") as source, gzip.open(os.path.join(out, "core.gz"), "wb", compresslevel=1) as target:
            shutil.copyfileobj(source, target)
    write_system(os.path.join(out, "system.txt"))

    summary = [f"The burn ended with {describe(code)}."]
    log(f"burn.py: burning {RERUNS} more times, to see whether it happens again")
    failures = []
    for run in range(1, RERUNS + 1):
        rerun_log = os.path.join(out, f"rerun-{run}.log")
        rerun_code = run_logged([burner, "-flushlog"], rerun_log, RERUN_TIMEOUT)
        if rerun_code:
            failures.append(f"  {run}: {describe(rerun_code)}")
        else:
            os.remove(rerun_log)
    summary.append(f"{len(failures)} of {RERUNS} more burns failed{':' if failures else '.'}")
    summary += failures

    if shutil.which("valgrind"):
        valgrind_log = os.path.join(out, "valgrind.log")
        # Exits with 99 if it found an error, whatever the burner did
        valgrind_code = run_logged(["valgrind", "--track-origins=yes", "--num-callers=30", "--error-exitcode=99",
                                    burner, "-flushlog"], valgrind_log, VALGRIND_TIMEOUT)
        summary.append("valgrind found errors: see valgrind.log." if valgrind_code == 99
                       else f"valgrind found no errors; the burn under it ended with {describe(valgrind_code)}.")
    else:
        summary.append("valgrind isn't installed, so it wasn't tried: sudo dnf install valgrind")

    text = "\n".join(summary) + "\n"
    with open(os.path.join(out, "summary.txt"), "w") as file:
        file.write(text)
    log(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--config", default="development", help="the build to run (default: development)")
    parser.add_argument("--out", required=True, help="where a crash's evidence goes; made only after a crash")
    args = parser.parse_args()

    burner = os.path.join(REPO_ROOT, "RZE", "_build", args.config, "SourceAssetBurner")
    if not shutil.which("gdb"):
        log("burn.py: gdb isn't installed, so a crash would leave no evidence: sudo dnf install gdb")
        return shell_code(subprocess.run([burner, "-flushlog"], cwd=REPO_ROOT).returncode)

    # Not under --out: in CI that's on the Windows disk, which is slow to write to from WSL
    with tempfile.TemporaryDirectory(prefix="rze-burn-") as folder:
        code = burn_under_gdb(burner, folder)
        if code is None:
            log("burn.py: gdb couldn't run the burner, so a crash would leave no evidence. It said:")
            print_file(os.path.join(folder, "gdb.log"))
            return shell_code(subprocess.run([burner, "-flushlog"], cwd=REPO_ROOT).returncode)

        print_file(os.path.join(folder, "burn.log"))
        if code > 128:
            log(f"burn.py: the burn crashed: {describe(code)}")
            print_file(os.path.join(folder, "gdb.log"))
            save_evidence(burner, folder, os.path.abspath(args.out), code)
        return code


if __name__ == "__main__":
    sys.exit(main())
