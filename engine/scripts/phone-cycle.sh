#!/bin/sh
# From the Mac: sync the app sources to the build machine, then rebuild,
# deploy and run one phone test there.
#
# Usage: scripts/phone-cycle.sh [scheme|html|data|file]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
HOST=${BB10_BUILD_HOST:-alex@192.168.0.20}
TEST=${1:-scheme}

if ! ssh -o BatchMode=yes -o ConnectTimeout=4 "$HOST" true 2>/dev/null; then
    "$ROOT/scripts/remote.sh" true
fi

rsync -a "$ROOT/app/" "$HOST:~/wpe-bb10/engine/app/"
rsync -a "$ROOT/scripts/deploy-shell.sh" "$ROOT/scripts/dev-cycle.sh" "$HOST:~/wpe-bb10/engine/scripts/"
ssh "$HOST" "docker exec bb10-wpe-dev sh /engine/scripts/dev-cycle.sh $TEST"
