#!/bin/bash
# Build the root-only BB10 panel screenshot tool.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$ROOT/build"

docker exec -i bb10-wpe-dev bash -s <<'INNER'
set -euo pipefail
/opt/bb10-cxx20/bin/bb10-clang -mthumb -O2 \
    /engine/tools/bb10-screenshot.c \
    -o /engine/build/bb10-screenshot \
    -lscreen
ls -l /engine/build/bb10-screenshot
INNER
