#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
docker run --rm -v /Users/alex/Documents/Browser10:/src -w /src/engine/testapp/native \
  yamsergey/bb10-ndk:0.6 bash -c '
    source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1
    blackberry-nativepackager -package ../Browser10EngineTest.bar bar-descriptor.xml
  ' 2>&1 | grep -v "^WARNING" || true
unzip -p "$ROOT/Browser10EngineTest.bar" META-INF/MANIFEST.MF | grep -E 'Package-(Name|Id)|Application-Id'
