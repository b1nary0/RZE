#!/usr/bin/env bash
# Generates the Linux Makefiles: Makefile (the build), RZE.make (the same build, one project after another), and one
# .make per project in its _project folder. Run it again after adding or removing a source file. Then build with:
# make config=debug -j"$(nproc)" (or release, retail)
# Needs .NET 8 or later (the bundled Sharpmake 1.9.1 targets .NET 8 and rolls forward onto newer runtimes).
set -euo pipefail
cd "$(dirname "$0")"

# RZE's git hooks (Tools/git-hooks: the version check before a push) and Version.cpp's merge driver (keeps the higher
# version), in this clone's own config. Only at the top of a git checkout (not a source copy inside another
# repository) and not on CI (CI set, as most CI systems and RZE's Jenkinsfile do). A core.hooksPath set to another
# folder is left alone, with a warning.
if [ -z "${CI:-}" ] && command -v git >/dev/null 2>&1 \
    && cdup=$(git -C .. rev-parse --show-cdup 2>/dev/null) && [ -z "$cdup" ]; then
    hooks=$(git -C .. config --get core.hooksPath || true)
    if [ -z "$hooks" ]; then
        git -C .. config core.hooksPath Tools/git-hooks
        echo "Git hooks: on (core.hooksPath = Tools/git-hooks)"
    elif [ "$hooks" != "Tools/git-hooks" ]; then
        echo "Git hooks: core.hooksPath is '$hooks', so RZE's (Tools/git-hooks) are off." \
            "Set it to Tools/git-hooks to turn them on." >&2
    fi
    if [ "$(git -C .. config --get merge.rze-version.driver || true)" != "sh Tools/version-merge.sh %O %A %B" ]; then
        git -C .. config merge.rze-version.name "RZE's version: keeps the higher"
        git -C .. config merge.rze-version.driver "sh Tools/version-merge.sh %O %A %B"
        echo "Version.cpp merge driver: on (merge.rze-version)"
    fi
fi

exec dotnet ../Tools/Sharpmake/Sharpmake.Application.dll "/sources('RZE.sharpmake.cs')"
