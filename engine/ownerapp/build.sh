#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
docker run --rm -v /Users/alex/Documents/Browser10:/src -w /src/engine/ownerapp/native \
  yamsergey/bb10-ndk:0.6 bash -c '
    source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1
    blackberry-nativepackager -package ../Browser10Owner.bar bar-descriptor.xml
  '
unzip -p "$ROOT/Browser10Owner.bar" META-INF/MANIFEST.MF | grep -E 'Package-(Name|Id)'
