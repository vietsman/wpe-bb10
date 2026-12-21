#!/bin/bash
# Build the runtime preflight binary (links the same libs as the engine).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$ROOT/build"

docker exec -i bb10-wpe-dev bash -s <<'INNER'
set -euo pipefail
export PKG_CONFIG_LIBDIR=/opt/bb10-wpe/lib/pkgconfig
export PKG_CONFIG_PATH=/opt/bb10-wpe/lib/pkgconfig
PKGS="wpe-webkit-2.0 wpe-platform-bb10-2.0 libsoup-3.0 gio-2.0 gio-unix-2.0"
/opt/bb10-cxx20/bin/bb10-clang -mthumb -O1 \
    $(pkg-config --cflags $PKGS) \
    /engine/tools/wpe-loadcheck.c \
    -o /engine/build/wpe-loadcheck \
    $(pkg-config --libs $PKGS) \
    -Wl,-rpath-link,/opt/bb10-wpe/lib \
    -Wl,-rpath-link,/opt/bb10-sdk/target/qnx6/armle-v7/lib
ls -l /engine/build/wpe-loadcheck
INNER
