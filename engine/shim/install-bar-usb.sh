#!/bin/sh
# Runs inside the build container: install the debug app on the USB phone.
set -e
P=bb10root
BAR=${1:-/engine/debugapp/Browser10DebugApp.bar}
NAME=$(basename "$BAR")

scp -O -q "$BAR" "$P:/var/rootdata/$NAME"
ssh $P "chmod 644 /var/rootdata/$NAME; J=/pps/system/installer/upd/current/job.$NAME; umask 000; touch \$J; chmod 666 \$J; echo action::install >> \$J; echo package_location::/var/rootdata/$NAME >> \$J; echo extras:: >> \$J; i=0; while [ \$i -lt 60 ]; do /base/usr/bin/grep '^result::' \$J >/dev/null 2>&1 && break; sleep 1; i=\$((i+1)); done; /base/usr/bin/grep -E '^(result|errorstr|actual_version)' \$J; rm -f /var/rootdata/$NAME \$J"
