#!/bin/sh
# Start the BB10 headless WebView service and forward it to the host.
#
# Usage: scripts/run-engine-service.sh [host]
# Environment:
#   BB10_ENGINE_PORT       phone listen port (default 8765)
#   BB10_ENGINE_HOST_PORT  host forwarded port (default 18765)
#   BB10_ENGINE_TOKEN      fixed token; generated if unset
#
# The runtime must already be deployed with push-wpe.sh.
set -eu
HOST=${1:-bb10wireless}
PORT=${BB10_ENGINE_PORT:-8765}
HOSTPORT=${BB10_ENGINE_HOST_PORT:-18765}
DEST=/accounts/1000/shared/misc/bb10-wpe
INFO="$DEST/tmp/engine-info.json"
TOKEN=${BB10_ENGINE_TOKEN:-}

if [ -z "$TOKEN" ]; then
    TOKEN=$(openssl rand -hex 16)
fi

# GPU mode: BB10 graphics variables are normally set by the app launcher; an
# SSH-started engine does not inherit them.  Without them eglGetDisplay fails
# and the engine falls back to CPU rendering.  Defaults are for the Classic
# (MSM8960 / Adreno 225); override for other devices.
if [ "${BB10_GPU:-0}" = "1" ]; then
    SKIA_ENV=""
    GRAPHICS_ENV="GRAPHICS_ROOT='${BB10_GRAPHICS_ROOT:-/base/usr/lib/graphics/msm8960}' ADRENO='${BB10_ADRENO:-A225}'"
else
    SKIA_ENV="WEBKIT_SKIA_ENABLE_CPU_RENDERING=1"
    GRAPHICS_ENV=""
fi

ssh "$HOST" "slay -f bb10-engine 2>/dev/null || true; slay -f WPEWebProcess 2>/dev/null || true; slay -f WPENetworkProcess 2>/dev/null || true; sleep 1; mkdir -p '$DEST/tmp'; rm -f '$INFO'"

# Preflight the deployed libraries.  A refused PROT_EXEC mapping (pathtrust)
# poisons the QNX loader path and makes the engine die before main(); check it
# here so the failure is actionable instead of a mystery SIGSEGV.
if ! ssh -n "$HOST" "LD_LIBRARY_PATH='$DEST/lib:/base/usr/lib:/lib' '$DEST/wpe-loadcheck'" >/dev/null 2>&1; then
    echo "runtime preflight failed: deployed libraries cannot be loaded." >&2
    echo "Re-run engine/scripts/push-wpe.sh $HOST (it replaces and re-trusts the libs), or reboot the phone." >&2
    exit 1
fi
ssh -n "$HOST" "cd '$DEST'; (env \
    LD_LIBRARY_PATH='$DEST/lib:/base/usr/lib:/lib' \
    GIO_EXTRA_MODULES='$DEST/lib/gio/modules' \
    SSL_CERT_FILE='$DEST/etc/ssl/certs/ca-certificates.crt' \
    WEBKIT_EXEC_PATH='$DEST/libexec/wpe-webkit-2.0' \
    WEBKIT_INJECTED_BUNDLE_PATH='$DEST/lib/wpe-webkit-2.0/injected-bundle' \
    $SKIA_ENV \
    $GRAPHICS_ENV \
    ICU_DATA='$DEST/share/icu' \
    FONTCONFIG_FILE='$DEST/etc/fonts/fonts.conf' \
    HOME='$DEST' \
    TMPDIR='$DEST/tmp' \
    BB10_ENGINE_PORT='$PORT' \
    BB10_ENGINE_TOKEN='$TOKEN' \
    BB10_ENGINE_TRACE_CALLS='${BB10_ENGINE_TRACE_CALLS:-}' \
    WEBKIT_DEBUG='${BB10_WEBKIT_DEBUG:-}' \
    BB10_USE_DIRECT='${BB10_USE_DIRECT:-}' \
    BB10_PAGE_CACHE='${BB10_PAGE_CACHE:-}' \
    BB10_ENGINE_INFO='$INFO' \
    '$DEST/bb10-engine' </dev/null >/tmp/bb10-engine.log 2>&1 &); sleep 1"
sleep 1

# The host port may already be forwarded to a DIFFERENT phone.  Health on the
# port only proves that some engine answers; always replace the forward so the
# caller's host/port pair is authoritative.
pkill -f "ssh -f -N -L $HOSTPORT:" 2>/dev/null || true
sleep 1
ssh -f -N -L "$HOSTPORT:127.0.0.1:$PORT" "$HOST"
sleep 1

echo "engine:  $HOST:$PORT (forwarded on 127.0.0.1:$HOSTPORT)"
echo "token:   $TOKEN"
echo "info:    $INFO"
curl -fsS "http://127.0.0.1:$HOSTPORT/health" || {
    echo "health check failed; see /tmp/bb10-engine.log on the phone" >&2
    exit 1
}
echo
