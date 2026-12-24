#!/bin/sh
# Install Brochure on a rooted phone, stopping only this package's processes
# first.  SIGTERM, never kill -9 mid-load: repeated engine kills and reloads
# have preceded kernel resets on this hardware.
# Usage: deploy.sh [host]
set -eu
host=${1:-bb10old}
repo=$(cd "$(dirname "$0")/.." && pwd)
bar="$repo/build/Brochure.bar"
[ -f "$bar" ] || { echo "missing $bar (run build.sh)" >&2; exit 1; }

scp -O -q "$bar" "$host:/var/rootdata/app.bar"
ssh -o ConnectTimeout=8 "$host" '
export PATH=/proc/boot:$PATH
# The app process carries the package id; its engine and children run from
# paths under the same package directory.  Nothing else is touched.
for P in $(pidin ar | awk "\$2 !~ /\\// && \$2 ~ /brochure/ {print \$1}"); do kill -TERM $P 2>/dev/null; done
for P in $(pidin ar | awk "\$2 ~ /brochure/ && \$2 ~ /\\// && (\$2 ~ /bb10-engine/ || \$2 ~ /WPEWebProcess/ || \$2 ~ /WPENetworkProcess/) {print \$1}"); do kill -TERM $P 2>/dev/null; done
i=0
while [ $i -lt 10 ]; do
  pidin ar | grep -qE "brochure.*(bb10-engine|WPEWebProcess)" || break
  sleep 1; i=$((i+1))
done
chmod 644 /var/rootdata/app.bar
umask 000
JOB=/pps/system/installer/upd/current/job.install
touch $JOB; chmod 666 $JOB
echo action::install >> $JOB
echo package_location::/var/rootdata/app.bar >> $JOB
echo extras:: >> $JOB
i=0
while [ $i -lt 300 ]; do
  grep -q "^result::" $JOB 2>/dev/null && break
  sleep 1; i=$((i+1))
done
grep -E "^(result|errorstr)" $JOB || echo timeout
rm -f $JOB /var/rootdata/app.bar'
