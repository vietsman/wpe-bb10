#!/bin/sh
# G1: run the headless WPE snapshot host on the phone and pull the PNG back.
# Usage: tests/run-headless-snapshot.sh [host]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
HOST=${1:-bb10root}
DEST=/accounts/1000/shared/misc/bb10-wpe
BIN="$ROOT/build/headless-snapshot"
PNG="$ROOT/build/headless.png"

[ -x "$BIN" ] || { echo "build tests/build-headless-snapshot.sh first" >&2; exit 1; }

ssh "$HOST" "mkdir -p '$DEST/tmp'"
scp "$BIN" "$HOST:/dev/shmem/headless-snapshot"
ssh "$HOST" "cp /dev/shmem/headless-snapshot '$DEST/headless-snapshot' && chmod +x '$DEST/headless-snapshot' && /proc/boot/pathtrust '!$DEST/headless-snapshot'"

ssh "$HOST" "rm -f '$DEST/headless.png'"

echo "=== running on $HOST"
ssh "$HOST" "cd '$DEST' && \
    LD_LIBRARY_PATH='$DEST/lib:/base/usr/lib:/usr/lib' \
    WEBKIT_EXEC_PATH='$DEST/libexec/wpe-webkit-2.0' \
    WEBKIT_INJECTED_BUNDLE_PATH='$DEST/lib/wpe-webkit-2.0/injected-bundle' \
    GIO_EXTRA_MODULES='$DEST/lib/gio/modules' \
    FONTCONFIG_FILE='$DEST/etc/fonts/fonts.conf' \
    WEBKIT_SKIA_ENABLE_CPU_RENDERING=1 \
    ICU_DATA='$DEST/share/icu' \
    XDG_CACHE_HOME='$DEST/var/cache' \
    XDG_DATA_HOME='$DEST/var/data' \
    HOME='$DEST' \
    TMPDIR='$DEST/tmp' \
    '$DEST/headless-snapshot' '$DEST/headless.png'" || true

scp "$HOST:$DEST/headless.png" "$PNG" && ls -lh "$PNG"
