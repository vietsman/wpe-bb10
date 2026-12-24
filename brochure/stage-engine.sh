#!/bin/sh
# Stage the WPE engine runtime into stage/native/engine so the Brochure
# package is self-contained:
#   - bb10-engine built from a snapshot of engine-service.cpp,
#   - the WPE library and child processes from the verified runtime snapshot
#     (runtime/wpe),
#   - GLib/soup, ICU, fonts and the CA bundle.
#
# Read-only use of the shared engine tree: nothing under engine/ is changed.
set -eu
repo=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$repo/../engine" && pwd)
stage="$repo/stage/native/engine"
P="$engine/.cache/prefix"
S="${WPE_RUNTIME:-$repo/runtime/wpe}"

rm -rf "$repo/stage"
mkdir -p "$stage"/lib/gio/modules "$stage"/lib/wpe-webkit-2.0/injected-bundle \
    "$stage"/libexec/wpe-webkit-2.0 "$stage"/share/icu "$stage"/etc/fonts \
    "$stage"/etc/ssl/certs "$stage"/tmp "$repo/stage/src"

# 1. Snapshot the engine service source, then build it against the prefix.
cp "$engine/service/engine-service.cpp" "$repo/stage/src/engine-service.cpp"
docker cp "$repo/stage/src/engine-service.cpp" bb10-wpe-build:/tmp/engine-service.cpp >/dev/null
docker exec bb10-wpe-build bash -lc '
    set -e
    export PKG_CONFIG_LIBDIR=/opt/bb10-wpe/lib/pkgconfig PKG_CONFIG_PATH=/opt/bb10-wpe/lib/pkgconfig
    PKGS="wpe-webkit-2.0 wpe-platform-bb10-2.0 libsoup-3.0 gio-2.0 gio-unix-2.0"
    /opt/bb10-cxx20/bin/bb10-clang++ -mthumb -O2 -std=c++20 \
        $(pkg-config --cflags $PKGS) -I/opt/bb10-wpe/include/libpng16 \
        /tmp/engine-service.cpp -o /tmp/bb10-engine \
        $(pkg-config --libs $PKGS) \
        -L/opt/bb10-wpe/lib -lpng16 -lz -lm -lsocket -lscreen -lbps \
        -Wl,-rpath-link,/opt/bb10-wpe/lib
' >/dev/null
docker cp bb10-wpe-build:/tmp/bb10-engine "$stage/bb10-engine" >/dev/null
chmod 755 "$stage/bb10-engine"

# 2. WPE runtime: the snapshot verified on the phone (the installed prefix
# build cannot create an EGL display in its WebProcess).
cp "$S/libWPEWebKit-2.0.so.1.11.7" "$stage/lib/"
ln -sf libWPEWebKit-2.0.so.1.11.7 "$stage/lib/libWPEWebKit-2.0.so.1"
ln -sf libWPEWebKit-2.0.so.1 "$stage/lib/libWPEWebKit-2.0.so"
cp "$S/libexec/wpe-webkit-2.0/WPEWebProcess" "$S/libexec/wpe-webkit-2.0/WPENetworkProcess" \
    "$stage/libexec/wpe-webkit-2.0/"
cp "$S/injected-bundle/libWPEInjectedBundle.so" "$stage/lib/wpe-webkit-2.0/injected-bundle/"

# 3. GLib/GIO/soup and data files.
for f in libglib-2.0.so.0.8000.5 libgobject-2.0.so.0.8000.5 libgio-2.0.so.0.8000.5 \
         libgmodule-2.0.so.0.8000.5 libgthread-2.0.so.0.8000.5 \
         libgirepository-2.0.so.0.8000.5 libsoup-3.0.so.0.7.1 libnghttp2.so.42 libpsl.so.8; do
    cp "$P/lib/$f" "$stage/lib/"
done
ln -sf libglib-2.0.so.0.8000.5 "$stage/lib/libglib-2.0.so.0"
ln -sf libgobject-2.0.so.0.8000.5 "$stage/lib/libgobject-2.0.so.0"
ln -sf libgio-2.0.so.0.8000.5 "$stage/lib/libgio-2.0.so.0"
ln -sf libgmodule-2.0.so.0.8000.5 "$stage/lib/libgmodule-2.0.so.0"
ln -sf libgthread-2.0.so.0.8000.5 "$stage/lib/libgthread-2.0.so.0"
ln -sf libgirepository-2.0.so.0.8000.5 "$stage/lib/libgirepository-2.0.so.0"
ln -sf libsoup-3.0.so.0.7.1 "$stage/lib/libsoup-3.0.so.0"
cp "$P"/lib/gio/modules/*.so "$stage/lib/gio/modules/"
# ICU looks for the data file directly in ICU_DATA.
cp -L "$P/share/icu/76.1/icudt76l.dat" "$stage/share/icu/icudt76l.dat"
cp -RL "$P/etc/fonts/." "$stage/etc/fonts/"
cp "$engine/selfapp/support/ca-certificates.crt" "$stage/etc/ssl/certs/ca-certificates.crt"

# Identifies this staged tree; the app reuses its /tmp (RAM) copy only while
# this id matches, and re-stages after every rebuild.
date +%s > "$stage/STAGE_ID"

echo "== staged engine runtime"
(cd "$stage" && md5sum bb10-engine lib/libWPEWebKit-2.0.so.1.11.7 libexec/wpe-webkit-2.0/WPEWebProcess)
du -sh "$stage"
