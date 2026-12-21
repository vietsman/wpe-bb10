#!/bin/sh
# Run the BB10 Screen-host test on the phone.
#
# Usage: tests/run-bb10-engine.sh [host] [url]
# Optional env:
#   BB10_WEBVIEW_GROUP  Screen group to join (embedded page window)
#   BB10_WEBVIEW_ID     SCREEN_PROPERTY_ID_STRING
#   BB10_START_URL      URL (overrides the second argument)
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
HOST=${1:-bb10root}
URL=${2:-${BB10_START_URL:-file:///accounts/1000/shared/misc/bb10-wpe/bb10-page.html}}
DEST=/accounts/1000/shared/misc/bb10-wpe
BIN="$ROOT/build/bb10-screen-test"
[ -x "$BIN" ] || { echo "run scripts/build-bb10-engine.sh first" >&2; exit 1; }

ssh "$HOST" "mkdir -p '$DEST/tmp'"
scp "$BIN" "$HOST:/dev/shmem/bb10-screen-test"
scp "$ROOT/tests/bb10-page.html" "$HOST:$DEST/bb10-page.html"
ssh "$HOST" "cp /dev/shmem/bb10-screen-test '$DEST/bb10-screen-test' && chmod +x '$DEST/bb10-screen-test' && /proc/boot/pathtrust '!$DEST/bb10-screen-test'"

echo "=== running Screen-host test on $HOST: $URL"
ssh "$HOST" "cd '$DEST' && \
    LD_LIBRARY_PATH='$DEST/lib:/base/usr/lib:/lib' \
    WEBKIT_EXEC_PATH='$DEST/libexec/wpe-webkit-2.0' \
    WEBKIT_INJECTED_BUNDLE_PATH='$DEST/lib/wpe-webkit-2.0/injected-bundle' \
    WEBKIT_SKIA_ENABLE_CPU_RENDERING=1 \
    ICU_DATA='$DEST/share/icu' \
    GIO_EXTRA_MODULES='$DEST/lib/gio/modules' \
    FONTCONFIG_FILE='$DEST/etc/fonts/fonts.conf' \
    XDG_CACHE_HOME='$DEST/var/cache' \
    HOME='$DEST' \
    TMPDIR='$DEST/tmp' \
    BB10_START_URL='$URL' \
    BB10_WEBVIEW_GROUP='${BB10_WEBVIEW_GROUP:-}' \
    BB10_WEBVIEW_ID='${BB10_WEBVIEW_ID:-}' \
    '$DEST/bb10-screen-test'"
