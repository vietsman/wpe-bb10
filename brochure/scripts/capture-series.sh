#!/bin/sh
# Capture a timed series of panel screenshots and report their brightness.
# Usage: capture-series.sh [host] [prefix] [count] [interval-seconds]
set -eu
host=${1:-bb10wireless}
prefix=${2:-cap}
count=${3:-10}
interval=${4:-4}
repo=$(cd "$(dirname "$0")/.." && pwd)

ssh -o ConnectTimeout=8 "$host" '
export PATH=/proc/boot:$PATH
D=/accounts/1000/shared/misc/bb10-wpe
[ -x /tmp/bb10-screenshot ] || { cp $D/bb10-screenshot /tmp/ 2>/dev/null && /proc/boot/pathtrust /tmp/bb10-screenshot; }
[ -x /tmp/bb10-display-on ] || { cp $D/bb10-display-on /tmp/ 2>/dev/null && /proc/boot/pathtrust /tmp/bb10-display-on; }
/tmp/bb10-display-on 2>/dev/null
i=1
while [ $i -le '"$count"' ]; do
  /tmp/bb10-screenshot /accounts/1000/shared/camera/'"$prefix"'$i.ppm >/dev/null 2>&1
  i=$((i+1))
  sleep '"$interval"'
done
echo captures-done'

for i in $(seq 1 "$count"); do
    if scp -O -q "$host:/accounts/1000/shared/camera/$prefix$i.ppm" "$repo/build/$prefix$i.ppm" 2>/dev/null; then
        magick "$repo/build/$prefix$i.ppm" "$repo/build/$prefix$i.png" 2>/dev/null || true
        mean=$(magick "$repo/build/$prefix$i.ppm" -colorspace Gray -format '%[fx:mean]' info: 2>/dev/null || echo '?')
        echo "$prefix$i mean=$mean"
    fi
done
