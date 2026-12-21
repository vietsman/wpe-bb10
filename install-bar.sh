#!/bin/sh
# Install a .bar on the BB10 device over SSH.
# Usage: ./install-bar.sh /path/to/app.bar
# Host defaults to bb10root; override with BB10_HOST=bb10webkit ./install-bar.sh ...
set -e

HOST=${BB10_HOST:-bb10root}
BAR=$1
[ -n "$BAR" ] || { echo "usage: $0 /path/to/app.bar" >&2; exit 1; }
[ -f "$BAR" ] || { echo "no such file: $BAR" >&2; exit 1; }

NAME=$(basename "$BAR")
REMOTE=/var/rootdata/$NAME
JOB=/pps/system/installer/upd/current/job.$NAME

scp -q "$BAR" "$HOST:$REMOTE"

ssh "$HOST" "chmod 644 $REMOTE
umask 000
touch $JOB
chmod 666 $JOB
echo action::install >> $JOB
echo package_location::$REMOTE >> $JOB
echo extras:: >> $JOB
i=0
while [ \$i -lt 120 ]; do
  grep -q '^result::' $JOB 2>/dev/null && break
  sleep 1
  i=\$((i+1))
done
grep -E '^(result|errorstr|actual_version)' $JOB || echo 'timeout waiting for installer'
rm -f $REMOTE $JOB"
