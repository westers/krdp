#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (plan 3, Tasks 22 and 23): removed in Task 33.
# STEVE runs this: it loads and unloads a one-shot LaunchAgent in his own session (launchctl is Steve-only).
#   step3-probe.sh run <state|lock-sac|lock-keys|wake>
# The worker bundle is started by launchd in the Aqua session, as the real worker will be, and prints "probe:" lines to the log.
set -euo pipefail

BASE="$HOME/dev/farside-spike/m2"
WORKER="${FARSIDE_WORKER:-$BASE/build/bin/farside-worker.app}"
LABEL="io.github.westers.farside.step3probe"
DOMAIN="gui/$(id -u)"
LOG="$BASE/logs/step3probe.log"
PLIST="$BASE/agent/$LABEL.plist"

usage() { echo "usage: $0 run <state|lock-sac|lock-keys|wake>" >&2; exit 2; }
[ "${1:-}" = run ] || usage
case "${2:-}" in state|lock-sac|lock-keys|wake) ;; *) usage ;; esac
NAME=$2
[ -d "$WORKER" ] || { echo "no worker bundle at $WORKER" >&2; exit 1; }

mkdir -p "$BASE/agent" "$BASE/logs"
chmod 700 "$BASE/logs"
: >"$LOG"
cat >"$PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$LABEL</string>
    <key>ProgramArguments</key>
    <array>
        <string>$WORKER/Contents/MacOS/farside-worker</string>
        <string>--step3-probe</string>
        <string>$NAME</string>
    </array>
    <key>LimitLoadToSessionType</key><string>Aqua</string>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><false/>
    <key>ProcessType</key><string>Interactive</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>$LOG</string>
    <key>StandardErrorPath</key><string>$LOG</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
</dict>
</plist>
EOF
plutil -lint "$PLIST"
launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null || true
launchctl bootstrap "$DOMAIN" "$PLIST"
for _ in $(seq 1 100); do
    grep -q '^probe: done' "$LOG" && break
    sleep 1
done
cat "$LOG"
launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null || true
grep -q '^probe: done' "$LOG" || { echo "the probe did not finish in 100 s" >&2; exit 1; }
