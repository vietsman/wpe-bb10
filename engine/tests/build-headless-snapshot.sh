#!/bin/bash
# Cross-build the G1 headless snapshot host against the installed WPE.
# Output: engine/build/headless-snapshot (ARMv7 / BB10).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT="$ROOT/build"
mkdir -p "$OUT"

docker exec -i bb10-wpe-dev bash -s <<'EOF'
set -euo pipefail
export PKG_CONFIG_LIBDIR=/opt/bb10-wpe/lib/pkgconfig
export PKG_CONFIG_PATH=/opt/bb10-wpe/lib/pkgconfig

PKGS="wpe-webkit-2.0 wpe-platform-headless-2.0 gio-2.0"
if ! pkg-config --exists $PKGS; then
    echo "pkg-config cannot find: $PKGS" >&2
    pkg-config --print-errors --exists $PKGS || true
    exit 1
fi

/opt/bb10-cxx20/bin/bb10-clang -mthumb -O2 -std=c11 \
    $(pkg-config --cflags $PKGS) \
    -I/opt/bb10-wpe/include/libpng16 -I/opt/bb10-cxx20/include \
    /engine/tests/headless-snapshot.c \
    -o /engine/build/headless-snapshot \
    $(pkg-config --libs $PKGS) \
    -L/opt/bb10-wpe/lib -lpng16 -lz -lm -lunwind \
    -Wl,-rpath-link,/opt/bb10-wpe/lib \
    -Wl,-rpath-link,/opt/bb10-sdk/target/qnx6/armle-v7/lib

ls -lh /engine/build/headless-snapshot
EOF

file "$OUT/headless-snapshot" 2>/dev/null || true
