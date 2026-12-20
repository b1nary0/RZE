#!/usr/bin/env python3
"""RZE's version: read it, bump it before a push, and check that a push carries its bump.

    python3 Tools/version.py read     prints the version (0.10.0)
    python3 Tools/version.py bump     before a push: one version commit for the commits it will send
    python3 Tools/version.py check    the pre-push hook (Tools/git-hooks/pre-push): refs on stdin

The version lives in RZE/Engine/Src/EngineCore/Version.cpp, as three lines "constexpr int k_<part> = <number>;". A
commit that changes shipped behaviour carries the user's call as a line in its message, "Bump: minor" or "Bump: patch"
(.claude/workflow/linear.md, "The version"). Landing doesn't touch the version: a push does, once, by the largest call
among the commits it sends after the last version commit. Any minor: MINOR + 1 and PATCH 0. Only patch: PATCH + 1.

A version commit is any commit whose Version.cpp holds a higher version than its first parent's, so one made by hand
counts too. "bump" writes it; "check" refuses a push in which a call comes after the last version commit.
Standard library only."""
import os
import re
import subprocess
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION_CPP = "RZE/Engine/Src/EngineCore/Version.cpp"
HOOKS_PATH = "Tools/git-hooks"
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


def is_version_commit(commit, first_parent):
    if not first_parent:
        return False
    after, before = version_at(commit), version_at(first_parent)
    return after is not None and (before is None or after > before)


def commits(rev_args):
    """The commits rev-list gives for rev_args, oldest first: (hash, first parent, subject, call)."""
    hashes = git("rev-list", "--reverse", "--topo-order", *rev_args).stdout.split()
    result = []
    for commit in hashes:
        fields = git("log", "-1", "--format=%P%x00%s%x00%(trailers:key=Bump,valueonly,separator=%x2C)", commit)
        parents, subject, calls = fields.stdout.rstrip("\n").split("\x00")
        call = "none"
        for value in filter(None, (value.strip().lower() for value in calls.split(","))):
            if value not in CALLS:
                raise VersionError(f"{commit[:8]} {subject}: 'Bump: {value}' isn't minor, patch or none")
            call = max(call, value, key=CALLS.index)
        first_parent = parents.split()[0] if parents.split() else ""
        result.append((commit, first_parent, subject, call))
    return result


def unbumped(rev_args):
    """The commits with a call after the last version commit in rev_args, and the last version commit (or None)."""
    pending, last_version = [], None
    for commit, first_parent, subject, call in commits(rev_args):
        if is_version_commit(commit, first_parent):
            pending, last_version = [], (commit, subject)
        elif call != "none":
            pending.append((commit, subject, call))
    return pending, last_version


def push_range():
    """The rev-list arguments for what the current branch's next push sends."""
    upstream = git("rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{upstream}", check=False)
    if upstream.returncode == 0:
        return [f"{upstream.stdout.strip()}..HEAD"]
    return ["HEAD", "--not", "--remotes"]


def command_read():
    with open(os.path.join(REPO_ROOT, VERSION_CPP), encoding="utf-8") as file:
        print(to_string(parse(file.read())))


def command_bump():
    if git("symbolic-ref", "-q", "HEAD", check=False).returncode != 0:
        raise VersionError("HEAD isn't on a branch: switch to the branch you'll push, then bump.")
    hooks = git("config", "--get", "core.hooksPath", check=False).stdout.strip()
    if hooks != HOOKS_PATH:
        raise VersionError(f"RZE's git hooks are off (core.hooksPath is '{hooks}'), so a push isn't checked. "
                           f"Run GenerateSolutions, or: git config core.hooksPath {HOOKS_PATH}")
    if git("status", "--porcelain", "--", VERSION_CPP).stdout.strip():
        raise VersionError(f"{VERSION_CPP} has uncommitted changes: commit or restore them first.")

    pending, last_version = unbumped(push_range())
    if not pending:
        if last_version:
            print(f"Already bumped: {last_version[0][:8]} {last_version[1]}")
        else:
            print("No bump: no commit to push carries a call.")
        return

    call = max((commit_call for _, _, commit_call in pending), key=CALLS.index)
    path = os.path.join(REPO_ROOT, VERSION_CPP)
    with open(path, encoding="utf-8", newline="") as file:
        text = file.read()
    old = parse(text)
    new = bumped(old, call)
    with open(path, "w", encoding="utf-8", newline="") as file:
        file.write(with_numbers(text, new))

    lines = [f"Version: {to_string(new)}", "",
             f"The bump for the commits this push carries, by the largest call ({call}):"]
    lines += [f"- {commit[:8]} {subject} ({commit_call})" for commit, subject, commit_call in pending]
    git("commit", "-q", "-m", "\n".join(lines), "--", VERSION_CPP)
    head = git("rev-parse", "--short", "HEAD").stdout.strip()
    print(f"{to_string(old)} -> {to_string(new)} ({call}, from {len(pending)} commit(s)): {head} Version: "
          f"{to_string(new)}")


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
        pending, _ = unbumped(rev_args)
        if pending:
            refused.append((remote_ref, pending))

    if not refused:
        return 0
    print("RZE: this push carries version calls with no version commit after them:", file=sys.stderr)
    for remote_ref, pending in refused:
        for commit, subject, call in pending:
            print(f"  {commit[:8]} {subject} (Bump: {call})", file=sys.stderr)
    print("Run 'python3 Tools/version.py bump' on the branch, then push again.", file=sys.stderr)
    return 1


def main():
    command = sys.argv[1] if len(sys.argv) > 1 else ""
    try:
        if command == "read":
            command_read()
        elif command == "bump":
            command_bump()
        elif command == "check":
            # git runs pre-push as: pre-push <remote name> <remote url>
            return command_check(sys.argv[2] if len(sys.argv) > 2 else "origin")
        else:
            print(__doc__.split("\n\n")[1], file=sys.stderr)
            return 2
    except (VersionError, OSError) as error:
        print(f"version.py {command}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
