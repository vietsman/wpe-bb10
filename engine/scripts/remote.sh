#!/bin/sh
# Wake the BB10 build machine and run a command on it.
#
# The machine is assumed to be asleep; a Wake-on-LAN magic packet is always
# sent first, then SSH is probed with short timeouts until the host answers.
#
# Usage: scripts/remote.sh [command ...]
# Environment:
#   BB10_BUILD_HOST  default alex@192.168.0.20
#   BB10_BUILD_MAC   default 345a60575a87
set -eu
HOST=${BB10_BUILD_HOST:-alex@192.168.0.20}
MAC=${BB10_BUILD_MAC:-345a60575a87}

python3 - "$MAC" <<'PY'
import socket
import sys

mac_bytes = bytes.fromhex(sys.argv[1].replace(':', ''))
packet = b'\xff' * 6 + mac_bytes * 16
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
for address in ('255.255.255.255', '192.168.0.255'):
    sock.sendto(packet, (address, 9))
PY

attempt=0
while [ "$attempt" -lt 10 ]; do
    if ssh -o BatchMode=yes -o ConnectTimeout=2 "$HOST" true 2>/dev/null; then
        break
    fi
    attempt=$((attempt + 1))
    sleep 3
done

if [ "$#" -eq 0 ]; then
    exec ssh -o ConnectTimeout=3 "$HOST" 'echo online'
fi
# caffeinate keeps the build machine awake while the command runs.  The
# arguments are joined into one remote command line, so pass simple commands
# (or a single script invocation) rather than deeply quoted ones.
exec ssh -o ConnectTimeout=3 "$HOST" "caffeinate -i $*"
