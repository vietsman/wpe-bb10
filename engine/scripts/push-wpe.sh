#!/bin/sh
# Push the WPE runtime to the phone.
#
# Usage: scripts/push-wpe.sh [host] [dest]
#   host default: bb10wireless
#   dest default: /accounts/1000/shared/misc/bb10-wpe
#
# /opt on BB10 is a read-only rcfs, so the runtime lives on the shared
# (writable) volume and WEBKIT_EXEC_PATH points at its libexec directory.
set -eu
HOST=${1:-bb10wireless}
DEST=${2:-/accounts/1000/shared/misc/bb10-wpe}
CONTAINER=bb10-wpe-dev
ROOT=$(cd "$(dirname "$0")/.." && pwd)

need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; }
need /Users/alex/Documents/Browser10/engine/scripts/push-wpe.sh

ssh "$HOST" "mkdir -p '$DEST/lib' '$DEST/libexec' '$DEST/share/icu' '$DEST/etc/fonts' '$DEST/tmp' '$DEST/var/cache/fontconfig'"

# Stop the previous runtime and any running shell before replacing files that
# may still be mapped.  A surviving app process keeps the old bridge.js in
# memory and hides the newly deployed code.
ssh "$HOST" '
export PATH=/proc/boot:$PATH
for p in $(pidin ar | awk "\$2 == \"app/native/browser\" || \$2 == \"/bin/webkit-launcher\" {print \$1}"); do
    slay -f $p 2>/dev/null || true
done
slay -f bb10-engine 2>/dev/null || true
slay -f WPEWebProcess 2>/dev/null || true
slay -f WPENetworkProcess 2>/dev/null || true
sleep 1
'


# Runtime shared libraries plus the WebKit child processes.  Static
# dependencies (ICU, OpenSSL, FreeType, HarfBuzz, Skia, libc++) are already
# inside the binaries.
docker exec "$CONTAINER" sh -c '
set -eu
cd /opt/bb10-wpe
tar cf - \
    lib/libglib-2.0.so* lib/libgobject-2.0.so* lib/libgio-2.0.so* \
    lib/libgmodule-2.0.so* lib/libgthread-2.0.so* \
    lib/libgirepository-2.0.so* lib/libnghttp2.so* lib/libpsl.so* \
    lib/libsoup-3.0.so* lib/libWPEWebKit-2.0.so* \
    lib/gio \
    lib/wpe-webkit-2.0 \
    libexec/wpe-webkit-2.0 \
    share/wpe-webkit-2.0 \
    etc/fonts 2>/dev/null' | ssh "$HOST" "cd '$DEST' && tar xf -"

# Fonts on BB10 live under /base/usr/fonts/font_repository; the stock
# fontconfig configuration looks at /usr/share/fonts, so write one for the
# device.  The cache dir is on the writable volume.
cat >/tmp/bb10-fonts.conf <<EOF
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
    <dir>/base/usr/fonts/font_repository</dir>
    <dir>/base/usr/fonts/font_repository/dejavu</dir>
    <dir>/base/usr/fonts/font_repository/monotype</dir>
    <dir>/base/usr/fonts/font_repository/cbtf</dir>
    <dir>/base/usr/fonts/font_repository/linked_fonts</dir>
    <cachedir>$DEST/var/cache/fontconfig</cachedir>
    <config><rescan><int>0</int></rescan></config>
</fontconfig>
EOF
scp /tmp/bb10-fonts.conf "$HOST:$DEST/etc/fonts/fonts.conf"

# GIO's TLS backend needs the CA bundle; the BB10 root filesystem has none.
docker exec "$CONTAINER" cat /etc/ssl/certs/ca-certificates.crt > /tmp/bb10-ca-certificates.crt
ssh "$HOST" "mkdir -p '$DEST/etc/ssl/certs'"
scp -q /tmp/bb10-ca-certificates.crt "$HOST:$DEST/etc/ssl/certs/ca-certificates.crt"

# ICU is built with file-based data packaging; deploy the data file.
ICU_DATA_FILE="$ROOT/.cache/prefix/share/icu/76.1/icudt76l.dat"
[ -f "$ICU_DATA_FILE" ] || { echo "missing ICU data: $ICU_DATA_FILE" >&2; exit 1; }
scp "$ICU_DATA_FILE" "$HOST:$DEST/share/icu/icudt76l.dat"

# The service binary itself (built by build-engine-service.sh).
SERVICE="$ROOT/build/bb10-engine"
[ -f "$SERVICE" ] || { echo "missing service binary: $SERVICE (run build-engine-service.sh)" >&2; exit 1; }
scp "$SERVICE" "$HOST:/dev/shmem/bb10-engine"
ssh "$HOST" "cp /dev/shmem/bb10-engine '$DEST/bb10-engine' && chmod +x '$DEST/bb10-engine' && /proc/boot/pathtrust '!$DEST/bb10-engine'"

# Preflight binary: links the same libraries as the engine, so a refused
# PROT_EXEC mapping (pathtrust / poisoned loader path) is reported here
# instead of crashing the engine before main().
LOADCHECK="$ROOT/build/wpe-loadcheck"
[ -f "$LOADCHECK" ] || { echo "missing runtime preflight: $LOADCHECK (run scripts/build-loadcheck.sh)" >&2; exit 1; }
scp -q "$LOADCHECK" "$HOST:/dev/shmem/wpe-loadcheck"
ssh "$HOST" "cp /dev/shmem/wpe-loadcheck '$DEST/wpe-loadcheck' && chmod +x '$DEST/wpe-loadcheck' && /proc/boot/pathtrust '!$DEST/wpe-loadcheck'"

ssh "$HOST" "
set -e
chmod +x '$DEST'/libexec/wpe-webkit-2.0/* 2>/dev/null || true
for f in '$DEST'/libexec/wpe-webkit-2.0/WPEWebProcess '$DEST'/libexec/wpe-webkit-2.0/WPENetworkProcess; do
    [ -f \"\$f\" ] || exit 1
    /proc/boot/pathtrust \"!\$f\" || exit 1
done

ls -l '$DEST/lib' '$DEST/libexec/wpe-webkit-2.0'
"

# The QNX loader caches a failed PROT_EXEC mmap against a path. Replace every
# library with a fresh inode and trust it; report each failure instead of
# aborting midway through the list.
refresh_libs() {
    ssh "$HOST" "
set -u
n=0
for dir in '$DEST/lib' '$DEST/lib/gio/modules' '$DEST/lib/wpe-webkit-2.0/injected-bundle'; do
    [ -d \"\$dir\" ] || continue
    for f in \$dir/*.so*; do
        [ -f \"\$f\" ] || continue
        rm -f \"\$f.tmp\"
        if ! cp -L -f \"\$f\" \"\$f.tmp\"; then echo \"copy failed: \$f\" >&2; exit 1; fi
        if ! mv -f \"\$f.tmp\" \"\$f\"; then echo \"replace failed: \$f\" >&2; exit 1; fi
        if ! /proc/boot/pathtrust \"!\$f\"; then echo \"pathtrust failed: \$f\" >&2; exit 1; fi
        n=\$((n + 1))
    done
done
echo \"refreshed and trusted \$n libraries\"
"
}

refresh_libs || { echo "could not refresh runtime libraries" >&2; exit 1; }

# Verify that the deployed libraries actually load.  Replacing every library
# with a fresh copy and trusting it clears a poisoned loader path; if that
# does not help, stop with an actionable message instead of deploying a
# runtime that crashes before main().
check_runtime() {
    ssh "$HOST" "LD_LIBRARY_PATH='$DEST/lib:/base/usr/lib:/lib' '$DEST/wpe-loadcheck'"
}

# A fresh extraction can leave libgobject's path in the loader's refusal
# cache even after the general refresh.  Retry with a full refresh plus an
# extra fresh-inode replacement of gobject itself; that reliably clears it.
attempt=1
while [ "$attempt" -le 4 ]; do
    if check_runtime >/dev/null; then
        break
    fi
    echo "runtime preflight failed (attempt $attempt); refreshing libraries"
    refresh_libs || true
    ssh "$HOST" "
        f='$DEST/lib/libgobject-2.0.so.0'
        [ -f \"\$f\" ] || exit 0
        cp -L -f \"\$f\" \"\$f.tmp\" && mv -f \"\$f.tmp\" \"\$f\" && chmod 755 \"\$f\" && /proc/boot/pathtrust \"!\$f\"
    " || true
    # The loader also caches a refused exec for the preflight/engine binaries
    # themselves.  A fresh inode plus pathtrust clears it without a reboot.
    ssh "$HOST" "
        for f in '$DEST/wpe-loadcheck' '$DEST/bb10-engine'; do
            [ -f \"\$f\" ] || continue
            cp -f \"\$f\" \"\$f.tmp\" && mv -f \"\$f.tmp\" \"\$f\" && chmod 755 \"\$f\"                 && /proc/boot/pathtrust \"!\$f\" || true
        done
    " || true
    sleep 3
    attempt=$((attempt + 1))
done

if ! check_runtime >/dev/null; then
    echo "runtime libraries still fail to load after re-trusting:" >&2
    ssh "$HOST" "LD_DEBUG=libs LD_LIBRARY_PATH='$DEST/lib:/base/usr/lib:/lib' '$DEST/wpe-loadcheck'" 2>&1 | tail -12 >&2 || true
    echo "The QNX loader has cached a refused mapping for this runtime; reboot the phone, then re-run this script." >&2
    exit 1
fi
check_runtime

echo
echo "Runtime deployed to $HOST:$DEST"
# Deploy notification (project requirement).
"$ROOT/scripts/notify.sh" "WPE 2.54.4 runtime deployed to $HOST" || true
