#!/bin/sh
# Runs inside the build container: start the Screen group holder on the phone.
set -e
D=/accounts/1000/shared/misc/bb10-wpe
P=bb10root
scp -O -q /engine/build/bb10-holder "$P:$D/bb10-holder"
ssh $P "export PATH=/proc/boot:\$PATH; /proc/boot/pathtrust $D/bb10-holder; $D/bb10-holder host bbtestgroup > $D/host.txt 2>&1 &"
sleep 2
ssh $P "tail -2 $D/host.txt"
