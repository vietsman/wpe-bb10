#!/bin/sh
# Push the JSC build to the phone and run the JIT smoke test.
# Usage: scripts/push-jsc.sh [host] [jsc-binary]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
HOST=${1:-bb10wireless}
JSC=${2:-"$ROOT/build/jsc"}
TEST="$ROOT/tests/jit-smoke.js"
DATA="$ROOT/.cache/prefix/share/icu/76.1/icudt76l.dat"
[ -x "$JSC" ] || { echo "no jsc at $JSC" >&2; exit 1; }
[ -f "$TEST" ] || { echo "no test at $TEST" >&2; exit 1; }
[ -f "$DATA" ] || { echo "no ICU data at $DATA" >&2; exit 1; }
SHA=$(shasum -a 256 "$JSC" | cut -c1-8)
NAME="jsc-$SHA-1"
DEST=/root/bb10-jsc

ssh "$HOST" "mkdir -p $DEST"
scp "$JSC" "$HOST:/dev/shmem/$NAME"
scp "$TEST" "$HOST:$DEST/jit-smoke.js"
scp "$DATA" "$HOST:$DEST/icudt76l.dat"
ssh "$HOST" "cp /dev/shmem/$NAME $DEST/$NAME && chmod +x $DEST/$NAME && /proc/boot/pathtrust !$DEST/$NAME && ls -l $DEST/$NAME $DEST/icudt76l.dat"

echo "=== JIT on"
ssh "$HOST" "ICU_DATA=$DEST LD_LIBRARY_PATH=$DEST:/usr/lib:/lib $DEST/$NAME --useJIT=true --useBaselineJIT=true --thresholdForJITAfterWarmUp=1 --thresholdForJITSoon=1 $DEST/jit-smoke.js" | tee "$ROOT/build/jit-on.txt"
echo "=== JIT off"
ssh "$HOST" "ICU_DATA=$DEST LD_LIBRARY_PATH=$DEST:/usr/lib:/lib $DEST/$NAME --useJIT=false $DEST/jit-smoke.js" | tee "$ROOT/build/jit-off.txt"
