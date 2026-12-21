#!/bin/sh
# Lumina engine input smoke test.
#
# Runs against a deployed engine (no phone UI required): creates a view,
# clicks a link with a synthetic touch, then types into a text field and
# checks the value through the page title.
#
#   engine/tests/lumina-smoke.sh [host] [host-port]
set -eu
HOST=${1:-bb10root}
PORT=${2:-18765}
TOKEN=${BB10_ENGINE_TOKEN:-lumina}
BASE="http://127.0.0.1:$PORT"

call() {
    method=$1
    shift
    curl -fsS -X POST "$BASE/call" \
        --data-urlencode "token=$TOKEN" \
        --data-urlencode "method=$method" \
        "$@"
}

value() {
    method=$1
    id=$2
    curl -fsS "$BASE/call?token=$TOKEN&method=$method&id=$id"
}

GROUP=$(curl -fsS "$BASE/state?token=$TOKEN" | sed -n 's/.*"group":"\([^"]*\)".*/\1/p' | head -1)
ID=$(call create --data-urlencode "group=${GROUP:-}")
echo "view=$ID"
call setGeometry --data-urlencode "id=$ID" -d "arg1=0&arg2=0&arg3=720&arg4=690" >/dev/null
call setVisible --data-urlencode "id=$ID" -d "arg1=true" >/dev/null

call loadHtml --data-urlencode "id=$ID" \
    --data-urlencode 'arg1=<html><body style="margin:0"><a href="#clicked" style="display:block;width:720px;height:690px;font-size:40px">CLICK</a></body></html>' >/dev/null
sleep 4
call touch --data-urlencode "id=$ID" -d "arg1=0&arg2=7&arg3=360&arg4=300" >/dev/null
sleep 0.1
call touch --data-urlencode "id=$ID" -d "arg1=2&arg2=7&arg3=360&arg4=300" >/dev/null
sleep 3
URL=$(value getUrl "$ID")
case "$URL" in
    *"#clicked"*) echo "touch: ok ($URL)" ;;
    *) echo "touch: FAILED (url=$URL)" >&2; exit 1 ;;
esac

call loadHtml --data-urlencode "id=$ID" \
    --data-urlencode 'arg1=<html><body><input id="q" type="text"></body></html>' >/dev/null
sleep 3
call executeJavaScript --data-urlencode "id=$ID" \
    --data-urlencode 'arg1=document.getElementById("q").focus()' >/dev/null
sleep 1
# keycode 0 + X keysym 'a' (0x61) and 'b' (0x62)
call key --data-urlencode "id=$ID" -d "arg1=1&arg2=0&arg3=97" >/dev/null
call key --data-urlencode "id=$ID" -d "arg1=0&arg2=0&arg3=97" >/dev/null
call key --data-urlencode "id=$ID" -d "arg1=1&arg2=0&arg3=98" >/dev/null
call key --data-urlencode "id=$ID" -d "arg1=0&arg2=0&arg3=98" >/dev/null
sleep 1
call executeJavaScript --data-urlencode "id=$ID" \
    --data-urlencode 'arg1=document.title=document.getElementById("q").value' >/dev/null
sleep 1
TITLE=$(value getTitle "$ID")
case "$TITLE" in
    ab) echo "keyboard: ok ($TITLE)" ;;
    *) echo "keyboard: FAILED (title=$TITLE)" >&2; exit 1 ;;
esac

call destroy --data-urlencode "id=$ID" >/dev/null || true
echo "PASS"
