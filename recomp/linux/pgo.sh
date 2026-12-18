#!/bin/sh
# Profile-guided optimisation for the arm64 build. Builds an instrumented binary, plays the game
# for ~2 minutes of game time in a container (software GL, scripted menu input and driving, see
# the key sequences below), merges the profile into linux/$GAME.profdata and rebuilds the package
# with it. Needs the game data:
#   DENGO_FINAL_DIR=<folder with cddata and perfect.exe> recomp/linux/pgo.sh
#   GAME=nonbiri DENGO_RYOJOHEN_DIR=<folder with cddata and nonbiri.exe> recomp/linux/pgo.sh
# Re-run after larger code changes (functions without profile data are simply not optimised by it).
set -e
here=$(cd "$(dirname "$0")" && pwd)
recomp=$(dirname "$here")
root=$(dirname "$recomp")
. "$recomp/game.sh"
if [ "$GAME" = nonbiri ]; then
    game=${DENGO_RYOJOHEN_DIR:?set DENGO_RYOJOHEN_DIR to the Ryojohen installation}
    keys=; ms=10000
    while [ "$ms" -le 76000 ]; do
        keys="${keys}$ms:0d,"
        ms=$((ms + 1500))
    done
    keys="${keys}78000:51,78000:57,80000:25:50000,83000:28,84500:28,86000:28"
else
    game=${DENGO_FINAL_DIR:?set DENGO_FINAL_DIR to the FINAL installation}
    . "$recomp/tools/drive_keys.sh"
    keys=$K
fi
PGO_MODE=gen "$here/build.sh"
mkdir -p "$HOME/.scratch"
work=$(mktemp -d "$HOME/.scratch/ddg-pgo$suffix.XXXXXXXX")
sed 's/^fullscreen = .*/fullscreen = 0/' "$here/graphics.ini" > "$work/graphics.ini"
docker run --rm --platform linux/arm64 -v "$root:/src:ro" -v "$work:/training" -v "$game:/game:ro" -w "/training" \
    -e RECOMP_KEYS="$keys" -e LLVM_PROFILE_FILE="/training/%p.profraw" \
    -e RECOMP_PREF_DIR="/training" -e RECOMP_EXIT_AFTER=130 \
    -e SDL_VIDEO_DRIVER=offscreen -e SDL_AUDIO_DRIVER=dummy debian:bookworm-slim sh -ec '
    apt-get update >/dev/null 2>&1
    apt-get install -y --no-install-recommends libegl1 libgles2 libegl-mesa0 libgl1-mesa-dri libudev1 >/dev/null 2>&1
    exec "$1" /game --play' sh "/src/recomp/build/arm64$suffix-pgogen/$binary"
docker run --rm --platform linux/arm64 -v "$root:/src:ro" -v "$work:/training" -w "/training" ddg-recomp-arm64 \
    sh -ec 'llvm-profdata-16 merge -o merged.profdata ./*.profraw'
if [ "$(wc -c < "$work/merged.profdata")" -lt 100000 ]; then
    echo "profile too small - not using it"; exit 1
fi
mv "$work/merged.profdata" "$here/$GAME.profdata"
"$here/build.sh"
