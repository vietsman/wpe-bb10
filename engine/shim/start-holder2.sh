#!/bin/sh
# Runs inside the build container: start the buffer-dumping group holder.
set -e
D=/accounts/1000/shared/misc/bb10-wpe
P=bb10root
scp -O -q /engine/build/bb10-holder2 "$P:$D/bb10-holder2"
ssh $P "export PATH=/proc/boot:\$PATH; slay -f bb10-holder 2>/dev/null; slay -f bb10-holder2 2>/dev/null; sleep 1; /proc/boot/pathtrust $D/bb10-holder2; $D/bb10-holder2 host bbtestgroup > $D/host2.txt 2>&1 &"
sleep 2
ssh $P "tail -2 $D/host2.txt"
