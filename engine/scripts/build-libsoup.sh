#!/bin/bash
# nghttp2 + libpsl + libsoup3 for BB10, installed into /opt/bb10-wpe.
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
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"

cd "$SRC"

# nghttp2: libsoup 3.4 has an unconditional HTTP/2 dependency.
if [ ! -f "$PREFIX/lib/libnghttp2.so" ]; then
    if [ ! -d nghttp2-1.62.1 ]; then
        [ -f nghttp2-1.62.1.tar.xz ] || curl -fsSL \
            https://github.com/nghttp2/nghttp2/releases/download/v1.62.1/nghttp2-1.62.1.tar.xz \
            -o nghttp2-1.62.1.tar.xz
        tar xf nghttp2-1.62.1.tar.xz
    fi
    cd nghttp2-1.62.1
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --enable-lib-only --disable-examples --disable-app \
        --disable-hpack-tools --disable-python-bindings --without-zlib \
        CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
    cd "$SRC"
fi

# libpsl with the built-in public suffix list (no runtime file needed).
if [ ! -f "$PREFIX/lib/libpsl.so" ]; then
    if [ ! -d libpsl-0.21.5 ]; then
        [ -f libpsl-0.21.5.tar.gz ] || curl -fsSL \
            https://github.com/rockdaboot/libpsl/releases/download/0.21.5/libpsl-0.21.5.tar.gz \
            -o libpsl-0.21.5.tar.gz
        tar xf libpsl-0.21.5.tar.gz
    fi
    cd libpsl-0.21.5
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --enable-builtin --disable-runtime --disable-gtk-doc \
        --without-libidn2 --without-libicu \
        CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
    cd "$SRC"
fi

# libsoup3 itself.
rm -rf /cache/build/libsoup
meson setup /cache/build/libsoup "$SRC/libsoup-3.4.4" \
    --cross-file=/engine/docker/qnx-armv7.ini \
    --prefix="$PREFIX" --buildtype=release \
    -Dtests=false -Dinstalled_tests=false -Ddocs=disabled \
    -Dintrospection=disabled -Dvapi=disabled -Dgssapi=disabled \
    -Dntlm=disabled -Dbrotli=disabled -Dsysprof=disabled \
    -Dautobahn=disabled -Dpkcs11_tests=disabled -Dtls_check=false
ninja -C /cache/build/libsoup -j"$J"
ninja -C /cache/build/libsoup install

echo "nghttp2/libpsl/libsoup installed in $PREFIX"
ls -lh "$PREFIX/lib"/libnghttp2.so* "$PREFIX/lib"/libpsl.so* "$PREFIX/lib"/libsoup-3.0.so* 2>/dev/null | tail -8
