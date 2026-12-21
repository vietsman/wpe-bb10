#!/bin/sh
# Runs INSIDE bb10-wpe-dev: rebuild the shell, deploy it with the chrome to the
# USB phone, and run one phone test. Prints only the interesting lines.
#
# Usage: dev-cycle.sh [scheme|html|data|file]
set -eu
TEST=${1:-scheme}
LOG=/tmp/dev-cycle.log

bash /engine/app/build.sh > "$LOG" 2>&1
tail -1 "$LOG"
sh /engine/scripts/deploy-shell.sh "$TEST" >> "$LOG" 2>&1
grep -oE '(brochure: (active tab|closed tab|engine tab|find|ping)[^"]*|brochure: eval -> .*|CONSOLE [A-Z]+[^"]*)' "$LOG" | tail -10
echo "full log: $LOG"
