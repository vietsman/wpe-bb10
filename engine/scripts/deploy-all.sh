#!/bin/sh
# Deploy the WPE runtime and the Brochure bar to every BB10 device.
#
# Each host is handled independently: an unreachable or failing host is
# reported and skipped, and the remaining hosts are still deployed.
#
# Usage: engine/scripts/deploy-all.sh [host ...]
# Default host: bb10root (USB) now that bb10wireless is offline; pass hosts
# or set $BB10_HOSTS to widen it.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)

if [ "$#" -gt 0 ]; then
    HOSTS="$*"
else
    HOSTS=${BB10_HOSTS:-"bb10wireless"}
fi

echo "Building the Brochure bar once..."
if ! "$ROOT/../brochure-browser/build.sh"; then
    echo "bar build failed; nothing deployed" >&2
    exit 1
fi

FAILED=""
HPORT=18766
for H in $HOSTS; do
    echo
    echo "===== $H"

    if ! ssh -o ConnectTimeout=5 -o BatchMode=yes "$H" true 2>/dev/null; then
        echo "$H: unreachable; skipping" >&2
        FAILED="$FAILED $H"
        continue
    fi

    if ! BB10_ENGINE_HOST_PORT=$HPORT "$ROOT/scripts/push-wpe.sh" "$H"; then
        echo "$H: runtime deploy FAILED" >&2
        FAILED="$FAILED $H"
        continue
    fi
    if ! BB10_ENGINE_HOST_PORT=$HPORT "$ROOT/../brochure-browser/install.sh" "$H"; then
        echo "$H: app install/launch FAILED" >&2
        FAILED="$FAILED $H"
        continue
    fi
    echo "$H: deployed, installed and launched"
    HPORT=$((HPORT + 1))
done

echo
if [ -n "$FAILED" ]; then
    echo "FAILED hosts:$FAILED" >&2
    exit 1
fi
echo "All hosts deployed."
