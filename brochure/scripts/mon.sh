#!/bin/sh
# Stream Brochure-related memory/page-fault state once per second to stdout.
# Run from host over ssh so lines are captured off-device in real time and
# survive a kernel reset.  Usage: mon.sh [seconds]
export PATH=/proc/boot:$PATH
seconds=${1:-900}
i=0
while [ $i -lt "$seconds" ]; do
    t=$(date +%H:%M:%S)
    reads=$(awk '/^MemFree:/{f=$2} /^Active\(anon\):/{a=$2} /^Active\(file\):/{fl=$2} END{printf "free=%s anon=%s file=%s", f, a, fl}' /proc/meminfo)
    echo "$t $reads"
    for P in $(pidin ar | awk '$2 ~ /brochure/ {print $1}'); do
        role=$(pidin ar | awk -v p="$P" '$1 == p {print $2}' | sed 's|.*/||')
        [ -z "$role" ] && role=?
        v=$(awk -F= '/map_phys=|map_size=|map_private=|flt_miss=|flt_read=|flt_exec=|flt_cow=|anon_rsv=/{sub(/^ +/,"",$1); sub(/ \(.*/,"",$2); gsub(/^ +/,"",$2); printf "%s=%s ", $1, $2}' /proc/$P/vmstat 2>/dev/null)
        echo "  $P $role $v"
    done
    i=$((i+1))
    sleep 1
done
