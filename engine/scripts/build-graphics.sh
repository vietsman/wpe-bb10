#!/bin/bash
# libwebp + libepoxy + libxkbcommon for BB10, installed into /opt/bb10-wpe.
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

# libwebp 1.4.0: decode + demux (WebKit requires webp demux).
if [ ! -f "$PREFIX/lib/libwebpdemux.a" ]; then
    cd libwebp-1.4.0
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static \
        --disable-cwebp --disable-dwebp --disable-gif2webp \
        --disable-img2webp --disable-webpmux --disable-vwebp \
        CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
    cd "$SRC"
fi

# libepoxy: EGL only (no X11/GLX on BB10).
if [ ! -f "$PREFIX/lib/libepoxy.a" ]; then
    rm -rf /cache/build/libepoxy
    meson setup /cache/build/libepoxy "$SRC/libepoxy-1.5.10" \
        --cross-file=/engine/docker/qnx-armv7.ini \
        --prefix="$PREFIX" --buildtype=release --default-library=static \
        -Dglx=no -Dx11=false -Degl=yes -Dtests=false -Ddocs=false
    ninja -C /cache/build/libepoxy -j"$J"
    ninja -C /cache/build/libepoxy install
fi

# libxkbcommon: keymap handling for WPEPlatform, no X11/Wayland tools.
if [ ! -f "$PREFIX/lib/libxkbcommon.a" ]; then
    rm -rf /cache/build/libxkbcommon
    meson setup /cache/build/libxkbcommon "$SRC/libxkbcommon-1.7.0" \
        --cross-file=/engine/docker/qnx-armv7.ini \
        --prefix="$PREFIX" --buildtype=release --default-library=static \
        -Denable-x11=false -Denable-wayland=false -Denable-tools=false \
        -Denable-docs=false
    # xkbcommon always declares its test programs; building only the library
    # avoids the ICU-dependent test-keysym on QNX.
    ninja -C /cache/build/libxkbcommon -j"$J" libxkbcommon.a libxkbregistry.a
    meson install -C /cache/build/libxkbcommon --no-rebuild
    # meson install --no-rebuild skips the generated headers/pc in this build.
    mkdir -p "$PREFIX/include/xkbcommon"
    cp "$SRC"/libxkbcommon-1.7.0/include/xkbcommon/*.h "$PREFIX/include/xkbcommon/"
    cp /cache/build/libxkbcommon/meson-private/xkbcommon.pc "$PREFIX/lib/pkgconfig/"
    cp /cache/build/libxkbcommon/meson-private/xkbregistry.pc "$PREFIX/lib/pkgconfig/"
    [ -f /cache/build/libxkbcommon/libxkbregistry.a ] && cp /cache/build/libxkbcommon/libxkbregistry.a "$PREFIX/lib/"
fi

echo "libwebp/libepoxy/libxkbcommon installed in $PREFIX"
ls -lh "$PREFIX/lib/libwebp.a" "$PREFIX/lib/libwebpdemux.a" \
      "$PREFIX/lib/libepoxy.a" "$PREFIX/lib/libxkbcommon.a" 2>/dev/null
