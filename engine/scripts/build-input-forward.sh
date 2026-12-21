#!/bin/bash
# Build the app-side BPS -> engine touch forwarder (LD_PRELOAD).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$ROOT/build"

docker exec -i bb10-wpe-dev bash -s <<'INNER'
set -euo pipefail
/opt/bb10-cxx20/bin/bb10-clang -mthumb -O2 -fPIC -shared \
    /engine/platform/bb10/bb10-input-forward.c \
    -o /engine/build/libbb10input.so \
    -Wl,-soname,libbb10input.so \
    -lbps -lscreen -lsocket
ls -l /engine/build/libbb10input.so
INNER
