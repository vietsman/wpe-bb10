#!/bin/sh
# Runs INSIDE bb10-wpe-dev: push the freshly built WebKit library and child
# processes to the USB phone, then optionally run a phone-side test script.
#
# Usage: deploy-debug-engine.sh [test-name]
#   test-name: scheme|html|data|file (passed to test-on-phone.sh)
set -eu
HOST=${BB10_PHONE:-bb10root}
D=/accounts/1000/shared/misc/bb10-wpe
TEST=${1:-}

# No cmake --install: the runtime targets are built without the inspector
# resource, so install fails.  Push straight from the build tree instead.
ssh "$HOST" 'export PATH=/proc/boot:$PATH; slay -f bb10-engine 2>/dev/null; slay -f WPEWebProcess 2>/dev/null; slay -f WPENetworkProcess 2>/dev/null; sleep 1; true'

cd /cache/build/wpe-final
tar cf - lib/libWPEWebKit-2.0.so.1.11.7 bin/WPEWebProcess bin/WPENetworkProcess \
    | ssh "$HOST" "cd $D && tar xf - && mv -f WPEWebProcess WPENetworkProcess libexec/wpe-webkit-2.0/"

ssh "$HOST" "
set -e
export PATH=/proc/boot:\$PATH
chmod +x $D/libexec/wpe-webkit-2.0/WPEWebProcess $D/libexec/wpe-webkit-2.0/WPENetworkProcess
for f in $D/libexec/wpe-webkit-2.0/WPEWebProcess $D/libexec/wpe-webkit-2.0/WPENetworkProcess; do /proc/boot/pathtrust \"!\$f\"; done
cd $D/lib
cp -f libWPEWebKit-2.0.so.1.11.7 libWPEWebKit-2.0.so.1
cp -f libWPEWebKit-2.0.so.1.11.7 libWPEWebKit-2.0.so
for f in libWPEWebKit-2.0.so libWPEWebKit-2.0.so.1 libWPEWebKit-2.0.so.1.11.7; do /proc/boot/pathtrust \"!\$PWD/\$f\"; done
echo deployed
"

if [ -n "$TEST" ]; then
    ssh "$HOST" "export PATH=/proc/boot:\$PATH; sh $D/test-on-phone.sh $TEST"
fi
