#!/bin/bash
# glib-networking (OpenSSL backend) for BB10, installed into /opt/bb10-wpe.
# Provides the GIO TLS backend libsoup3 uses for HTTPS.
set -euo pipefail
PREFIX=/opt/bb10-wpe
SRC=/cache/src
J=${JLEVEL:-4}
export PATH=/opt/bb10-cxx20/bin:$PATH
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"

cd "$SRC/glib-networking-2.80.0"
if grep -q "if get_option('installed_tests')" tls/meson.build; then
    echo "already applied: 0020-glib-networking-skip-tests.patch"
else
    patch -p1 < /engine/patches/0020-glib-networking-skip-tests.patch
fi

rm -rf /cache/build/glib-networking
meson setup /cache/build/glib-networking "$SRC/glib-networking-2.80.0" \
    --cross-file=/engine/docker/qnx-armv7.ini \
    --prefix="$PREFIX" --buildtype=release \
    -Dgnutls=disabled -Dopenssl=enabled \
    -Dlibproxy=disabled -Dgnome_proxy=disabled \
    -Dinstalled_tests=false
ninja -C /cache/build/glib-networking -j"$J"
# The install step runs the target gio-querymodules through qemu; that cannot
# work for QNX, but the module itself is installed before the script fails.
# The module cache is regenerated on the phone (gio-querymodules) at deploy.
ninja -C /cache/build/glib-networking install || true
[ -f "$PREFIX/lib/gio/modules/libgioopenssl.so" ] || {
    echo "libgioopenssl.so was not installed" >&2
    exit 1
}

echo "glib-networking installed in $PREFIX"
ls -lh "$PREFIX"/lib/gio/modules/*.so 2>/dev/null
