#!/bin/bash
# Brotli + WOFF2 for BB10 (WPE's USE_WOFF2), installed into /opt/bb10-wpe.
set -euo pipefail
PREFIX=/opt/bb10-wpe
SRC=/cache/src
J=${JLEVEL:-4}

cd "$SRC"

if [ ! -f "$PREFIX/lib/libbrotlidec.a" ]; then
    rm -rf /cache/build/brotli
    cmake -S "$SRC/brotli-1.1.0" -B /cache/build/brotli -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=/engine/docker/bb10-cxx20-wpe.cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DBUILD_SHARED_LIBS=OFF -DBROTLI_DISABLE_TESTS=ON
    cmake --build /cache/build/brotli -j"$J"
    cmake --install /cache/build/brotli
fi

if [ ! -f "$PREFIX/lib/libwoff2dec.a" ]; then
    rm -rf /cache/build/woff2
    cmake -S "$SRC/woff2-1.0.2" -B /cache/build/woff2 -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=/engine/docker/bb10-cxx20-wpe.cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_PREFIX_PATH="$PREFIX" -DBUILD_SHARED_LIBS=OFF \
        -DCANONICAL_PREFIXES=ON
    # Only the decoder libraries are needed; the tools fail to link brotlicommon
    # explicitly with this CMake version, and WebKit does not use them.
    cmake --build /cache/build/woff2 -j"$J" --target woff2common woff2dec
    mkdir -p "$PREFIX/lib" "$PREFIX/include/woff2"
    cp /cache/build/woff2/libwoff2common.a /cache/build/woff2/libwoff2dec.a "$PREFIX/lib/"
    cp "$SRC"/woff2-1.0.2/include/woff2/*.h "$PREFIX/include/woff2/"
fi

# WebKit's FindWOFF2 uses pkg-config for the version and library hints.
mkdir -p "$PREFIX/lib/pkgconfig"
cat > "$PREFIX/lib/pkgconfig/libwoff2common.pc" <<EOF
prefix=$PREFIX
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: libwoff2common
Description: WOFF2 common library
Version: 1.0.2
Libs: -L\${libdir} -lwoff2common
Cflags: -I\${includedir}
EOF
cat > "$PREFIX/lib/pkgconfig/libwoff2dec.pc" <<EOF
prefix=$PREFIX
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: libwoff2dec
Description: WOFF2 decoder
Version: 1.0.2
Requires: libwoff2common
Libs: -L\${libdir} -lwoff2dec -lbrotlidec
Cflags: -I\${includedir}
EOF

echo "brotli/woff2 installed in $PREFIX"
ls -lh "$PREFIX/lib"/libbrotli*.a "$PREFIX/lib"/libwoff2*.a 2>/dev/null
