#!/bin/bash
# ICU 76.1: host tools, then a BB10 (QNX 6.6 / ARMv7) cross build into /opt/bb10-wpe.
set -euo pipefail

URL=https://github.com/unicode-org/icu/releases/download/release-76-1/icu4c-76_1-src.tgz
SHA256=dfacb46bfe4747410472ce3e1144bf28a102feeaa4e3875bac9b4c6cf30f4f3e
TGZ=/cache/src/icu4c-76_1-src.tgz
HOST=/cache/icu-host
PREFIX=/opt/bb10-wpe
J=${JLEVEL:-4}

mkdir -p /cache/src /cache/build "$HOST" "$PREFIX"
if [ ! -f "$TGZ" ]; then
    curl -fL "$URL" -o "$TGZ"
fi
echo "$SHA256  $TGZ" | sha256sum -c -

if [ ! -d /cache/src/icu-host-src ]; then
    mkdir -p /cache/src/icu-host-src
    tar xzf "$TGZ" -C /cache/src/icu-host-src --strip-components=1
fi
if [ ! -x "$HOST/bin/genccode" ]; then
    cd /cache/src/icu-host-src/source
    ./runConfigureICU Linux --prefix="$HOST" \
        --disable-samples --disable-tests --disable-extras
    make -j"$J"
    make install
fi

if [ ! -d /cache/src/icu-cross-src ]; then
    mkdir -p /cache/src/icu-cross-src
    tar xzf "$TGZ" -C /cache/src/icu-cross-src --strip-components=1
fi
cd /cache/src/icu-cross-src/source
./configure --host=arm-unknown-nto-qnx6.5.0eabi --build=x86_64-pc-linux-gnu \
    --with-cross-build=/cache/src/icu-host-src/source --prefix="$PREFIX" \
    --disable-samples --disable-tests --disable-extras \
    --enable-static --disable-shared --with-data-packaging=archive \
    CC=/opt/bb10-cxx20/bin/bb10-clang \
    CXX=/opt/bb10-cxx20/bin/bb10-clang++ \
    CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC"

# Build only the libraries and data.  The target tools (tools/ctestfw) include
# <uchar.h>, which QNX 6.6 does not provide in C mode; the host tools are what
# the cross build actually needs.
make -j"$J" -C stubdata all
make -j"$J" -C common all
make -j"$J" -C i18n all
make -j"$J" -C io all
make -j"$J" -C data all
make -C stubdata install
make -C common install
make -C i18n install
make -C io install
make -C data install

# ICU names static libraries libsicu*.a; CMake's FindICU looks for libicu*.a.
ln -sf libsicuuc.a "$PREFIX/lib/libicuuc.a"
ln -sf libsicui18n.a "$PREFIX/lib/libicui18n.a"
ln -sf libsicudata.a "$PREFIX/lib/libicudata.a"
ln -sf libsicuio.a "$PREFIX/lib/libicuio.a"

echo "ICU installed in $PREFIX"
ls -l "$PREFIX/lib"/libicu*.a "$PREFIX/share/icu/76.1/icudt76l.dat" 2>/dev/null || true
