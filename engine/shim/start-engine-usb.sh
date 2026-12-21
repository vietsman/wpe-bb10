#!/bin/sh
# Runs inside the build container: restart bb10-engine on the USB phone with
# the GPU environment and WebProcess auto-restart enabled.
set -e
D=/accounts/1000/shared/misc/bb10-wpe
P=bb10root
PORT=${1:-8765}

ssh $P "export PATH=/proc/boot:\$PATH; slay -f bb10-engine 2>/dev/null; slay -f WPEWebProcess 2>/dev/null; slay -f WPENetworkProcess 2>/dev/null; sleep 1"
ssh $P "cd $D; (env \
  LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib \
  GIO_EXTRA_MODULES=$D/lib/gio/modules \
  SSL_CERT_FILE=$D/etc/ssl/certs/ca-certificates.crt \
  WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0 \
  WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle \
  ICU_DATA=$D/share/icu \
  FONTCONFIG_FILE=$D/etc/fonts/fonts.conf \
  HOME=$D TMPDIR=$D/tmp \
  GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960 ADRENO=A225 \
  JSC_gcMaxHeapSize='${JSC_gcMaxHeapSize:-}' BB10_ENGINE_AUTO_RESTART=1 BB10_DUMP_DIRECT='${BB10_DUMP_DIRECT:-}' BB10_DIRECT_Z='${BB10_DIRECT_Z:-}' \
  BB10_ENGINE_PORT=$PORT BB10_ENGINE_TOKEN=gate0token \
  $D/bb10-engine </dev/null >/tmp/bb10-engine.log 2>&1 &); sleep 2; echo engine-started"
