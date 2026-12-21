#!/bin/bash
# Cross-build the headless BB10 WebView engine service.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$ROOT/build"

docker exec -i bb10-wpe-dev bash -s <<'INNER'
set -euo pipefail
export PKG_CONFIG_LIBDIR=/opt/bb10-wpe/lib/pkgconfig
export PKG_CONFIG_PATH=/opt/bb10-wpe/lib/pkgconfig
PKGS="wpe-webkit-2.0 wpe-platform-bb10-2.0 libsoup-3.0 gio-2.0 gio-unix-2.0"
if ! pkg-config --exists $PKGS; then
    echo "pkg-config cannot find: $PKGS" >&2
    pkg-config --print-errors --exists $PKGS || true
    exit 1
fi

/opt/bb10-cxx20/bin/bb10-clang++ -mthumb -O2 -std=c++20 \
    $(pkg-config --cflags $PKGS) \
    -I/opt/bb10-wpe/include/libpng16 \
    /engine/service/engine-service.cpp \
    -o /engine/build/bb10-engine \
    $(pkg-config --libs $PKGS) \
    -L/opt/bb10-wpe/lib -lpng16 -lz -lm -lsocket -lscreen -lbps \
    -Wl,-rpath-link,/opt/bb10-wpe/lib \
    -Wl,-rpath-link,/opt/bb10-sdk/target/qnx6/armle-v7/lib
ls -lh /engine/build/bb10-engine
INNER
file "$ROOT/build/bb10-engine" 2>/dev/null || true
