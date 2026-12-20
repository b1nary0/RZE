#!/bin/sh
# git's merge driver for RZE/Engine/Src/EngineCore/Version.cpp (.gitattributes: merge=rze-version), set up by
# GenerateSolutions as: merge.rze-version.driver = sh Tools/version-merge.sh %O %A %B
# Keeps the higher of the two versions and merges the rest of the file (Tools/version.py merge). Without Python it
# reports a conflict, so git stops for a person instead of guessing.
here=$(dirname "$0")
for python in python3 python; do
    # "$python -c ''" also skips Windows' python3 stub, which is on PATH but runs nothing
    if command -v "$python" >/dev/null 2>&1 && "$python" -c '' >/dev/null 2>&1; then
        exec "$python" "$here/version.py" merge "$@"
    fi
done
echo "RZE: no Python on PATH, so Version.cpp's merge driver can't run: resolve it by hand." >&2
exit 1
