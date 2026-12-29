"""A test run's progress, for the lane watch (lanes skill, "Test runs") and for the limits of `rz-workflow test`.

The shared workflow's starter file. A repository's test runner (lanes.testRuns in config.json) imports this and reports as it
goes. The watch shows it as the lane tab's progress bar and its "<ID> · <run>/<runs> · <percent>%" label. The limits
stop a run when no test has finished for too long, and name the test. Run on its own outside a lane, it does nothing, so
a runner works anywhere.

    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from test_progress import Progress, exit_code

    with Progress(total=tests_per_run * runs, runs=runs) as progress:
        for run in range(1, runs + 1):
            progress.start_run(run)
            ... progress.start_test(name) as each test starts, if the runner can tell ...
            ... progress.step(name=name) as each test finishes ...

A runner that starts its tests in a process of their own ends with sys.exit(exit_code(<that process's returncode>)), so
that a crash there is seen as one.

For the watch: <LANE_DIR>/progress/<LANE_NAME>.json, {"done", "total", "run", "runs", "pid", "test", "last"}, written at
most every 0.25 s (and at each run's start and at the end), and removed when the block ends. For the limits: the same in
the file that RZ_TEST_PROGRESS names, at every call, since the last one before a hang is the one that counts.
"""
import json
import os
import sys
import time
from pathlib import Path

RECORD = 1000   # bytes in the limits' file: always the same, so a shorter record leaves nothing of a longer one


def exit_code(returncode):
    """A process's returncode as this one's own exit code, so a crash stays recognisable: 128 + the signal, or on
    Windows the same code (sys.exit only takes a large one as a negative number)."""
    if sys.platform == "win32":
        return returncode - 2 ** 32 if returncode >= 2 ** 31 else returncode
    return 128 - returncode if returncode < 0 else returncode


class Progress:
    def __init__(self, total, runs=1):
        self.done, self.total, self.run, self.runs, self._last = 0, total, 1, runs, 0.0
        self.test, self.last = "", ""
        lane_dir, lane = os.environ.get("LANE_DIR"), os.environ.get("LANE_NAME")
        self.path = Path(lane_dir, "progress", f"{lane}.json") if lane_dir and lane else None
        self.limits = os.environ.get("RZ_TEST_PROGRESS")
        self._file = None

    def __enter__(self):
        if self.path:
            self.path.parent.mkdir(parents=True, exist_ok=True)
        if self.limits:
            self._file = open(self.limits, "wb", buffering=0)
        self.write(force=True)
        return self

    def __exit__(self, *exc):
        self.write(force=True)
        self.clear()
        if self._file:
            self._file.close()
            self._file = None
        return False

    def start_run(self, run):
        self.run = run
        self.write(force=True)

    def start_test(self, name):
        self.test = name
        self.write()

    def step(self, count=1, name=""):
        self.last, self.test = name or self.test, ""
        self.done += count
        self.write()

    def write(self, force=False):
        now = time.monotonic()
        lane = self.path is not None and (force or now - self._last >= 0.25)
        if not lane and self._file is None:
            return
        record = {"done": self.done, "total": self.total, "run": self.run, "runs": self.runs, "pid": os.getpid(),
                  "test": self.test[:200], "last": self.last[:200]}
        if self._file:
            # In place: on Windows a file can't be replaced while the limits read it
            text = json.dumps(record, ensure_ascii=False).encode("utf-8", "replace")
            if len(text) > RECORD:
                text = json.dumps({**record, "test": "", "last": ""}).encode()
            self._file.seek(0)
            self._file.write(text.ljust(RECORD))
        if lane:
            self._last = now
            tmp = self.path.with_suffix(".tmp")
            tmp.write_text(json.dumps(record))
            os.replace(tmp, self.path)

    def clear(self):
        if self.path:
            try:
                self.path.unlink()
            except FileNotFoundError:
                pass
