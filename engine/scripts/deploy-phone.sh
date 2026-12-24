#!/bin/sh
# Deploy the engine runtime and the debug test app to one BB10 phone.
# Usage: deploy-phone.sh <ssh-host> [demo]
#   demo: pre-write the test app script so tapping the icon renders
#         whatismybrowser.com (manual testing).
set -e
HOST=$1
DEMO=${2:-}
E=/Users/alex/Documents/Browser10/engine
D=/accounts/1000/shared/misc/bb10-wpe

scp -O -q "$E/.cache/build/wpe-dfg/lib/libWPEWebKit-2.0.so.1.11.7" "$HOST:$D/lib/libWPEWebKit-2.0.so.1.deploy"
scp -O -q "$E/.cache/build/wpe-dfg/bin/WPEWebProcess" "$HOST:$D/libexec/wpe-webkit-2.0/WPEWebProcess.deploy"
scp -O -q "$E/build/bb10-engine" "$HOST:$D/bb10-engine.deploy"
scp -O -q "$E/debugapp/Browser10DebugApp.bar" "$HOST:/var/rootdata/app.bar"

ssh "$HOST" "chmod 644 /var/rootdata/app.bar
umask 000
JOB=/pps/system/installer/upd/current/job.install
touch \$JOB; chmod 666 \$JOB
echo action::install >> \$JOB
echo package_location::/var/rootdata/app.bar >> \$JOB
echo extras:: >> \$JOB
i=0
while [ \$i -lt 120 ]; do
  grep -q '^result::' \$JOB 2>/dev/null && break
  sleep 1; i=\$((i+1))
done
grep -E '^(result|errorstr|actual_version)' \$JOB || echo timeout
rm -f \$JOB /var/rootdata/app.bar
export PATH=/proc/boot:\$PATH
cd $D
mv -f bb10-engine.deploy bb10-engine; chmod 755 bb10-engine; /proc/boot/pathtrust bb10-engine
cd lib
mv -f libWPEWebKit-2.0.so.1.deploy libWPEWebKit-2.0.so.1.11.7
rm -f libWPEWebKit-2.0.so.1 libWPEWebKit-2.0.so
ln -s libWPEWebKit-2.0.so.1.11.7 libWPEWebKit-2.0.so.1
ln -s libWPEWebKit-2.0.so.1 libWPEWebKit-2.0.so
for f in libWPEWebKit-2.0.so libWPEWebKit-2.0.so.1 libWPEWebKit-2.0.so.1.11.7; do /proc/boot/pathtrust \$f; done
cd ../libexec/wpe-webkit-2.0
mv -f WPEWebProcess.deploy WPEWebProcess; chmod 755 WPEWebProcess; /proc/boot/pathtrust WPEWebProcess
cd $D
$D/start-engine.sh >/dev/null 2>&1 || echo 'start-engine.sh missing'
sleep 2
: > \$D/debug-log.txt 2>/dev/null || true
: > \$D/debug-script.txt 2>/dev/null || true
chmod 666 \$D/debug-log.txt \$D/debug-script.txt 2>/dev/null || true
LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib $D/wpe-loadcheck"

if [ "$DEMO" = "demo" ]; then
    ssh "$HOST" "chmod 666 $D/debug-script.txt
echo 'win color 404040' >> $D/debug-script.txt
echo 'view create' >> $D/debug-script.txt
echo 'sleep 500' >> $D/debug-script.txt
echo 'view load http://whatismybrowser.com/' >> $D/debug-script.txt
echo 'sleep 2000' >> $D/debug-script.txt
echo 'view geom 0 0 720 720' >> $D/debug-script.txt"
fi
echo "== $HOST deployed"
