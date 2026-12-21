#!/bin/sh
# Build the Brochure browser bar (stock BB10 WebKit engine, no WPE).
#
#   brochure-browser/build.sh
#
# Layout: a standard Qnx/WebKit app
#   browser            entry script: exec weblauncher
#   chrome/            stock BB10 chrome files (from assets/brochure/)
#   resources.rx       stock resource catalog
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
STAGE="$ROOT/build/native"
BUILDID="$ROOT/buildid.txt"
[ -f "$BUILDID" ] || printf '1' > "$BUILDID"
NEXT=$(( $(cat "$BUILDID") + 1 ))
printf '%s' "$NEXT" > "$BUILDID"

# Stage the exact on-device layout.
rm -rf "$STAGE"
mkdir -p "$STAGE/chrome"
cp "$ROOT/bar-descriptor.xml" "$ROOT/resources.rx" "$STAGE/"
cp "$ROOT/browser" "$STAGE/browser"
chmod 755 "$STAGE/browser"
cp -R "$ROOT/assets/brochure/." "$STAGE/chrome/"
cp "$ROOT/assets/app_icon_browser.png" \
   "$ROOT/assets/ca_browser.png" \
   "$ROOT/assets/ca_browser_private.png" "$STAGE/"

# Package.
docker run --rm -v "$ROOT:/src" -w /src/build/native \
    yamsergey/bb10-ndk:0.6 bash -c '
        source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1
        set -e
        blackberry-nativepackager -package ../Brochure.bar \
            -buildIdFile ../../buildid.txt bar-descriptor.xml
        ls -lh ../Brochure.bar
    '

unzip -p "$ROOT/build/Brochure.bar" META-INF/MANIFEST.MF | grep -E 'Package-(Id|Name|Version)'
