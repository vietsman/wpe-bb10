#!/bin/bash
# Build the Brochure shell (Phase 1). Run inside the bb10-wpe-dev container.
set -euo pipefail
PREFIX=/opt/bb10-wpe
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"
PKGS="wpe-webkit-2.0 wpe-platform-bb10-2.0 gio-2.0 gio-unix-2.0"

ROOT=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$ROOT/build"

/opt/bb10-cxx20/bin/bb10-clang++ -mthumb -O2 -std=c++20 \
    $(pkg-config --cflags $PKGS) \
    "$ROOT/native/main.cpp" \
    -o "$ROOT/build/brochure-shell" \
    $(pkg-config --libs $PKGS) \
    -lscreen -lbps -lsocket \
    -Wl,-rpath-link,"$PREFIX/lib" \
    -Wl,-rpath-link,/opt/bb10-sdk/target/qnx6/armle-v7/lib

ls -lh "$ROOT/build/brochure-shell"
