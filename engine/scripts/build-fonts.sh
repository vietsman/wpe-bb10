#!/bin/bash
# freetype + harfbuzz + fontconfig for BB10, installed into /opt/bb10-wpe.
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

# ICU was installed from the CMake build without .pc files.
if [ ! -f "$PREFIX/lib/pkgconfig/icu-uc.pc" ]; then
    mkdir -p "$PREFIX/lib/pkgconfig"
    cat > "$PREFIX/lib/pkgconfig/icu-uc.pc" <<EOF
prefix=$PREFIX
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: icu-uc
Description: ICU common library
Version: 76.1
Libs: -L\${libdir} -lsicuuc -lsicudata
Cflags: -I\${includedir}
EOF
    cat > "$PREFIX/lib/pkgconfig/icu-i18n.pc" <<EOF
prefix=$PREFIX
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: icu-i18n
Description: ICU i18n library
Version: 76.1
Requires: icu-uc
Libs: -L\${libdir} -lsicui18n
Cflags: -I\${includedir}
EOF
fi

# FreeType 2.13.3.
if [ ! -f "$PREFIX/lib/libfreetype.a" ]; then
    if [ ! -d freetype-2.13.3 ]; then
        [ -f freetype-2.13.3.tar.xz ] || curl -fsSL \
            https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz \
            -o freetype-2.13.3.tar.xz
        tar xf freetype-2.13.3.tar.xz
    fi
    cd freetype-2.13.3
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static \
        --without-harfbuzz --without-bzip2 --without-png --without-brotli \
        CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
    cd "$SRC"
fi

# HarfBuzz 9.0.0 (freetype + ICU + glib supported).
if [ ! -f "$PREFIX/lib/libharfbuzz.a" ]; then
    if [ ! -d harfbuzz-9.0.0 ]; then
        [ -f harfbuzz-9.0.0.tar.xz ] || curl -fsSL \
            https://github.com/harfbuzz/harfbuzz/releases/download/9.0.0/harfbuzz-9.0.0.tar.xz \
            -o harfbuzz-9.0.0.tar.xz
        tar xf harfbuzz-9.0.0.tar.xz
    fi
    rm -rf /cache/build/harfbuzz
    meson setup /cache/build/harfbuzz "$SRC/harfbuzz-9.0.0" \
        --cross-file=/engine/docker/qnx-armv7.ini \
        --prefix="$PREFIX" --buildtype=release --default-library=static \
        -Dfreetype=enabled -Dicu=enabled -Dglib=enabled \
        -Dgobject=disabled -Dcairo=disabled -Dchafa=disabled \
        -Dgraphite2=disabled -Dintrospection=disabled \
        -Dtests=disabled -Ddocs=disabled -Dutilities=disabled
    ninja -C /cache/build/harfbuzz -j"$J"
    ninja -C /cache/build/harfbuzz install
fi

# Fontconfig 2.15.0 (libxml2 backend, no gperf tables needed at runtime).
if [ ! -f "$PREFIX/lib/libfontconfig.a" ]; then
    if [ ! -d fontconfig-2.15.0 ]; then
        [ -f fontconfig-2.15.0.tar.xz ] || curl -fsSL \
            https://www.freedesktop.org/software/fontconfig/release/fontconfig-2.15.0.tar.xz \
            -o fontconfig-2.15.0.tar.xz
        tar xf fontconfig-2.15.0.tar.xz
    fi
    rm -rf /cache/build/fontconfig
    meson setup /cache/build/fontconfig "$SRC/fontconfig-2.15.0" \
        --cross-file=/engine/docker/qnx-armv7.ini \
        --prefix="$PREFIX" --buildtype=release --default-library=static \
        -Dtests=disabled -Dtools=disabled -Ddoc=disabled \
        -Dnls=disabled -Dcache-build=disabled
    ninja -C /cache/build/fontconfig -j"$J"
    ninja -C /cache/build/fontconfig install
fi

echo "freetype/harfbuzz/fontconfig installed in $PREFIX"
ls -lh "$PREFIX/lib/libfreetype.a" "$PREFIX/lib/libharfbuzz.a" "$PREFIX/lib/libfontconfig.a" 2>/dev/null
