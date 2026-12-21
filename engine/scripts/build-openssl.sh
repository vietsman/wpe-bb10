#!/bin/bash
# OpenSSL 3.5.7 for BB10 (ARMv7, no-asm), installed into /opt/bb10-wpe.
# Used by glib-networking's OpenSSL GIO TLS backend (libsoup TLS).
set -euo pipefail
PREFIX=/opt/bb10-wpe
SRC=/cache/src
export PATH=/opt/bb10-cxx20/bin:$PATH
export CC=/opt/bb10-cxx20/bin/bb10-clang
export AR=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-ar
export RANLIB=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-ranlib
export MAKEDEPPROG=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-gcc
# Do not set CROSS_COMPILE: OpenSSL would prepend it to the already-absolute CC.

if [ ! -f "$PREFIX/lib/libssl.a" ]; then
    cd "$SRC/openssl-3.5.7"
    # QNX has no OpenSSL target; linux-armv4 is the closest. no-asm avoids the
    # perlasm ARM assembly; no-shared/no-module keep everything static.
    # no-afalgeng drops the Linux AF_ALG engine; no-engine drops engines.
    ./Configure linux-armv4 no-asm no-shared no-module no-engine \
        no-tests no-docs no-afalgeng \
        --prefix="$PREFIX" --openssldir="$PREFIX/etc/ssl" \
        -DOPENSSL_NO_SECURE_MEMORY -DOPENSSL_NO_ASYNC \
        -I/engine/docker/shims -O2 -fPIC
    make -j"${JLEVEL:-4}" build_libs
    make install_sw
fi

# QNX has dlopen() in libc and no libatomic: drop them from the static link
# flags so pkg-config consumers can link libssl.a/libcrypto.a.
sed -i 's/ -ldl//; s/ -latomic//' "$PREFIX/lib/pkgconfig/libcrypto.pc"
sed -i 's/ -ldl//; s/ -latomic//' "$PREFIX/lib/pkgconfig/libssl.pc"

echo "OpenSSL installed in $PREFIX"
ls -lh "$PREFIX/lib/libssl.a" "$PREFIX/lib/libcrypto.a"
