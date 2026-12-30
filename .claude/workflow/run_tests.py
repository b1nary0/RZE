#!/usr/bin/env python3
"""Run RZE's UnitTests (doctest) N times, reporting progress for the lane's tab.

From the worktree root, after the build (verify.md, stage 1):
    rz-workflow test --runs 1 [-v] [--config development] [TEST ...]

Each run starts RZE/_build/<config>/UnitTests (UnitTests.exe on Windows). It prints "start: <name>" as each
test case starts (TestStartListener.cpp), and so does this, so the last one names the test that's running.
--duration=true adds a "<seconds> s: <name>" line as each one finishes; those lines are counted. The
total comes from UnitTests --count. TESTs select test cases by name, as doctest's -tc does
(wildcards allowed, e.g. "*Undo*"), but a comma is part of the name. A TEST that matches nothing is an
error: doctest would run nothing and pass. Progress (test cases finished out of the total, across all
runs, and the run it's on) goes through the rz plugin's test_progress.py, which the lane watch
shows on the lane's tab; outside a lane it just runs the tests. Only `rz-workflow test` can start this. --duration=true makes doctest print a
header block (separator, file:line, "TEST CASE:") before every test case; without -v, a block is
printed only when it holds more than that (a failure, or the engine's own log lines), and the
duration lines are left out. Exit code 0 only if every run passed; a crash ends the runs at once.

The shared workflow's runners have one interface: --runs, -v and test names.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

from test_progress import Progress, exit_code  # the plugin's: `rz-workflow test` puts it on PYTHONPATH

STARTED = re.compile(r"^start: (.*)")  # TestStartListener.cpp: one line per test case, as it starts
FINISHED = re.compile(r"^\d+(\.\d+)? s: ")  # --duration=true: one line per finished test case
# doctest's per-case header lines; the location is "file:9:", or "file(9):" when built with MSVC
HEADER = re.compile(r"^(=+|\S+(:\d+|\(\d+\)):|TEST CASE:.*|\s*)$")
# On Windows doctest catches a crash, prints this and exits with 1, as for a failed test
CRASHED = re.compile(r"FATAL ERROR: test case CRASHED: (SIGSEGV)?")
COUNT = re.compile(r"passing the current filters: (\d+)")


def binary(config):
    name = "UnitTests.exe" if os.name == "nt" else "UnitTests"
    path = Path("RZE", "_build", config, name)
    if not path.is_file():
        sys.exit(f"{path} isn't there: run from the worktree root, after the build (verify.md, stage 1)")
    return str(path.resolve())


def name_filter(names):
    # doctest splits -tc at commas, except after a backslash
    escaped = [re.sub(r"(?<!\\),", r"\\,", name) for name in names]
    return ["-tc=" + ",".join(escaped)] if names else []


def count(exe, names):
    counted = subprocess.run([exe, "--count", *name_filter(names)], capture_output=True, text=True)
    match = COUNT.search(counted.stdout + counted.stderr)
    if not match:
        sys.exit(f"couldn't read the test count from {exe} --count")
    return int(match.group(1))


def has_more_than_header(block):
    return any(not HEADER.match(line.rstrip("\n")) for line in block)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--runs", type=int, default=1, help="how many times to run the tests")
    parser.add_argument("-v", "--verbose", action="store_true", help="also print each test case's duration line")
    parser.add_argument("--config", default="development", help="the build to run (default: development)")
    parser.add_argument("tests", nargs="*", metavar="TEST",
                        help="only test cases matching these names (doctest -tc); all without any")
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be at least 1")

    exe = binary(args.config)
    unmatched = [name for name in args.tests if not count(exe, [name])]
    if unmatched:
        sys.exit("no test case matches: " + "; ".join(unmatched))
    per_run = count(exe, args.tests)

    failed = []
    with Progress(total=per_run * args.runs, runs=args.runs) as progress:
        for run in range(1, args.runs + 1):
            progress.start_run(run)
            print(f"=== run {run} of {args.runs} ({per_run} test cases)", flush=True)
            proc = subprocess.Popen([exe, "--duration=true", *name_filter(args.tests)], stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True, errors="replace")
            block = []  # the current test case's lines, held until we know it has more than its header
            crash = None
            for line in proc.stdout:
                crash = crash or CRASHED.search(line)
                started = STARTED.match(line)
                if started:
                    progress.start_test(started.group(1).strip())
                    # What came since the last test case finished belongs before this one's name
                    if has_more_than_header(block):
                        sys.stdout.writelines(block)
                    block = []
                    sys.stdout.write(line)
                    sys.stdout.flush()
                elif FINISHED.match(line):
                    progress.step(name=FINISHED.sub("", line).strip())
                    if has_more_than_header(block):
                        sys.stdout.writelines(block)
                    if args.verbose:
                        sys.stdout.write(line)
                    block = []
                elif args.verbose:
                    sys.stdout.write(line)
                else:
                    block.append(line)
            sys.stdout.writelines(block)  # the summary after the last test case
            code = proc.wait()
            if code == 1 and crash:
                code = 0xC0000005 if crash.group(1) else 3  # an access violation's code, or abort's
            if code not in (0, 1):  # not doctest's own: it crashed, or something ended it
                sys.stdout.flush()
                sys.exit(exit_code(code))
            if code:
                failed.append(run)
    print(f"=== {args.runs - len(failed)} of {args.runs} runs passed"
          + (f"; failed: {', '.join(map(str, failed))}" if failed else ""), flush=True)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
