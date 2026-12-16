#!/bin/sh
# Assembles the SD card folder from build/arm64 (see build.sh):
#   build/arm64/ports/Densha de GO! FINAL.sh
#   build/arm64/ports/ddg-recomp/{perfect_recomp, libs/, conf/graphics.ini, gamedata/, README.txt}
# plus build/ddg-recomp-arm64.zip with the same contents.
set -e
here=$(cd "$(dirname "$0")" && pwd)
. "$here/../game.sh"
b=$(dirname "$here")/build/arm64$suffix
out=$b/ports
rm -rf "$out"
mkdir -p "$out/$package/libs" "$out/$package/conf" "$out/$package/gamedata"
cp "$b/${binary}" "$out/$package/"
cp "$b/libs/libSDL3.so.0" "$out/$package/libs/"
cp "$here/ddg-recomp.sh" "$out/Densha de GO! $title.sh"
cp "$here/graphics.ini" "$out/$package/conf/"
readme="$here/README.txt"
[ "$GAME" != nonbiri ] || readme="$here/../nonbiri/README-release.txt"
cp "$readme" "$out/$package/README.txt"
touch "$out/$package/gamedata/PUT_cddata_AND_${GAME}.exe_HERE"
chmod +x "$out/$package/${binary}" "$out/Densha de GO! $title.sh"
(cd "$out" && rm -f ../../$package-arm64.zip && zip -qr ../../$package-arm64.zip .)
echo "package: $out (zip: $(dirname "$b")/$package-arm64.zip)"
