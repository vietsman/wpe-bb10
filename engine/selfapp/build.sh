#!/bin/bash
# Build the self-contained Browser10 test app: one .bar with the engine
# library, the WebProcess/NetworkProcess, the injected bundle, ICU, fonts and
# certificates inside the app package.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
STAGE="$ROOT/selfapp/stage"
BUILD=docker
CONTAINER_BUILD=bb10-wpe-build
CONTAINER_NDK=bb10-wpe-dev

rm -rf "$STAGE"
mkdir -p "$STAGE/native"/{lib/gio/modules,lib/wpe-webkit-2.0/injected-bundle,libexec/wpe-webkit-2.0,share/icu,etc/fonts,etc/ssl/certs,tmp,chrome}

echo "== compiling engine library and app binary"
docker exec "$CONTAINER_BUILD" bash -lc '
set -e
export PKG_CONFIG_LIBDIR=/opt/bb10-wpe/lib/pkgconfig PKG_CONFIG_PATH=/opt/bb10-wpe/lib/pkgconfig
PKGS="wpe-webkit-2.0 wpe-platform-bb10-2.0 libsoup-3.0 gio-2.0 gio-unix-2.0"
/opt/bb10-cxx20/bin/bb10-clang++ -mthumb -O2 -std=c++20 -fPIC -shared \
  $(pkg-config --cflags $PKGS) \
  -I/opt/bb10-wpe/include/libpng16 -Dmain=engine_main \
  /engine/service/engine-service.cpp \
  -o /engine/selfapp/stage/native/lib/libbb10engine.so \
  $(pkg-config --libs $PKGS) \
  -L/opt/bb10-wpe/lib -lpng16 -lz -lm -lsocket -lscreen -lbps \
  -Wl,-rpath-link,/opt/bb10-wpe/lib
/opt/bb10-cxx20/bin/bb10-clang -mthumb -O2 -std=gnu99 -x c -Dmain=app_main \
  -c /engine/debugapp/native/browser.c -o /tmp/self-browser.o
/opt/bb10-cxx20/bin/bb10-clang++ -mthumb -O2 -std=c++20 \
  /engine/selfapp/native/main.cpp /tmp/self-browser.o \
  -o /engine/selfapp/stage/native/main \
  -lscreen -lbps -lsocket
'

echo "== staging runtime files"
P="$ROOT/.cache/prefix"
N="$STAGE/native"
cp "$ROOT/build/bb10-engine" /dev/null 2>/dev/null || true
cp "$ROOT/.cache/build/wpe-dfg/lib/libWPEWebKit-2.0.so.1.11.7" "$N/lib/"
ln -sf libWPEWebKit-2.0.so.1.11.7 "$N/lib/libWPEWebKit-2.0.so.1"
ln -sf libWPEWebKit-2.0.so.1 "$N/lib/libWPEWebKit-2.0.so"
for f in libglib-2.0.so.0.8000.5 libgobject-2.0.so.0.8000.5 libgio-2.0.so.0.8000.5 \
         libgmodule-2.0.so.0.8000.5 libgthread-2.0.so.0.8000.5 \
         libgirepository-2.0.so.0.8000.5 libsoup-3.0.so.0.7.1 libnghttp2.so.42 libpsl.so.8; do
    cp "$P/lib/$f" "$N/lib/"
done
ln -sf libglib-2.0.so.0.8000.5 "$N/lib/libglib-2.0.so.0"
ln -sf libgobject-2.0.so.0.8000.5 "$N/lib/libgobject-2.0.so.0"
ln -sf libgio-2.0.so.0.8000.5 "$N/lib/libgio-2.0.so.0"
ln -sf libgmodule-2.0.so.0.8000.5 "$N/lib/libgmodule-2.0.so.0"
ln -sf libgthread-2.0.so.0.8000.5 "$N/lib/libgthread-2.0.so.0"
ln -sf libgirepository-2.0.so.0.8000.5 "$N/lib/libgirepository-2.0.so.0"
ln -sf libsoup-3.0.so.0.7.1 "$N/lib/libsoup-3.0.so.0"
cp "$P"/lib/gio/modules/*.so "$N/lib/gio/modules/"
cp "$ROOT/.cache/build/wpe-dfg/lib/libWPEInjectedBundle.so" "$N/lib/wpe-webkit-2.0/injected-bundle/"
cp "$ROOT/.cache/build/wpe-dfg/bin/WPEWebProcess" "$ROOT/.cache/build/wpe-dfg/bin/WPENetworkProcess" "$N/libexec/wpe-webkit-2.0/"
cp "$P/share/icu/76.1/icudt76l.dat" "$N/share/icu/icudt76l.dat"
cp -RL "$P/etc/fonts/." "$N/etc/fonts/"
cp "$ROOT/selfapp/support/ca-certificates.crt" "$N/etc/ssl/certs/ca-certificates.crt"
cat > "$N/round.html" <<'HTML'
<html><head><title>COLOR</title></head><body style="margin:0;background:#e00;color:#fff;font-size:48px"><script>
var c = ['#e00', '#0a0', '#00c'];
var i = 0;
setInterval(function() { document.body.style.background = c[i++ % 3]; }, 700);
</script>COLOR</body></html>
HTML
cp "$ROOT/selfapp/native/app_icon.png" "$N/"
cp "$ROOT/selfapp/native/bar-descriptor.xml" "$N/"
cp "$ROOT/selfapp/native/chrome/index.html" "$N/chrome/index.html"
cat > "$N/script.txt" <<'SCRIPT'
sleep 1500
view create
sleep 500
view html /apps/io.github.browser10.selfapp.testDev_r10_selfapp5387222b/native/round.html
sleep 600000
SCRIPT
(cd "$N" && find lib libexec share/icu etc/ssl -type f | LC_ALL=C sort | xargs cat | md5 -q) > "$N/STAGE_ID"

echo "== packaging"
docker exec "$CONTAINER_NDK" bash -lc "source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1; cd /engine/selfapp/stage/native && blackberry-nativepackager -package /engine/selfapp/Browser10Self.bar -devMode bar-descriptor.xml 2>&1 | tail -1"
ls -lh "$ROOT/selfapp/Browser10Self.bar"
