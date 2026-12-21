#!/bin/bash
# Capture the chrome WebView via the WebView DevTools socket. screencap and
# WebView.draw() miss composited layers (menus) on the emulator, this does not.
# Usage: tools/shot.sh /tmp/out.png
OUT=${1:-/tmp/shot.png}
SOCK=$(adb shell cat /proc/net/unix 2>/dev/null | grep -o "@webview_devtools_remote_[0-9]*" | head -1 | tr -d '@')
adb forward tcp:9222 localabstract:$SOCK >/dev/null
WS=$(curl -s http://127.0.0.1:9222/json | python3 -c "import json,sys; print([t['webSocketDebuggerUrl'] for t in json.load(sys.stdin) if 'chrome/index.html' in t['url']][0])")
node "$(dirname "$0")/cdp-shot.js" "$WS" "$OUT"
