#!/bin/sh
# Runs ON the phone: start the Brochure shell with the BB10 WPE runtime.
export PATH=/proc/boot:$PATH
D=/accounts/1000/shared/misc/bb10-wpe
cd "$D" || exit 1
export GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960
export ADRENO=A225
export BROCHURE_CHROME_ROOT=$D/brochure-chrome
export BROCHURE_AUTOTEST=${BROCHURE_AUTOTEST:-1}
export LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib
export GIO_EXTRA_MODULES=$D/lib/gio/modules
export SSL_CERT_FILE=$D/etc/ssl/certs/ca-certificates.crt
export WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0
export WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle
export ICU_DATA=$D/share/icu
export FONTCONFIG_FILE=$D/etc/fonts/fonts.conf
export HOME=$D
export TMPDIR=$D/tmp
exec "$D/brochure-shell"
