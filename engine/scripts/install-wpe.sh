#!/bin/bash
# Install the built WPE WebKit 2.54.4 into /opt/bb10-wpe (the cross prefix).
# Run after scripts/build-wpe.sh succeeds.
set -euo pipefail
BUILD=/cache/build/wpe-2.54.4
PREFIX=/opt/bb10-wpe

docker exec bb10-wpe-dev bash -c "set -euo pipefail; cd $BUILD; cmake --install ."

echo
echo "Installed WebKit libraries:"
docker exec bb10-wpe-dev sh -c "ls -lh $PREFIX/lib/libWPEWebKit* 2>/dev/null || true"
echo "Installed child processes:"
docker exec bb10-wpe-dev sh -c "ls -lh $PREFIX/libexec/wpe-webkit-2.0/ 2>/dev/null || true"
echo "Installed pkg-config files:"
docker exec bb10-wpe-dev sh -c "ls $PREFIX/lib/pkgconfig | grep -E 'wpe|javascriptcore' || true"
