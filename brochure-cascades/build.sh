#!/bin/sh
# Build and package the Cascades chrome app.
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
BUILDID="$ROOT/buildid.txt"
[ -f "$BUILDID" ] || printf '1' > "$BUILDID"
NEXT=$(( $(cat "$BUILDID") + 1 ))
printf '%s' "$NEXT" > "$BUILDID"
mkdir -p "$ROOT/build/native"
cp "$ROOT/bar-descriptor.xml" "$ROOT/build/native/"
cp -R "$ROOT/assets" "$ROOT/build/native/"
docker run --rm -v "$ROOT:/src" -w /src \
    yamsergey/bb10-ndk:0.6 bash -c '
        source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1
        set -e
        make distclean >/dev/null 2>&1 || true
        qmake -spec blackberry-armv7le-qcc brochure-cascades.pro
        make -j4
        cp brochurecascades build/native/
        cd build/native
        blackberry-nativepackager -package ../BrochureCascades.bar \
            -buildIdFile ../../buildid.txt bar-descriptor.xml
        ls -lh ../BrochureCascades.bar
    '
unzip -p "$ROOT/build/BrochureCascades.bar" META-INF/MANIFEST.MF | grep -E 'Package-(Id|Name|Version)'
