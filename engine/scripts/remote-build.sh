#!/bin/sh
# Build the Brochure app on the x64 build machine.
#
# - checks reachability, sends Wake-on-LAN if the machine is offline
# - waits for SSH with backoff
# - runs the build detached inside the container (survives a dropped link)
# - waits for the result and prints the build log tail
#
# Usage: scripts/remote-build.sh [build.sh path inside the container]
set -eu
HOST=${BUILD_HOST:-alex@192.168.0.20}
MAC=${BUILD_MAC:-345a60575a87}
BUILD_SCRIPT=${1:-/engine/app/build.sh}
REMOTE_LOG=/tmp/bb10-build.log
REMOTE_RC=/tmp/bb10-build.rc

wake() {
    python3 - "$MAC" <<'PY'
import socket, sys
mac = bytes.fromhex(sys.argv[1])
packet = b'\xff' * 6 + mac * 16
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
for address in ('255.255.255.255', '192.168.0.255'):
    s.sendto(packet, (address, 9))
PY
}

reachable() {
    ssh -o BatchMode=yes -o ConnectTimeout=4 "$HOST" true 2>/dev/null
}

if ! reachable; then
    echo "build machine offline, sending Wake-on-LAN"
    wake
    n=0
    until reachable; do
        n=$((n + 1))
        [ "$n" -ge 30 ] && { echo "build machine still unreachable after wake" >&2; exit 1; }
        sleep 10
    done
fi
echo "build machine online"

if [ -n "${SYNC_SRC:-}" ] && [ -n "${SYNC_DST:-}" ]; then
    echo "syncing sources"
    rsync -a "$SYNC_SRC" "$SYNC_DST"
fi

ssh "$HOST" "docker exec bb10-wpe-dev sh -c 'rm -f $REMOTE_LOG $REMOTE_RC; nohup sh -c \"$BUILD_SCRIPT > $REMOTE_LOG 2>&1; echo \\\$? > $REMOTE_RC\" >/dev/null 2>&1 &'" 

n=0
while :; do
    rc=$(ssh "$HOST" "docker exec bb10-wpe-dev sh -c 'cat $REMOTE_RC 2>/dev/null'" 2>/dev/null || true)
    [ -n "$rc" ] && break
    n=$((n + 1))
    if [ "$n" -ge 120 ]; then
        echo "build did not finish in time; last log lines:" >&2
        ssh "$HOST" "docker exec bb10-wpe-dev tail -5 $REMOTE_LOG" >&2 || true
        exit 1
    fi
    sleep 10
done

ssh "$HOST" "docker exec bb10-wpe-dev tail -6 $REMOTE_LOG"
[ "$rc" = "0" ] || { echo "build failed (rc=$rc)" >&2; exit 1; }
echo "build ok"
