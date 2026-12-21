#!/bin/sh
# Runs inside the build container: deploy the current runtime to the USB phone.
set -e
D=/accounts/1000/shared/misc/bb10-wpe
P=bb10root
LIB=/cache/build/wpe-dfg/lib/libWPEWebKit-2.0.so.1.11.7
WPROC=/cache/build/wpe-dfg/bin/WPEWebProcess
ENGINE=/engine/build/bb10-engine

echo "== stopping"
ssh $P 'export PATH=/proc/boot:$PATH; for p in $(pidin ar | awk "\$2 == \"app/native/browser\" || \$2 == \"/bin/webkit-launcher\" || \$2 ~ /bb10-engine$/ || \$2 ~ /WPE.*Process$/ {print \$1}"); do slay -f $p; done; sleep 2; echo stopped'

echo "== copying"
scp -O -q "$LIB" "$P:$D/lib/libWPEWebKit-2.0.so.1.deploy"
scp -O -q "$WPROC" "$P:$D/libexec/wpe-webkit-2.0/WPEWebProcess.deploy"
scp -O -q "$ENGINE" "$P:$D/bb10-engine.deploy"

echo "== installing"
ssh $P "export PATH=/proc/boot:\$PATH; cd $D/lib; for f in libWPEWebKit-2.0.so libWPEWebKit-2.0.so.1 libWPEWebKit-2.0.so.1.11.7; do cp -f libWPEWebKit-2.0.so.1.deploy \$f.tmp && mv -f \$f.tmp \$f && /proc/boot/pathtrust \$f; done; rm -f libWPEWebKit-2.0.so.1.deploy; ln -sf /base/usr/lib/libGLESv2.so.1 libGLESv2.so.2; ln -sf /base/usr/lib/libEGL.so.1 libEGL.so.2; cd ../libexec/wpe-webkit-2.0; mv -f WPEWebProcess.deploy WPEWebProcess; chmod +x WPEWebProcess; /proc/boot/pathtrust WPEWebProcess; cd $D; mv -f bb10-engine.deploy bb10-engine; chmod +x bb10-engine; /proc/boot/pathtrust bb10-engine; LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib $D/wpe-loadcheck"
echo "== done"
