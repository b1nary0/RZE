#!/usr/bin/env python3
"""RZE's version: read it, set it at each landing, and check that a push carries it.

    python3 Tools/version.py read                          prints the version (0.10.0)
    python3 Tools/version.py sync [--base <branch>] [--amend]
                                                           sets the pending version (each landing runs this)
    python3 Tools/version.py check                         the pre-push hook (Tools/git-hooks/pre-push): refs on stdin
    python3 Tools/version.py merge <base> <ours> <theirs>  git's merge driver for Version.cpp (Tools/version-merge.sh)

The version lives in RZE/Engine/Src/EngineCore/Version.cpp, as three lines "constexpr int k_<part> = <number>;". A
commit that changes shipped behaviour carries the user's call as a line in its message, "Bump: minor" or "Bump: patch"
(.claude/workflow/linear.md, "The version").

The pending version is the upstream's version, bumped by the largest call among the commits not pushed yet: any minor
is MINOR + 1 and PATCH 0, only patch is PATCH + 1. So numbers move once per push, however many landings wait for it
(fix, fix: 0.10.2; fix, feature: 0.11.0), and a local build shows the version it will publish as.

"sync" writes the pending version when Version.cpp is below it, and never lowers it (a version set higher by hand
stands). The upstream is <branch>'s with --base (a lane's branch has none of its own), else the current branch's, else
the commits already on a remote. With --amend the change goes into HEAD, the landing commit (never one that's already
pushed); without it, into a commit of its own. "check" refuses a push whose tip is below its pending version.
"merge" keeps the higher of the two versions when a rebase or merge meets two changes to Version.cpp (a lane that
synced, then had its base move), and merges the rest of the file as git would.
Standard library only."""
import argparse
import os
import re
import subprocess
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION_CPP = "RZE/Engine/Src/EngineCore/Version.cpp"
HOOKS_PATH = "Tools/git-hooks"
MERGE_DRIVER = "rze-version"  # .gitattributes: RZE/Engine/Src/EngineCore/Version.cpp merge=rze-version
PARTS = ("major", "minor", "patch")
CALLS = ("none", "patch", "minor")  # in order of size
NO_COMMIT = "0" * 40


class VersionError(Exception):
    pass


def part_pattern(part):
    return re.compile(rf"^(\s*constexpr int k_{part} = )(\d+);", re.MULTILINE)


def parse(text):
    """The version (major, minor, patch) in the text of a Version.cpp. VersionError unless each part is there once."""
    numbers = []
    for part in PARTS:
        found = part_pattern(part).findall(text)
        if len(found) != 1:
            raise VersionError(f"Expected one line 'constexpr int k_{part} = <number>;' in {VERSION_CPP}, "
                               f"found {len(found)}")
        numbers.append(int(found[0][1]))
    return tuple(numbers)


def with_numbers(text, numbers):
    """The text of a Version.cpp with its three numbers replaced."""
    parse(text)
    for part, number in zip(PARTS, numbers):
        text = part_pattern(part).sub(lambda match: f"{match.group(1)}{number};", text, count=1)
    return text


def to_string(numbers):
    return ".".join(str(number) for number in numbers)


def bumped(numbers, call):
    major, minor, patch = numbers
    if call == "minor":
        return (major, minor + 1, 0)
    if call == "patch":
        return (major, minor, patch + 1)
    return numbers


def git(*args, check=True):
    result = subprocess.run(["git", *args], cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8")
    if check and result.returncode != 0:
        raise VersionError(f"git {' '.join(args)} failed: {result.stderr.strip()}")
    return result


def version_at(commit):
    """The version in a commit's Version.cpp, or None where it has none (before the version existed)."""
    result = git("show", f"{commit}:{VERSION_CPP}", check=False)
    if result.returncode != 0:
        return None
    try:
        return parse(result.stdout)
    except VersionError:
        return None


def calls(rev_args):
    """The commits with a call among those rev-list gives for rev_args, oldest first: (hash, subject, call)."""
    result = []
    log_format = "--format=%H%x00%s%x00%(trailers:key=Bump,valueonly,separator=%x2C)%x00"
    log = git("log", "--reverse", "--topo-order", log_format, *rev_args).stdout
    fields = log.split("\x00")
    for index in range(0, len(fields) - 2, 3):
        commit, subject, values = fields[index].strip(), fields[index + 1], fields[index + 2]
        call = "none"
        for value in filter(None, (value.strip().lower() for value in values.split(","))):
            if value not in CALLS:
                raise VersionError(f"{commit[:8]} {subject}: 'Bump: {value}' isn't minor, patch or none")
            call = max(call, value, key=CALLS.index)
        if call != "none":
            result.append((commit, subject, call))
    return result


def upstream_version(rev_args):
    """The version already pushed: the highest among the commits rev_args stops at (its boundary). None if there's
    nothing pushed to count from."""
    boundary = [line[1:] for line in git("rev-list", "--boundary", *rev_args).stdout.split() if line.startswith("-")]
    versions = [version for version in map(version_at, boundary) if version is not None]
    return max(versions) if versions else None


def pending(rev_args):
    """(the upstream's version, the pending version, the commits with a call), for the unpushed commits rev_args
    gives. The versions are None when there's no upstream to count from."""
    upstream = upstream_version(rev_args)
    with_calls = calls(rev_args)
    if upstream is None:
        return None, None, with_calls
    largest = max((call for _, _, call in with_calls), key=CALLS.index, default="none")
    return upstream, bumped(upstream, largest), with_calls


def unpushed_range(base):
    """The rev-list arguments for the commits on HEAD not pushed yet, counted from base's upstream (or HEAD's)."""
    branch = base if base else "HEAD"
    upstream = git("rev-parse", "--abbrev-ref", "--symbolic-full-name", f"{branch}@{{upstream}}", check=False)
    if upstream.returncode == 0:
        return [f"{upstream.stdout.strip()}..HEAD"]
    if base:
        raise VersionError(f"{base} has no upstream to count the version from.")
    return ["HEAD", "--not", "--remotes"]


def command_read():
    with open(os.path.join(REPO_ROOT, VERSION_CPP), encoding="utf-8") as file:
        print(to_string(parse(file.read())))


def command_sync(base, amend):
    if git("symbolic-ref", "-q", "HEAD", check=False).returncode != 0:
        raise VersionError("HEAD isn't on a branch: switch to the branch that lands or will be pushed, then sync.")
    if git("status", "--porcelain", "--", VERSION_CPP).stdout.strip():
        raise VersionError(f"{VERSION_CPP} has uncommitted changes: commit or restore them first.")
    hooks = git("config", "--get", "core.hooksPath", check=False).stdout.strip()
    if hooks != HOOKS_PATH:
        print(f"Note: RZE's git hooks are off (core.hooksPath is '{hooks}'), so pushes aren't checked. Run "
              f"GenerateSolutions, or: git config core.hooksPath {HOOKS_PATH}", file=sys.stderr)
    if not git("config", "--get", f"merge.{MERGE_DRIVER}.driver", check=False).stdout.strip():
        print(f"Note: RZE's merge driver for {VERSION_CPP} is off, so a rebase after a sync can conflict on it. Run "
              f"GenerateSolutions to turn it on.", file=sys.stderr)

    rev_args = unpushed_range(base)
    upstream, target, with_calls = pending(rev_args)
    current = version_at("HEAD")
    if current is None:
        raise VersionError(f"HEAD has no readable {VERSION_CPP}.")
    if target is None:
        print(f"Stays {to_string(current)}: nothing pushed to count from.")
        return
    if current >= target:
        why = "above the pending version" if current > target else "the pending version"
        print(f"Stays {to_string(current)} ({why}: {to_string(upstream)} + "
              f"{max((call for _, _, call in with_calls), key=CALLS.index, default='none')}, "
              f"{len(with_calls)} unpushed call(s)).")
        return

    path = os.path.join(REPO_ROOT, VERSION_CPP)
    with open(path, encoding="utf-8", newline="") as file:
        text = file.read()
    with open(path, "w", encoding="utf-8", newline="") as file:
        file.write(with_numbers(text, target))

    largest = max((call for _, _, call in with_calls), key=CALLS.index)
    if amend:
        if git("branch", "-r", "--contains", "HEAD").stdout.strip():
            git("checkout", "-q", "--", VERSION_CPP)
            raise VersionError("HEAD is already on a remote, so it can't be amended: sync without --amend.")
        git("commit", "-q", "--amend", "--no-edit", "--no-verify", "--", VERSION_CPP)
        where = "in"
    else:
        lines = [f"Version: {to_string(target)}", "",
                 f"The pending version: {to_string(upstream)} + the largest unpushed call ({largest}), from:"]
        lines += [f"- {commit[:8]} {subject} ({call})" for commit, subject, call in with_calls]
        git("commit", "-q", "--no-verify", "-m", "\n".join(lines), "--", VERSION_CPP)
        where = "as"
    head = git("log", "-1", "--format=%h %s").stdout.strip()
    print(f"{to_string(current)} -> {to_string(target)} ({to_string(upstream)} + {largest}, "
          f"{len(with_calls)} unpushed call(s)), {where} {head}")


def command_merge(base_path, ours_path, theirs_path):
    """git's merge driver (%O %A %B): writes the result to ours_path; returns the number of conflicts (0: clean)."""
    texts = {}
    for name, path in (("base", base_path), ("ours", ours_path), ("theirs", theirs_path)):
        with open(path, encoding="utf-8", newline="") as file:
            texts[name] = file.read()
    try:
        higher = max(parse(texts["ours"]), parse(texts["theirs"]))
    except VersionError:
        higher = None  # a side without the three lines: an ordinary merge
    if higher is not None:
        for name in texts:
            try:
                texts[name] = with_numbers(texts[name], higher)
            except VersionError:
                pass
        for name, path in (("base", base_path), ("theirs", theirs_path)):
            with open(path, "w", encoding="utf-8", newline="") as file:
                file.write(texts[name])
        with open(ours_path, "w", encoding="utf-8", newline="") as file:
            file.write(texts["ours"])
    # The rest of the file: git's own three-way merge, in place in ours_path
    result = subprocess.run(["git", "merge-file", "-L", "ours", "-L", "base", "-L", "theirs",
                             ours_path, base_path, theirs_path], capture_output=True, text=True)
    return 1 if result.returncode != 0 else 0


def command_check(remote):
    """The pre-push hook: stdin has '<local ref> <local hash> <remote ref> <remote hash>' per ref pushed."""
    refused = []
    for line in sys.stdin.read().splitlines():
        fields = line.split()
        if len(fields) != 4:
            continue
        local_ref, local, remote_ref, remote_hash = fields
        if local == NO_COMMIT or not remote_ref.startswith("refs/heads/"):
            continue  # a deletion, or a tag (its commits were checked when their branch was pushed)
        known = (remote_hash != NO_COMMIT
                 and git("cat-file", "-e", f"{remote_hash}^{{commit}}", check=False).returncode == 0)
        rev_args = [f"{remote_hash}..{local}"] if known else [local, "--not", f"--remotes={remote}"]
        upstream, target, with_calls = pending(rev_args)
        tip = version_at(local)
        if target is not None and (tip is None or tip < target):
            refused.append((remote_ref, upstream, target, tip, with_calls))

    if not refused:
        return 0
    for remote_ref, upstream, target, tip, with_calls in refused:
        largest = max((call for _, _, call in with_calls), key=CALLS.index)
        print(f"RZE: {remote_ref.removeprefix('refs/heads/')} needs version {to_string(target)} "
              f"({to_string(upstream)} + {largest}), but carries {to_string(tip) if tip else 'none'}:",
              file=sys.stderr)
        for commit, subject, call in with_calls:
            print(f"  {commit[:8]} {subject} (Bump: {call})", file=sys.stderr)
    print("Run 'python3 Tools/version.py sync' on the branch, then push again.", file=sys.stderr)
    return 1


def main():
    parser = argparse.ArgumentParser(prog="version.py", description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("read", help="print the version")
    sync = commands.add_parser("sync", help="set the pending version (each landing runs this)")
    sync.add_argument("--base", help="count from this branch's upstream (a lane's base)")
    sync.add_argument("--amend", action="store_true", help="put the change into HEAD, the landing commit")
    check = commands.add_parser("check", help="the pre-push hook: refs on stdin")
    # git runs pre-push as: pre-push <remote name> <remote url>
    check.add_argument("remote", nargs="?", default="origin")
    check.add_argument("url", nargs="?")
    merge = commands.add_parser("merge", help="git's merge driver for Version.cpp: <base> <ours> <theirs>")
    merge.add_argument("paths", nargs=3)
    args = parser.parse_args()
    try:
        if args.command == "read":
            command_read()
        elif args.command == "sync":
            command_sync(args.base, args.amend)
        elif args.command == "merge":
            return command_merge(*args.paths)
        else:
            return command_check(args.remote)
    except (VersionError, OSError) as error:
        print(f"version.py {args.command}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
