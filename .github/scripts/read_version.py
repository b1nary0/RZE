#!/usr/bin/env python3
"""Reads RZE's version from RZE/Engine/Src/EngineCore/Version.cpp, for CI's artifact names, with Tools/version.py's
parser (the one each landing's sync uses).

    python3 .github/scripts/read_version.py

Prints the version (0.9.0) and, on GitHub, sets RZE_VERSION for the job's later steps. Fails (exit code 1) if any of
k_major, k_minor, k_patch is missing or there twice, so a changed Version.cpp breaks the build rather than the names.
Standard library only."""
import os
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO_ROOT, "Tools"))
import version  # noqa: E402 (Tools/version.py)

VERSION_CPP = os.path.join(REPO_ROOT, version.VERSION_CPP)


def fail(message):
    print(f"::error file=RZE/Engine/Src/EngineCore/Version.cpp::{message}")
    sys.exit(1)


def main():
    try:
        with open(VERSION_CPP, encoding="utf-8") as file:
            text = file.read()
    except OSError as error:
        fail(f"Can't read the version: {error}")

    try:
        version_string = version.to_string(version.parse(text))
    except version.VersionError as error:
        fail(str(error))

    print(version_string)
    github_env = os.environ.get("GITHUB_ENV")
    if github_env:
        with open(github_env, "a", encoding="utf-8") as file:
            file.write(f"RZE_VERSION={version_string}\n")


if __name__ == "__main__":
    main()
