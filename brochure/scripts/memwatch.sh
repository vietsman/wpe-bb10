#!/bin/sh
# Run on the phone: append memory state of the Brochure sandbox every second
# to a file on persistent storage, so the last values survive a kernel reset.
# Usage: memwatch.sh [seconds]
export PATH=/proc/boot:$PATH
seconds=${1:-600}
out=/accounts/1000/shared/camera/memwatch.log
: > $out
i=0
while [ $i -lt "$seconds" ]; do
    {
        echo "== t=$i $(date)"
        grep -E "MemFree|MemTotal|Buffers|Cached" /proc/meminfo
        for P in $(pidin ar | awk '$2 ~ /brochure/ {print $1}'); do
            echo "proc $P $(pidin ar | grep " $P " | awk '{print $2}' | sed -n 1p)"
            cat /proc/$P/vmstat 2>/dev/null | grep -E "map_size|map_phys|map_private"
        done
    } >> $out
    i=$((i+1))
    sleep 1
done
