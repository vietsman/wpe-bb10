#!/bin/sh
# Runs INSIDE bb10-wpe-dev: push the shell and the phone test script to the
# USB phone and run one navigation bisect test.
#
# Usage: deploy-shell-on-phone.sh [scheme|html|data|file]
set -eu
HOST=${BB10_PHONE:-bb10root}
D=/accounts/1000/shared/misc/bb10-wpe
TEST=${1:-scheme}

scp -O -q /engine/app/build/brochure-shell "$HOST:$D/brochure-shell"
scp -O -q /engine/app/test-on-phone.sh "$HOST:$D/test-on-phone.sh"
ssh "$HOST" "export PATH=/proc/boot:\$PATH; sh $D/test-on-phone.sh $TEST"
