#!/bin/sh
# Builds build/Brochure.bar (unsigned): stages the WPE engine runtime, builds
# the native shell with the BB10 NDK, packages the shell, the chrome assets
# and the engine into one self-contained app.
set -eu
repo=$(cd "$(dirname "$0")" && pwd)
image=${BB10_NDK_IMAGE:-yamsergey/bb10-ndk:0.6}

"$repo/stage-engine.sh"

mkdir -p "$repo/build"
[ -f "$repo/build/buildid.txt" ] || echo 1 >"$repo/build/buildid.txt"

docker run --rm -v "$repo:/src" -w /src "$image" bash -c '
    source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null
    set -eu
    mkdir -p build/app
    qcc -Vgcc_ntoarmv7le -Wno-psabi -O2 -std=gnu99 -std=gnu99 -o build/app/brochure native/shell.c -lscreen -lbps -lsocket -lsocket
    blackberry-nativepackager -package build/Brochure.bar \
        -buildIdFile build/buildid.txt bar-descriptor.xml -configuration Device-Release
'

# Advance the build id so the installer never mistakes a new build for the old.
next=$(( $(cat "$repo/build/buildid.txt") + 1 ))
echo "$next" >"$repo/build/buildid.txt"

ls -lh "$repo/build/Brochure.bar"
unzip -p "$repo/build/Brochure.bar" META-INF/MANIFEST.MF | grep -E '^Package-(Id|Version):'
