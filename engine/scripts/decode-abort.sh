#!/bin/sh
# Decode the WPEWebProcess abort address: ip (from slog) minus a library
# mapping base (from pidin mem) -> addr2line in the build container.
# Usage: decode-abort.sh <phone-host>
set -e
HOST=$1
E=/Users/alex/Documents/Browser10/engine
scp -O -q "$HOST:/tmp/wpmem.txt" /tmp/wpmem.txt
IP=$(ssh "$HOST" 'export PATH=/proc/boot:$PATH; sloginfo 2>/dev/null | grep "run fault" | grep WPEWebProcess | tail -1' | awk '{for (i = 1; i <= NF; i++) if ($i == "ip") { print $(i+1); exit }}')
echo "ip=$IP"
[ -n "$IP" ] || { echo "no ip found"; exit 1; }
docker cp /tmp/wpmem.txt bb10-wpe-dev:/tmp/wpmem.txt
docker exec bb10-wpe-dev sh -c "grep -i libWPEWebKit /tmp/wpmem.txt | awk '{print \$1}'" | while read -r addr; do
    docker exec bb10-wpe-dev python3 - "$addr" "$IP" <<'PY'
import subprocess
import sys

addr = int(sys.argv[1], 0)
ip = int(sys.argv[2], 0)
offset = ip - addr
if offset < 0:
    sys.exit(0)
out = subprocess.run(
    ['ntoarm-addr2line', '-f', '-C', '-e', '/cache/build/wpe-dfg/lib/libWPEWebKit-2.0.so.1.11.7', hex(offset)],
    capture_output=True, text=True).stdout.strip()
print('mapping %#x -> offset %#x: %s' % (addr, offset, out.replace('\n', ' / ')))
PY
done
