#!/bin/bash
# libxml2 + SQLite for BB10, installed into /opt/bb10-wpe.
set -euo pipefail
PREFIX=/opt/bb10-wpe
SRC=/cache/src
HOST=arm-unknown-nto-qnx6.5.0eabi
J=${JLEVEL:-4}
export CC=/opt/bb10-cxx20/bin/bb10-clang
export CXX=/opt/bb10-cxx20/bin/bb10-clang++
export AR=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-ar
export RANLIB=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-ranlib
export STRIP=/opt/bb10-toolchain/bin/arm-unknown-nto-qnx6.5.0eabi-strip
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig:/opt/bb10-sdk/target/qnx6/armle-v7/usr/lib/pkgconfig"

if [ ! -f "$PREFIX/lib/libxml2.a" ]; then
    cd "$SRC"
    rm -rf libxml2-2.13.5
    tar xf libxml2-2.13.5.tar.xz
    cd libxml2-2.13.5
    ./configure --host="$HOST" --prefix="$PREFIX" \
        --disable-shared --enable-static \
        --without-python --without-lzma --without-zlib \
        CFLAGS="-O2 -fPIC"
    make -j"$J"
    make install
fi

if [ ! -f "$PREFIX/lib/libsqlite3.a" ]; then
    SQLITE_DIR="$SRC/sqlite-amalgamation-3460100"
    [ -f "$SQLITE_DIR/sqlite3.c" ] || SQLITE_DIR="$SQLITE_DIR/sqlite-amalgamation-3460100"
    cd "$SQLITE_DIR"
    "$CC" -O2 -fPIC -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION \
        -DSQLITE_ENABLE_COLUMN_METADATA -DSQLITE_ENABLE_FTS5 \
        -DSQLITE_ENABLE_RTREE -c sqlite3.c -o sqlite3.o
    "$AR" rcs "$PREFIX/lib/libsqlite3.a" sqlite3.o
    "$RANLIB" "$PREFIX/lib/libsqlite3.a"
    mkdir -p "$PREFIX/include" "$PREFIX/lib/pkgconfig"
    cp sqlite3.h sqlite3ext.h "$PREFIX/include/"
fi

echo "libxml2/SQLite installed in $PREFIX"
ls -lh "$PREFIX/lib/libxml2.a" "$PREFIX/lib/libsqlite3.a"
