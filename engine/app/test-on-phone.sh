#!/bin/sh
# Runs ON the phone: one navigation bisect test for the Brochure shell.
# Usage: test-on-phone.sh scheme|html|data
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
slay -f brochure-shell 2>/dev/null
sh "$D/run-shell-on-phone.sh" > "$D/test-$1.log" 2>&1 &
sleep 10
slay -f brochure-shell 2>/dev/null
echo "--- FILTERED ---"
grep -E "brochure: (loading|load-changed|decide|eval|load failed|web-process)" "$D/test-$1.log" | tail -12
echo "--- FULL SHELL LOG ---"
cat "$D/test-$1.log"
echo "--- ENGINE LOG (tail) ---"
tail -20 "$D/engine-run.log" 2>/dev/null
