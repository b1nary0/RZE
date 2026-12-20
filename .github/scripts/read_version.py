#!/usr/bin/env python3
"""Reads RZE's version from RZE/Engine/Src/EngineCore/Version.cpp, for CI's artifact names.

    python3 .github/scripts/read_version.py

Prints the version (0.9.0) and, on GitHub, sets RZE_VERSION for the job's later steps. Fails (exit code 1) if any of
k_major, k_minor, k_patch is missing or there twice, so a changed Version.cpp breaks the build rather than the names.
Standard library only."""
import os
import re
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VERSION_CPP = os.path.join(REPO_ROOT, "RZE", "Engine", "Src", "EngineCore", "Version.cpp")
PARTS = ("major", "minor", "patch")


def fail(message):
    print(f"::error file=RZE/Engine/Src/EngineCore/Version.cpp::{message}")
    sys.exit(1)


def main():
    try:
        with open(VERSION_CPP, encoding="utf-8") as file:
            text = file.read()
    except OSError as error:
        fail(f"Can't read the version: {error}")

    numbers = []
    for part in PARTS:
        found = re.findall(rf"^\s*constexpr int k_{part} = (\d+);", text, re.MULTILINE)
        if len(found) != 1:
            fail(f"Expected one line 'constexpr int k_{part} = <number>;', found {len(found)}")
        numbers.append(str(int(found[0])))

    version = ".".join(numbers)
    print(version)
    github_env = os.environ.get("GITHUB_ENV")
    if github_env:
        with open(github_env, "a", encoding="utf-8") as file:
            file.write(f"RZE_VERSION={version}\n")


if __name__ == "__main__":
    main()
