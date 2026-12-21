#!/bin/sh
# Collect the reset/crash evidence from one BB10 device over root SSH.
#
#   engine/scripts/collect-crash-evidence.sh bb10wireless [output-dir]
#
# The phone must be up.  Run this BEFORE relaunching Brochure after a
# reset: the installer and the app overwrite the markers and logs.
#
# It never reboots or launches anything; every step is a read.
set -u
HOST=${1:?usage: collect-crash-evidence.sh <host> [output-dir]}
OUT=${2:-"$HOME/brochure-evidence-$HOST-$(date +%Y%m%d-%H%M%S)"}
mkdir -p "$OUT"

remote() {
    ssh -o ConnectTimeout=6 "$HOST" "export PATH=/proc/boot:/bin:/usr/bin:/base/usr/bin:\$PATH; $1"
}

echo "collecting from $HOST into $OUT"

remote 'cat /var/log/system.info' >"$OUT/system.info" 2>/dev/null
remote 'sed -n 1,25p /var/log/system.info' >"$OUT/latest-reset.txt" 2>/dev/null
remote 'ls -la /var/log' >"$OUT/var-log.txt" 2>/dev/null

# Preserved kernel ring buffer from the reset (the panic site).
remote 'cat /var/log/kringbuffer_reset_preserved.tmp' >"$OUT/kringbuffer.txt" 2>/dev/null

# Display recovery dump, if present.
remote 'cat /var/log/display_recovery_info.txt' >"$OUT/display-recovery.txt" 2>/dev/null

# Cores (only the small, relevant ones).
remote 'ls -l /var/log/*.core' >"$OUT/cores.txt" 2>/dev/null

# slog2 preserved logs from before the reset.
remote 'ls -l /var/log/slogger*_reset_persisted.tmp* /var/log/kringbuffer*' >"$OUT/saved-logs.txt" 2>/dev/null

# App-side state: engine log, markers, installed version.
PACKAGE=$(remote 'ls -d /apps/ca.brewberry.brochure.* 2>/dev/null' | tail -1)
if [ -n "$PACKAGE" ]; then
    NAME=$(basename "$PACKAGE")
    DATA="/accounts/1000/appdata/$NAME/data"
    remote "cat '$DATA/tmp/bb10-engine.log'" >"$OUT/bb10-engine.log" 2>/dev/null
    remote "ls -la '$DATA/tmp'" >"$OUT/app-tmp.txt" 2>/dev/null
    remote "cat '$DATA/tmp/brochure-wrapper-ran'" >"$OUT/wrapper-marker.txt" 2>/dev/null
    remote "cat '$DATA/tmp/bb10input-loaded'" >"$OUT/interposer-marker.txt" 2>/dev/null
    remote "cat '$PACKAGE/META-INF/MANIFEST.MF'" >"$OUT/manifest.txt" 2>/dev/null
fi

remote 'pidin ar' >"$OUT/processes.txt" 2>/dev/null
remote 'cat /proc/meminfo' >"$OUT/meminfo.txt" 2>/dev/null
remote 'cat /pps/services/navigator/state' >"$OUT/navigator-state.txt" 2>/dev/null
remote 'cat /pps/services/backlight/illumination' >"$OUT/illumination.txt" 2>/dev/null

echo "done: $OUT"
ls -la "$OUT"
