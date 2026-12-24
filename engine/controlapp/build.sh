#!/bin/bash
# Build and package the minimal GLES2 control app.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
docker exec bb10-wpe-build bash -lc '/opt/bb10-cxx20/bin/bb10-clang -mthumb -O2 /engine/controlapp/native/control.c -o /engine/controlapp/native/control -lscreen -lEGL -lGLESv2'
docker exec bb10-wpe-dev bash -lc 'source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1; cd /engine/controlapp/native && blackberry-nativepackager -package /engine/controlapp/Browser10Control.bar -devMode bar-descriptor.xml 2>&1 | tail -1'
ls -lh "$ROOT/controlapp/Browser10Control.bar"
