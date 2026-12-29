#!/usr/bin/env python3
"""A repository's version: read it, set it at each landing, and check that a push carries it.

    read                          prints the version (0.10.0)
    sync [--base <branch>] [--amend]
                                  sets the pending version (`rz-workflow lane land` does this at each landing)
    check                         for a pre-push hook: refs on stdin
    merge <base> <ours> <theirs>  for git's merge driver on the version's file: keeps the higher version

Where the version is, in .claude/workflow/config.json:

    "version": {"file": "src/app/__init__.py",
                "pattern": "^__version__ = \\"(?P<major>\\\\d+)\\\\.(?P<minor>\\\\d+)\\\\.(?P<patch>\\\\d+)\\"$"}

The pattern is a regular expression that matches the file once, with those three groups; ^ and $ match at each line.
Optional: "hooks", the folder of the repository's git hooks, if one runs check; "copy", where the repository keeps a copy
of this script, for hooks and builds that run without the plugin.

A commit that changes what's shipped carries its bump as a line in its message, "Bump: minor" or "Bump: patch" (the
commit skill). The pending version is the upstream's version, bumped by the largest of those among the commits not
pushed yet: any minor is MINOR + 1 and PATCH 0, only patch is PATCH + 1. So numbers move once per push, however many
landings wait for it (fix, fix: 0.10.2; fix, feature: 0.11.0), and a local build shows the version it will publish as.

"sync" writes the pending version when the file is below it, and never lowers it (a version set higher by hand stands).
The upstream is <branch>'s with --base (a lane's branch has none of its own), else the current branch's, else the
commits already on a remote. With --amend the change goes into HEAD, the landing commit (never one that's already
pushed); without it, into a commit of its own. "check" refuses a push whose tip is below its pending version. "merge"
keeps the higher of the two versions when a rebase or merge meets two changes to it, and merges the rest of the file as
git would.

This file runs by itself, without the rest of the plugin, and needs only Python. Don't edit a repository's copy: change
the plugin's, then copy it. `rz-workflow doctor` reports a copy that differs."""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

CONFIG = Path(".claude", "workflow", "config.json")
PARTS = ("major", "minor", "patch")
BUMPS = ("none", "patch", "minor")  # in order of size
NO_COMMIT = "0" * 40


class VersionError(Exception):
    pass


def to_string(numbers):
    return ".".join(str(number) for number in numbers)


def bumped(numbers, bump):
    major, minor, patch = numbers
    if bump == "minor":
        return (major, minor + 1, 0)
    if bump == "patch":
        return (major, minor, patch + 1)
    return numbers


def largest(bumps):
    return max((bump for _, _, bump in bumps), key=BUMPS.index, default="none")


class Version:
    """The version of the checkout or worktree at top."""

    def __init__(self, top, config):
        where = f"'version' in {CONFIG.as_posix()}"
        self.top = Path(top)
        if not isinstance(config, dict) or set(config) - {"file", "pattern", "hooks", "copy"} or not all(
                isinstance(value, str) and value for value in config.values()):
            raise VersionError(f"{where} is an object with 'file' and 'pattern', and maybe 'hooks' and 'copy'")
        if not {"file", "pattern"} <= set(config):
            raise VersionError(f"{where} needs 'file' and 'pattern'")
        self.file, self.hooks = config["file"], config.get("hooks", "")
        try:
            self.pattern = re.compile(config["pattern"], re.MULTILINE)
        except re.error as error:
            raise VersionError(f"{where}: the pattern isn't a regular expression: {error}")
        if set(self.pattern.groupindex) != set(PARTS):
            raise VersionError(f"{where}: the pattern needs the groups {', '.join(PARTS)}")

    def git(self, *args, check=True):
        result = subprocess.run(["git", *args], cwd=self.top, capture_output=True, text=True, encoding="utf-8")
        if check and result.returncode != 0:
            raise VersionError(f"git {' '.join(args)} failed: {result.stderr.strip()}")
        return result

    # The file

    def match(self, text):
        """text has no Windows line ends: $ doesn't match before one."""
        found = list(self.pattern.finditer(text))
        if len(found) != 1:
            raise VersionError(f"the version's pattern matches {self.file} {len(found)} times, not once")
        return found[0]

    def parse(self, text):
        """The version (major, minor, patch) in the file's text. VersionError unless it's there once."""
        match = self.match(text.replace("\r\n", "\n"))
        return tuple(int(match[part]) for part in PARTS)

    def with_numbers(self, text, numbers):
        """The file's text with its three numbers replaced, and its line ends as they were."""
        ends = iter(re.findall(r"\r?\n", text))
        text = text.replace("\r\n", "\n")
        match = self.match(text)
        spans = sorted((match.span(part), number) for part, number in zip(PARTS, numbers))
        for (start, end), number in reversed(spans):
            text = f"{text[:start]}{number}{text[end:]}"
        return re.sub("\n", lambda _: next(ends), text)

    def read(self):
        return self.parse((self.top / self.file).read_text(encoding="utf-8"))

    def at(self, commit):
        """The version in a commit, or None where it has none (before the version existed)."""
        result = self.git("show", f"{commit}:{self.file}", check=False)
        if result.returncode != 0:
            return None
        try:
            return self.parse(result.stdout)
        except VersionError:
            return None

    # The commits not pushed yet

    def bumps(self, rev_args):
        """The commits with a bump among those rev-list gives for rev_args, oldest first: (hash, subject, bump)."""
        result = []
        log_format = "--format=%H%x00%s%x00%(trailers:key=Bump,valueonly,separator=%x2C)%x00"
        fields = self.git("log", "--reverse", "--topo-order", log_format, *rev_args).stdout.split("\x00")
        for index in range(0, len(fields) - 2, 3):
            commit, subject, values = fields[index].strip(), fields[index + 1], fields[index + 2]
            bump = "none"
            for value in filter(None, (value.strip().lower() for value in values.split(","))):
                if value not in BUMPS:
                    raise VersionError(f"{commit[:8]} {subject}: 'Bump: {value}' isn't minor, patch or none")
                bump = max(bump, value, key=BUMPS.index)
            if bump != "none":
                result.append((commit, subject, bump))
        return result

    def upstream(self, rev_args):
        """The version already pushed: the highest among the commits rev_args stops at (its boundary). None if there's
        nothing pushed to count from."""
        lines = self.git("rev-list", "--boundary", *rev_args).stdout.split()
        versions = [self.at(line[1:]) for line in lines if line.startswith("-")]
        return max((version for version in versions if version is not None), default=None)

    def pending(self, rev_args):
        """(the upstream's version, the pending version, the commits with a bump), for the unpushed commits rev_args
        gives. The versions are None when there's nothing pushed to count from."""
        upstream, bumps = self.upstream(rev_args), self.bumps(rev_args)
        return upstream, None if upstream is None else bumped(upstream, largest(bumps)), bumps

    def unpushed(self, base=None):
        """The rev-list arguments for the commits on HEAD (and base) not pushed yet, counted from base's upstream (or
        HEAD's)."""
        found = self.git("rev-parse", "--abbrev-ref", "--symbolic-full-name", f"{base or 'HEAD'}@{{upstream}}", check=False)
        if found.returncode == 0:
            return ["HEAD", *([base] if base else []), f"^{found.stdout.strip()}"]
        if base:
            raise VersionError(f"{base} has no upstream to count the version from")
        return ["HEAD", "--not", "--remotes"]

    # The commands

    def notes(self):
        """What isn't set up in this clone, though the repository has it."""
        if self.hooks:
            now = self.git("config", "--get", "core.hooksPath", check=False).stdout.strip()
            if now != self.hooks:
                yield (f"the repository's git hooks are off (core.hooksPath is '{now}'), so pushes aren't checked: "
                       f"git config core.hooksPath {self.hooks}")
        driver = self.git("check-attr", "merge", "--", self.file).stdout.strip().rpartition(": ")[2]
        if driver not in ("unspecified", "set", "unset", "") and not self.git(
                "config", "--get", f"merge.{driver}.driver", check=False).stdout.strip():
            yield f"the merge driver for {self.file} ({driver}) isn't set up, so a rebase after a sync can conflict on it"

    def sync(self, base=None, amend=False):
        """Sets the pending version, and returns a line that says what happened."""
        if self.git("symbolic-ref", "-q", "HEAD", check=False).returncode != 0:
            raise VersionError("HEAD isn't on a branch: switch to the branch that lands or will be pushed, then sync")
        if self.git("status", "--porcelain", "--", self.file).stdout.strip():
            raise VersionError(f"{self.file} has uncommitted changes: commit or restore them first")
        upstream, target, bumps = self.pending(self.unpushed(base))
        current = self.at("HEAD")
        if current is None:
            raise VersionError(f"HEAD has no version in {self.file}")
        if target is None:
            return f"stays {to_string(current)}: nothing pushed to count from"
        why = f"{to_string(upstream)} + {largest(bumps)}, from {len(bumps)} unpushed commit(s) with a bump"
        if current >= target:
            return f"stays {to_string(current)} ({'above' if current > target else 'it is'} the pending version: {why})"
        if amend and self.git("branch", "-r", "--contains", "HEAD").stdout.strip():
            raise VersionError("HEAD is already on a remote, so it can't be amended: sync without --amend")

        path = self.top / self.file
        with open(path, encoding="utf-8", newline="") as file:      # keeps the file's line ends
            text = file.read()
        with open(path, "w", encoding="utf-8", newline="") as file:
            file.write(self.with_numbers(text, target))
        if amend:
            self.git("commit", "-q", "--amend", "--no-edit", "--no-verify", "--", self.file)
        else:
            lines = [f"Version: {to_string(target)}", "",
                     f"The pending version: {to_string(upstream)} + the largest unpushed bump ({largest(bumps)}), from:"]
            lines += [f"- {commit[:8]} {subject} ({bump})" for commit, subject, bump in bumps]
            self.git("commit", "-q", "--no-verify", "-m", "\n".join(lines), "--", self.file)
        head = self.git("log", "-1", "--format=%h %s").stdout.strip()
        return f"{to_string(current)} -> {to_string(target)} ({why}), {'in' if amend else 'as'} {head}"

    def merge(self, base_path, ours_path, theirs_path):
        """git's merge driver (%O %A %B): writes the result to ours_path. True if there was no conflict."""
        texts = {}
        for path in (base_path, ours_path, theirs_path):
            with open(path, encoding="utf-8", newline="") as file:
                texts[path] = file.read()
        try:
            higher = max(self.parse(texts[ours_path]), self.parse(texts[theirs_path]))
        except VersionError:
            higher = None   # a side without a version: an ordinary merge
        if higher is not None:
            for path, text in texts.items():
                try:
                    text = self.with_numbers(text, higher)
                except VersionError:
                    pass
                with open(path, "w", encoding="utf-8", newline="") as file:
                    file.write(text)
        # The rest of the file: git's own three-way merge, in place in ours_path
        return subprocess.run(["git", "merge-file", "-L", "ours", "-L", "base", "-L", "theirs",
                               ours_path, base_path, theirs_path], capture_output=True).returncode == 0

    def check(self, remote, lines):
        """What's wrong with a push, as lines to print. A pre-push hook gets '<local ref> <local hash> <remote ref>
        <remote hash>' for each ref."""
        wrong = []
        for fields in filter(lambda fields: len(fields) == 4, map(str.split, lines)):
            _, local, remote_ref, remote_hash = fields
            if local == NO_COMMIT or not remote_ref.startswith("refs/heads/"):
                continue    # a deletion, or a tag (its commits were checked when their branch was pushed)
            known = remote_hash != NO_COMMIT and self.git(
                "cat-file", "-e", f"{remote_hash}^{{commit}}", check=False).returncode == 0
            rev_args = [f"{remote_hash}..{local}"] if known else [local, "--not", f"--remotes={remote}"]
            upstream, target, bumps = self.pending(rev_args)
            tip = self.at(local)
            if target is not None and (tip is None or tip < target):
                wrong.append(f"{remote_ref.removeprefix('refs/heads/')} needs version {to_string(target)} "
                             f"({to_string(upstream)} + {largest(bumps)}), but carries "
                             f"{to_string(tip) if tip else 'none'}:")
                wrong += [f"  {commit[:8]} {subject} (Bump: {bump})" for commit, subject, bump in bumps]
        return wrong


def load(top):
    """The version of the checkout or worktree at top, or None if its config.json names none."""
    try:
        config = json.loads((Path(top) / CONFIG).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise VersionError(f"can't read {CONFIG.as_posix()}: {error}")
    return Version(top, config["version"]) if "version" in config else None


def main(arguments, top, name="version.py"):
    parser = argparse.ArgumentParser(prog=name, description="The repository's version.")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("read", help="print the version")
    sync = commands.add_parser("sync", help="set the pending version (each landing does this)")
    sync.add_argument("--base", help="count from this branch's upstream (a lane's base)")
    sync.add_argument("--amend", action="store_true", help="put the change into HEAD, the landing commit")
    check = commands.add_parser("check", help="for a pre-push hook: refs on stdin")
    # git runs pre-push as: pre-push <remote name> <remote url>
    check.add_argument("remote", nargs="?", default="origin")
    check.add_argument("url", nargs="?")
    merge = commands.add_parser("merge", help="for git's merge driver: <base> <ours> <theirs>")
    merge.add_argument("paths", nargs=3)
    args = parser.parse_args(arguments)
    try:
        version = load(top)
        if version is None:
            raise VersionError(f"{CONFIG.as_posix()} has no 'version'")
        if args.command == "read":
            print(to_string(version.read()))
        elif args.command == "sync":
            for note in version.notes():
                print(f"Note: {note}", file=sys.stderr)
            print(version.sync(args.base, args.amend))
        elif args.command == "merge":
            return 0 if version.merge(*args.paths) else 1
        else:
            wrong = version.check(args.remote, sys.stdin.read().splitlines())
            if wrong:
                print("\n".join([*wrong, f"Run '{name} sync' on the branch, then push again."]), file=sys.stderr)
                return 1
    except (VersionError, OSError) as error:
        print(f"{name} {args.command}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    # A repository's copy: it belongs to the checkout it's in, whatever folder it's run from
    here = Path(__file__).resolve()
    own = next((folder for folder in here.parents if (folder / CONFIG).is_file()), None)
    if own is None:
        sys.exit(f"{here} isn't in a repository with {CONFIG.as_posix()}")
    sys.exit(main(sys.argv[1:], own, f"python3 {here.relative_to(own).as_posix()}"))
