#!/bin/bash
# Cross-build the BB10 Screen-host test (on-screen window + WebKitWebView).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$ROOT/build"

docker exec -i bb10-wpe-dev bash -s <<'EOF'
set -euo pipefail
export PKG_CONFIG_LIBDIR=/opt/bb10-wpe/lib/pkgconfig
export PKG_CONFIG_PATH=/opt/bb10-wpe/lib/pkgconfig
PKGS="wpe-webkit-2.0 wpe-platform-bb10-2.0 wpe-platform-headless-2.0 gio-2.0"
if ! pkg-config --exists $PKGS; then
    echo "pkg-config cannot find: $PKGS" >&2
    pkg-config --print-errors --exists $PKGS || true
    exit 1
fi

/opt/bb10-cxx20/bin/bb10-clang++ -mthumb -O2 -std=c++20 \
    $(pkg-config --cflags $PKGS) \
    /engine/platform/bb10/bb10-screen-test.cpp \
    -o /engine/build/bb10-screen-test \
    $(pkg-config --libs $PKGS) \
    -L/opt/bb10-sdk/target/qnx6/armle-v7/lib -lscreen \
    -Wl,-rpath-link,/opt/bb10-wpe/lib \
    -Wl,-rpath-link,/opt/bb10-sdk/target/qnx6/armle-v7/lib
ls -lh /engine/build/bb10-screen-test
EOF
file "$ROOT/build/bb10-screen-test" 2>/dev/null || true
