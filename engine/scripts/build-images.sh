#!/bin/bash
# libjpeg-turbo + libpng for BB10 (Skia codecs), installed into /opt/bb10-wpe.
set -euo pipefail
PREFIX=/opt/bb10-wpe
SRC=/cache/src
J=${JLEVEL:-4}

cd "$SRC"

if [ ! -f "$PREFIX/lib/libjpeg.a" ]; then
    rm -rf /cache/build/libjpeg-turbo
    cmake -S "$SRC/libjpeg-turbo-3.0.4" -B /cache/build/libjpeg-turbo -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=/engine/docker/bb10-cxx20-wpe.cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_SIMD=0 \
        -DWITH_TURBOJPEG=OFF -DWITH_JAVA=OFF -DWITH_TESTS=OFF
    cmake --build /cache/build/libjpeg-turbo -j"$J"
    cmake --install /cache/build/libjpeg-turbo
fi

if [ ! -f "$PREFIX/lib/libpng16.a" ]; then
    rm -rf /cache/build/libpng
    cmake -S "$SRC/libpng-1.6.43" -B /cache/build/libpng -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=/engine/docker/bb10-cxx20-wpe.cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DPNG_SHARED=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF -DPNG_TOOLS=OFF \
        -DPNG_FRAMEWORK=OFF -DCMAKE_PREFIX_PATH="$PREFIX"
    cmake --build /cache/build/libpng -j"$J"
    cmake --install /cache/build/libpng
fi

echo "libjpeg-turbo/libpng installed in $PREFIX"
ls -lh "$PREFIX/lib"/libjpeg.a "$PREFIX/lib"/libpng16.a 2>/dev/null
