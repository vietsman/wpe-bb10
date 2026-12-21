#!/bin/bash
# libgpg-error + libgcrypt + libtasn1 for BB10, installed into /opt/bb10-wpe.
# WPE 2.54's OptionsWPE.cmake requires LibGcrypt and Tasn1 unconditionally.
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

# libgpg-error 1.50.
if [ ! -f "$PREFIX/lib/libgpg-error.a" ]; then
    if [ ! -d libgpg-error-1.50 ]; then
        [ -f libgpg-error-1.50.tar.bz2 ] || curl -fsSL \
            https://gnupg.org/ftp/gcrypt/libgpg-error/libgpg-error-1.50.tar.bz2 \
            -o libgpg-error-1.50.tar.bz2
        tar xf libgpg-error-1.50.tar.bz2
    fi
    cd libgpg-error-1.50
    # libgpg-error ships per-OS pthread lock layouts. QNX's pthread_mutex_t is
    # struct _sync: { union {u32,u32}; u32 owner } = 8 bytes, align 4.
    cat > src/syscfg/lock-obj-pub.arm-unknown-nto-qnx.h <<'EOF'
## lock-obj-pub.arm-unknown-nto-qnx.h
## File created for BB10 - DO NOT EDIT
## To be included by mkheader into gpg-error.h

typedef struct
{
  long _vers;
  union {
    volatile char _priv[8];
    long _x_align;
    long *_xp_align;
  } u;
} gpgrt_lock_t;

#define GPGRT_LOCK_INITIALIZER {1,{{0,0,0,0,0,0,0,0}}}
##
## Local Variables:
## mode: c
## buffer-read-only: t
## End:
##
EOF
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static --disable-doc --disable-tests \
        --disable-languages CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
    cd "$SRC"
fi

# libgcrypt 1.11.0 (no asm: no ARM perlasm validation under QNX).
if [ ! -f "$PREFIX/lib/libgcrypt.a" ]; then
    if [ ! -d libgcrypt-1.11.0 ]; then
        [ -f libgcrypt-1.11.0.tar.bz2 ] || curl -fsSL \
            https://gnupg.org/ftp/gcrypt/libgcrypt/libgcrypt-1.11.0.tar.bz2 \
            -o libgcrypt-1.11.0.tar.bz2
        tar xf libgcrypt-1.11.0.tar.bz2
    fi
    cd libgcrypt-1.11.0
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static --disable-asm --disable-doc \
        CFLAGS="-O2 -fPIC -I/engine/docker/shims"
    make -j"$J"
    make install
    cd "$SRC"
fi

# libtasn1 4.20.
if [ ! -f "$PREFIX/lib/libtasn1.a" ]; then
    if [ ! -d libtasn1-4.19.0 ]; then
        [ -f libtasn1-4.19.0.tar.gz ] || curl -fsSL \
            https://ftp.gnu.org/gnu/libtasn1/libtasn1-4.19.0.tar.gz \
            -o libtasn1-4.19.0.tar.gz
        tar xf libtasn1-4.19.0.tar.gz
    fi
    cd libtasn1-4.19.0
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static --disable-doc \
        CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
    cd "$SRC"
fi

echo "libgpg-error/libgcrypt/libtasn1 installed in $PREFIX"
ls -lh "$PREFIX/lib"/libgpg-error.a "$PREFIX/lib"/libgcrypt.a "$PREFIX/lib"/libtasn1.a 2>/dev/null
