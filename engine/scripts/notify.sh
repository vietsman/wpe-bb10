#!/bin/sh
# Send a short stop notification, per the project instruction.
# Usage: scripts/notify.sh "message"
set -eu
msg=${1:-"Brochure engine stopped; see the session log"}
curl -fsS --data "$msg" https://ntfy.sh/vought >/dev/null
