#!/bin/sh
# Verified fallback configuration (2026-12-22): shared-memory presentation.
# Direct rendering is opt-in (BB10_DIRECT=1) and did not present on the
# Adreno driver; this configuration showed whatismybrowser.com on the panel.
D=/accounts/1000/shared/misc/bb10-wpe
export PATH=/proc/boot:$PATH
slay -f bb10-engine 2>/dev/null
slay -f WPEWebProcess 2>/dev/null
slay -f WPENetworkProcess 2>/dev/null
sleep 1
cd $D
env \
  LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib \
  GIO_EXTRA_MODULES=$D/lib/gio/modules \
  SSL_CERT_FILE=$D/etc/ssl/certs/ca-certificates.crt \
  WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0 \
  WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle \
  ICU_DATA=$D/share/icu \
  FONTCONFIG_FILE=$D/etc/fonts/fonts.conf \
  HOME=$D TMPDIR=$D/tmp \
  GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960 ADRENO=A225 \
  BB10_ENGINE_AUTO_RESTART=1 \
  BB10_ENGINE_PORT=8765 BB10_ENGINE_TOKEN=gate0token \
  $D/bb10-engine </dev/null >/tmp/bb10-engine.log 2>&1 &
sleep 2
echo engine-started
