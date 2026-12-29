#!/bin/bash
# One step of the Jenkinsfile's Linux stage, run in WSL (FedoraLinux-45, as builder).
#   linux.sh <step> <configuration> <results folder> <commit>
# Builds in a clone of its own on the Linux file system ($HOME/jenkins/RZE), checked out at the commit the job's
# Windows checkout has: building on /mnt/c is much slower. Results go to the path given, under /mnt/c.
set -eu
STEP="$1"; CONFIG="$2"; RESULTS="$3"; COMMIT="$4"
REPO="$HOME/jenkins/RZE"
if [ "$STEP" = generate ]; then
    if [ ! -d "$REPO/.git" ]; then
        mkdir -p "$HOME/jenkins"
        git clone --quiet https://github.com/b1nary0/RZE.git "$REPO"
    fi
    cd "$REPO"
    git fetch --quiet --prune origin
    git checkout --quiet --force --detach "$COMMIT"
    git clean -ffdxq
    cd RZE
    exec ./GenerateSolutions.sh
fi
cd "$REPO"
case "$STEP" in
    build) exec make -C RZE config="$CONFIG" -j"$(nproc)" ;;
    unittests)
        # The "Real device" tests need a display, as the smoke test does
        export SDL_VIDEO_DRIVER=x11
        exec xvfb-run -a -s "-screen 0 1920x1080x24" "./RZE/_build/$CONFIG/UnitTests" --reporters=junit --out="$RESULTS/unittests.xml" ;;
    burn) exec python3 .ci/scripts/burn.py --config "$CONFIG" --out "$RESULTS/burn" ;;
    smoke)
        export SDL_VIDEO_DRIVER=x11
        exec xvfb-run -a -s "-screen 0 1920x1080x24" python3 .ci/scripts/editor_smoke.py --config "$CONFIG" --out "$RESULTS/smoke" ;;
    package)
        # As on Windows. The debug information is inside the programs themselves
        set -o pipefail
        FOLDERS=()
        for config in ${CONFIG//,/ }; do FOLDERS+=("RZE/_build/$config"); done
        mkdir -p "$(dirname "$RESULTS")"
        tar -c --exclude='RZE/_build/*.a' --exclude='RZE/_build/*.log' "${FOLDERS[@]}" RZE/Assets RZE/Config RZE/ProjectData RZE/logo.png | gzip -1 > "$RESULTS" ;;
    *) echo "Unknown step $STEP" >&2; exit 2 ;;
esac
