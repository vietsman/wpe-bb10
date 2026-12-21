#!/bin/sh
# Build on the x64 build machine with Wake-on-LAN, sleep inhibition and a
# detached build that survives SSH disconnects.
#
# Usage: scripts/build-remote.sh <command to run on the build machine>
#   e.g. scripts/build-remote.sh "docker exec bb10-wpe-dev bash /engine/app/build.sh"
#
# Environment: BB10_BUILD_HOST (default alex@192.168.0.20),
#              BB10_BUILD_LOG  (default /tmp/bb10-build.log)
set -eu
HOST=${BB10_BUILD_HOST:-alex@192.168.0.20}
MAC=34:5a:60:57:5a:87
LOG=${BB10_BUILD_LOG:-/tmp/bb10-build.log}
DONE=/tmp/bb10-build.done

wake() {
    python3 - "$MAC" <<'PY'
import socket, sys
mac = bytes.fromhex(sys.argv[1].replace(':', ''))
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

for attempt in 1 2 3 4 5 6 7 8; do
    reachable && break
    echo "build machine unreachable, waking (attempt $attempt)"
    wake
    sleep 10
done
reachable || { echo "build machine still unreachable" >&2; exit 1; }

# Ship the command as a script so quoting survives.
cat > /tmp/bb10-run.sh <<EOF
#!/bin/sh
$*
EOF
chmod +x /tmp/bb10-run.sh
scp -q /tmp/bb10-run.sh "$HOST:/tmp/bb10-run.sh"

ssh "$HOST" "rm -f $DONE; nohup systemd-inhibit --what=sleep:idle --mode=block sh -c 'sh /tmp/bb10-run.sh; echo BUILD_RC=\$? > $DONE' > $LOG 2>&1 & echo started"

while ! ssh -o BatchMode=yes -o ConnectTimeout=5 "$HOST" "test -f $DONE" 2>/dev/null; do
    sleep 20
done

ssh "$HOST" "cat $DONE"
ssh "$HOST" "tail -30 $LOG"
