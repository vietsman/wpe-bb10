#!/bin/bash
# WPE WebKit 2.54.4 JavaScriptCore-only, ARMv7/QNX, JIT + DFG, Thumb2.
set -euo pipefail

URL=https://wpewebkit.org/releases/wpewebkit-2.54.4.tar.xz
SHA256=1c26f099933666c14a87424907a67b0cb08263e8ea7c7065af644817c05051f7
TGZ=/cache/src/wpewebkit-2.54.4.tar.xz
SRC=/cache/src/wpewebkit-2.54.4
BUILD=/cache/build/jsc-2.54.4
PREFIX=/opt/bb10-wpe
J=${JLEVEL:-4}

mkdir -p /cache/src /cache/build
if [ ! -f "$TGZ" ]; then
    curl -fL "$URL" -o "$TGZ"
fi
echo "$SHA256  $TGZ" | sha256sum -c -

if [ ! -d "$SRC" ]; then
    tar xf "$TGZ" -C /cache/src
fi

cd "$SRC"
for p in /engine/patches/0001-qnx-arm-jit-defaults.patch \
         /engine/patches/0002-qnx-arm-cacheflush.patch \
         /engine/patches/0003-qnx-thread-fpscr.patch \
         /engine/patches/0004-qnx-no-capstone.patch \
         /engine/patches/0005-qnx-stackbounds.patch \
         /engine/patches/0006-qnx-memoryfootprint.patch \
         /engine/patches/0007-qnx-globaladdr.patch \
         /engine/patches/0008-qnx-arm-machinecontext.patch \
         /engine/patches/0009-qnx-memorypressure-holdoff.patch \
         /engine/patches/0010-qnx-icu-link-order.patch \
         /engine/patches/0011-qnx-arm-jit-defaults-final.patch \
         /engine/patches/0012-qnx-jit-headers.patch \
         /engine/patches/0013-qnx-32bit-bigint-helper.patch \
         /engine/patches/0014-qnx-scriptexecutable-include.patch \
         /engine/patches/0016-qnx-32bit-arraylength.patch \
         /engine/patches/0018-qnx-skip-dfg-sources.patch \
         /engine/patches/0019-qnx-jumptable-include.patch \
         /engine/patches/0021-qnx-jit-dfg-inlinecache-include.patch \
         /engine/patches/0022-qnx-32bit-megamorphic-stubs.patch \
         /engine/patches/0023-qnx-32bit-disable-typedarray-ic.patch \
         /engine/patches/0024-qnx-32bit-disable-typedarray-codegen.patch \
         /engine/patches/0025-qnx-32bit-skip-putbyval-functions.patch; do
    if patch -p1 --dry-run --reverse < "$p" >/dev/null 2>&1; then
        echo "already applied: $p"
    else
        patch -p1 < "$p"
    fi
done

cmake -S "$SRC" -B "$BUILD" -G Ninja \
    -DPORT=JSCOnly \
    -DCMAKE_TOOLCHAIN_FILE=/opt/bb10-cxx20/share/bb10-cxx20.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$PREFIX" \
    -DICU_ROOT="$PREFIX" \
    -DICU_INCLUDE_DIR="$PREFIX/include" \
    -DICU_UC_LIBRARY="$PREFIX/lib/libsicuuc.a" \
    -DICU_UC_LIBRARY_RELEASE="$PREFIX/lib/libsicuuc.a" \
    -DICU_I18N_LIBRARY="$PREFIX/lib/libsicui18n.a" \
    -DICU_I18N_LIBRARY_RELEASE="$PREFIX/lib/libsicui18n.a" \
    -DICU_DATA_LIBRARY="$PREFIX/lib/libsicudata.a" \
    -DICU_DATA_LIBRARY_RELEASE="$PREFIX/lib/libsicudata.a" \
    -DENABLE_JIT=ON \
    -DENABLE_DFG_JIT=OFF \
    -DENABLE_FTL_JIT=OFF \
    -DENABLE_C_LOOP=OFF \
    -DENABLE_WEBASSEMBLY=OFF \
    -DENABLE_SAMPLING_PROFILER=OFF \
    -DUSE_SYSTEM_MALLOC=ON \
    -DENABLE_STATIC_JSC=ON \
    -DENABLE_REMOTE_INSPECTOR=OFF \
    -DENABLE_API_TESTS=OFF \
    -DUSE_SYSTEM_UNIFDEF=ON \
    -DUSE_LIBBACKTRACE=OFF \
    -DUSE_HEADER_MAPS=OFF \
    -DENABLE_FUZZILLI=OFF \
    -DENABLE_WERROR=OFF \
    -DCMAKE_C_FLAGS="-mthumb -O2" \
    -DCMAKE_CXX_FLAGS="-mthumb -O2"

cmake --build "$BUILD" --target jsc -j"$J"

JSC=$(find "$BUILD" -type f -name jsc -perm -111 | head -n1)
if [ -z "$JSC" ]; then
    echo "jsc not found under $BUILD" >&2
    exit 1
fi
mkdir -p /engine/build
cp "$JSC" /engine/build/jsc
/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-strip /engine/build/jsc 2>/dev/null || true
echo "jsc: $JSC -> /engine/build/jsc"
ls -lh /engine/build/jsc
