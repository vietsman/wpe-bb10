#!/bin/sh
# Build/run the persistent WPE 2.54.4 development container.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=bb10-wpe-dev:2.54.4
NAME=bb10-wpe-dev

case "${1:-}" in
build)
    docker build -f "$ROOT/docker/Dockerfile.dev" -t "$IMAGE" "$ROOT/docker"
    ;;
start)
    mkdir -p "$ROOT/.cache/prefix" "$ROOT/.cache/src" "$ROOT/.cache/build" "$ROOT/.cache/icu-host"
    docker rm -f "$NAME" >/dev/null 2>&1 || true
    docker run -d --name "$NAME" \
        -v "$ROOT:/engine" \
        -v "$ROOT/.cache/prefix:/opt/bb10-wpe" \
        -v "$ROOT/.cache/src:/cache/src" \
        -v "$ROOT/.cache/build:/cache/build" \
        -v "$ROOT/.cache/icu-host:/cache/icu-host" \
        "$IMAGE" sleep infinity
    docker ps --filter "name=$NAME" --format '{{.Names}} {{.Status}}'
    ;;
shell)
    docker exec -it "$NAME" bash
    ;;
run)
    shift
    docker exec -it "$NAME" "$@"
    ;;
stop)
    docker rm -f "$NAME"
    ;;
*)
    echo "usage: $0 build|start|shell|run <cmd>|stop" >&2
    exit 2
    ;;
esac
