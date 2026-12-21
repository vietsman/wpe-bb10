#!/bin/bash
# libffi + pcre2 + GLib for BB10, installed into /opt/bb10-wpe.
set -euo pipefail
PREFIX=/opt/bb10-wpe
SRC=/cache/src
J=${JLEVEL:-4}
HOST=arm-unknown-nto-qnx6.5.0eabi
export PATH=/opt/bb10-cxx20/bin:$PATH
export CC=/opt/bb10-cxx20/bin/bb10-clang
export CXX=/opt/bb10-cxx20/bin/bb10-clang++
export AR=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-ar
export RANLIB=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-ranlib
export STRIP=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-strip
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig:/opt/bb10-sdk/target/qnx6/armle-v7/usr/lib/pkgconfig"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"

if [ ! -f "$PREFIX/lib/libffi.a" ]; then
    cd "$SRC/libffi-3.4.6"
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static --disable-docs
    make -j"$J"
    make install
fi

if [ ! -f "$PREFIX/lib/libpcre2-8.a" ]; then
    cd "$SRC/pcre2-10.44"
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static
    make -j"$J" libpcre2-8.la
    arm-unknown-nto-qnx6.5.0eabi-ranlib .libs/libpcre2-8.a
    mkdir -p "$PREFIX/lib/pkgconfig" "$PREFIX/include"
    cp src/pcre2.h "$PREFIX/include/"
    cp .libs/libpcre2-8.a "$PREFIX/lib/"
    cp libpcre2-8.pc "$PREFIX/lib/pkgconfig/"
fi

cd "$SRC/glib-2.80.5"
if grep -q -- "-Wno-format-nonliteral" meson.build; then
    echo "already applied: 0015-glib-format-security.patch"
else
    patch -p1 < /engine/patches/0015-glib-format-security.patch
fi

rm -rf /cache/build/glib
meson setup /cache/build/glib "$SRC/glib-2.80.5" \
    --cross-file=/engine/docker/qnx-armv7.ini \
    --prefix="$PREFIX" --buildtype=release \
    -Dtests=false -Ddocumentation=false -Dman-pages=disabled \
    -Dselinux=disabled -Dlibmount=disabled -Dxattr=false \
    -Dlibelf=disabled -Dintrospection=disabled -Dnls=disabled
ninja -C /cache/build/glib -j"$J"
ninja -C /cache/build/glib install

echo "libffi/pcre2/GLib installed in $PREFIX"
ls -lh "$PREFIX/lib"/libffi.a "$PREFIX/lib"/libpcre2-8.a "$PREFIX/lib"/libglib-2.0.a "$PREFIX/lib"/libgio-2.0.a 2>/dev/null || true
