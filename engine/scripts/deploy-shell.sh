#!/bin/sh
# Runs INSIDE bb10-wpe-dev: push the freshly built Brochure shell and chrome
# assets to the USB phone and optionally run a phone-side test script.
#
# Usage: deploy-shell.sh [test-name]
#   test-name: scheme|html|data|file (passed to test-on-phone.sh)
set -eu
HOST=${BB10_PHONE:-bb10root}
D=/accounts/1000/shared/misc/bb10-wpe
TEST=${1:-}

ssh "$HOST" 'export PATH=/proc/boot:$PATH; slay -f brochure-shell 2>/dev/null; sleep 1; true'
scp -O -q /engine/app/build/brochure-shell "$HOST:$D/brochure-shell"
scp -O -q /engine/app/test-on-phone.sh "$HOST:$D/test-on-phone.sh"
tar cf - -C /engine/app/chrome . | ssh "$HOST" "rm -rf $D/brochure-chrome && mkdir -p $D/brochure-chrome && tar xf - -C $D/brochure-chrome"

if [ -n "$TEST" ]; then
    ssh "$HOST" "export PATH=/proc/boot:\$PATH; sh $D/test-on-phone.sh $TEST"
fi
