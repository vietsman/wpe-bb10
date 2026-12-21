#!/bin/sh
# Runs ON the phone: one navigation bisect test for the Brochure shell.
# Usage: test-on-phone.sh scheme|html|data|file
D=/accounts/1000/shared/misc/bb10-wpe
case "$1" in
html)
    export BROCHURE_TEST_HTML='<html><body>hello<script>window.__classic="html"</script></body></html>'
    ;;
data)
    export BROCHURE_START_URI='data:text/html,<html><body>data<script>window.__classic="data"</script></body></html>'
    ;;
file)
    export BROCHURE_START_URI='file:///accounts/1000/shared/misc/bb10-wpe/brochure-chrome/index.html'
    ;;
scheme)
    ;;
esac
export BROCHURE_AUTOTEST=1

# Each run leaves WebKit child processes behind when the shell is slain;
# they add up until the phone is out of memory.  Tear everything down and
# restart the engine for a clean run.
cleanup() {
    slay -f brochure-shell 2>/dev/null
    slay -f bb10-engine 2>/dev/null
    for p in $(pidin ar | grep -E "WPEWebProcess|WPENetworkProcess" | awk '{print $1}'); do
        slay -f $p 2>/dev/null
    done
    sleep 1
}
cleanup
(sh "$D/run-engine-on-phone.sh" > "$D/engine-run.log" 2>&1 &)
sleep 2

sh "$D/run-shell-on-phone.sh" > "$D/test-$1.log" 2>&1 &
sleep 14
slay -f brochure-shell 2>/dev/null
echo "--- FILTERED ---"
grep -E "brochure: (loading|load-changed|decide|eval|load failed|web-process)" "$D/test-$1.log" | tail -12
echo "--- FULL SHELL LOG ---"
cat "$D/test-$1.log"
echo "--- ENGINE LOG (tail) ---"
tail -20 "$D/engine-run.log" 2>/dev/null
