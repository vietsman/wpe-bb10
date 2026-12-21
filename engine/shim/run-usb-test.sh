#!/bin/sh
# Runs inside the build container: start the engine on the USB phone and run
# the touch/scroll test through a local port forward.
set -e
D=/accounts/1000/shared/misc/bb10-wpe
P=bb10root
PORT=18772

echo "== restarting engine on the phone"
ssh $P "export PATH=/proc/boot:\$PATH; slay -f bb10-engine 2>/dev/null; slay -f WPEWebProcess 2>/dev/null; slay -f WPENetworkProcess 2>/dev/null; sleep 1"
ssh $P "cd $D; (env \
  LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib \
  GIO_EXTRA_MODULES=$D/lib/gio/modules \
  SSL_CERT_FILE=$D/etc/ssl/certs/ca-certificates.crt \
  WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0 \
  WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle \
  ICU_DATA=$D/share/icu \
  FONTCONFIG_FILE=$D/etc/fonts/fonts.conf \
  HOME=$D TMPDIR=$D/tmp \
  GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960 ADRENO=A225 \
  BB10_ENGINE_PORT=8765 BB10_ENGINE_TOKEN=gate0token \
  $D/bb10-engine </dev/null >/tmp/bb10-engine.log 2>&1 &); sleep 1"

echo "== port forward"
pkill -f "ssh -f -N -L $PORT:" 2>/dev/null || true
ssh -f -N -L $PORT:127.0.0.1:8765 $P
sleep 1
curl -s http://127.0.0.1:$PORT/health; echo

echo "== touch/scroll test"
V=$(curl -s -X POST http://127.0.0.1:$PORT/call -d "method=create&group=&token=gate0token")
V=$(echo "$V" | tr -dc '0-9')
echo "view=$V"
HTML='<html><body style="margin:0"><div style="height:5000px;background:linear-gradient(#fff,#000)">tall</div></body></html>'
URL="data:text/html;base64,$(printf '%s' "$HTML" | base64 -w0)"
curl -s -X POST http://127.0.0.1:$PORT/call \
    --data-urlencode "method=loadURL" --data-urlencode "id=$V" \
    --data-urlencode "token=gate0token" --data-urlencode "arg1=$URL" >/dev/null
sleep 6
curl -s "http://127.0.0.1:$PORT/call?method=touch&id=$V&arg1=0&arg2=9&arg3=360&arg4=520&token=gate0token" >/dev/null
for y in 490 460 430 400 370 340 310 280 250 220 190 160 130 100; do
    curl -s "http://127.0.0.1:$PORT/call?method=touch&id=$V&arg1=1&arg2=9&arg3=360&arg4=$y&token=gate0token" >/dev/null
done
curl -s "http://127.0.0.1:$PORT/call?method=touch&id=$V&arg1=2&arg2=9&arg3=360&arg4=100&token=gate0token" >/dev/null
sleep 2
curl -s -X POST http://127.0.0.1:$PORT/call \
    --data-urlencode "method=executeJavaScript" --data-urlencode "id=$V" \
    --data-urlencode "token=gate0token" \
    --data-urlencode 'arg1=document.title="SY"+Math.round(window.scrollY);' >/dev/null
sleep 1
curl -s "http://127.0.0.1:$PORT/call?method=getState&id=$V&token=gate0token" \
    | python3 -c 'import json,sys; d=json.load(sys.stdin); print("scroll:", d.get("title"), "url:", (d.get("url") or "")[:30])'
