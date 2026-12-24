#!/bin/sh
# Collect post-reset evidence from a phone into build/forensics-<time>/:
# reset history, preserved slog2 logs, memwatch log and this app's logs.
# Usage: forensics.sh [host]
set -eu
host=${1:-blackberry-976e}
repo=$(cd "$(dirname "$0")/.." && pwd)
out="$repo/build/forensics-$(date +%H%M%S)"
mkdir -p "$out"

ssh -o ConnectTimeout=8 "$host" '
export PATH=/proc/boot:$PATH
A=$(ls -d /accounts/1000/appdata/ca.brewberry.brochure* 2>/dev/null | sed -n 1p)
echo "== date/uptime"
date
cat /proc/uptime 2>/dev/null || true
echo "== system.info (last 120 lines)"
tail -120 /var/log/system.info 2>/dev/null
echo "== slog2info -r reset lines"
slog2info -r 2>/dev/null | grep -iE "reset_cause|reset-cause|panic|watchdog|Reset Cause|Boot Reason" | tail -30
echo "== slog2info -r last 200 lines"
slog2info -r 2>/dev/null | tail -200
echo "== slog2info -r engine/web/kernel keywords"
slog2info -r 2>/dev/null | grep -iE "brochure|bb10-engine|WPE|WebProcess|kgsl|adreno|gpu|fault|panic|watchdog|out of memory|oom" | tail -120
echo "== memwatch.log"
ls -l /accounts/1000/shared/camera/memwatch.log 2>/dev/null
tail -80 /accounts/1000/shared/camera/memwatch.log 2>/dev/null
echo "== appdata=$A"
echo "-- shell.log tail"
tail -60 "$A/data/shell.log" 2>/dev/null
echo "-- engine.log tail"
tail -120 "$A/data/engine.log" 2>/dev/null
' > "$out/evidence.txt" 2>&1

echo "$out/evidence.txt"
