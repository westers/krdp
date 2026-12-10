#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (plan 3, Task 24): removed in Task 33. Writes facts about launchd start-up to logs; starts no Farside program
# except `farside-console-host --help` (it prints the option list and exits).
#   sudo step3-launchd-probe.sh install     STEVE: installs a probe LaunchDaemon and a probe LaunchAgent
#   sudo step3-launchd-probe.sh remove      STEVE: removes both
#   step3-launchd-probe.sh report           safe for an agent: prints both logs
#   step3-launchd-probe.sh boot|login       what the two jobs run (not for hand use)
set -uo pipefail

SELF="$(cd "$(dirname "$0")" && pwd)/$(basename "$0")"
BUILD="/Users/westers/dev/farside-spike/m2/build/bin"
HOST="$BUILD/farside-console-host"
WORKER_BIN="$BUILD/farside-worker.app/Contents/MacOS/farside-worker"
DLABEL="io.github.westers.farside.probe-boot"
ALABEL="io.github.westers.farside.probe-login"
DPLIST="/Library/LaunchDaemons/$DLABEL.plist"
APLIST="/Library/LaunchAgents/$ALABEL.plist"
DLOG="/var/log/farside-probe/boot.log"
ALOG="/Users/westers/dev/farside-spike/m2/logs/login-probe.log"

boot() {
    # Six samples, 20 s apart: when do the LAN address and the console user appear?
    for i in 1 2 3 4 5 6; do
        {
            echo "== $(date -u +%FT%TZ) boot-probe sample $i uid=$(id -u) boottime=$(sysctl -n kern.boottime | tr -d '{},')"
            echo "console-user=$(scutil <<<'show State:/Users/ConsoleUser' | awk '/Name :/{print $3}')"
            echo "lan-address=$(ipconfig getifaddr en0 2>/dev/null || echo none)"
            echo "default-route-if=$(route -n get default 2>/dev/null | awk '/interface:/{print $2}')"
            echo "host-binary-readable=$([ -r "$HOST" ] && echo yes || echo no)"
            echo "worker-binary-readable=$([ -r "$WORKER_BIN" ] && echo yes || echo no)"
            if [ "$i" = 1 ]; then
                "$HOST" --help >/dev/null 2>&1
                echo "host-help-exit=$?"
                echo "test-cert-dir=$(ls -ld /private/var/root/farside-test 2>&1 | awk '{print $1, $3}')"
            fi
        } >>"$DLOG" 2>&1
        [ "$i" = 6 ] || sleep 20
    done
}

login() {
    {
        echo "== $(date -u +%FT%TZ) login-probe uid=$(id -u) manager=$(launchctl managername 2>&1)"
        "$WORKER_BIN" --step3-probe state 2>&1
    } >>"$ALOG" 2>&1
}

plist() { # <label> <type: daemon|agent>
    cat <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$1</string>
    <key>ProgramArguments</key>
    <array><string>/bin/bash</string><string>$SELF</string><string>$([ "$2" = daemon ] && echo boot || echo login)</string></array>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><false/>
$([ "$2" = agent ] && echo '    <key>LimitLoadToSessionType</key><string>Aqua</string>')
</dict>
</plist>
EOF
}

case "${1:-}" in
    boot) boot ;;
    login) login ;;
    install)
        [ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
        mkdir -p /var/log/farside-probe && chmod 755 /var/log/farside-probe
        mkdir -p "$(dirname "$ALOG")"
        plist "$DLABEL" daemon >"$DPLIST"; plist "$ALABEL" agent >"$APLIST"
        chown root:wheel "$DPLIST" "$APLIST"; chmod 644 "$DPLIST" "$APLIST"
        plutil -lint "$DPLIST" "$APLIST"
        echo "installed. Log out and in once, then restart the Mac once; the jobs load by themselves."
        ;;
    remove)
        [ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
        launchctl bootout "system/$DLABEL" 2>/dev/null || true
        launchctl bootout "gui/501/$ALABEL" 2>/dev/null || true
        rm -f -- "$DPLIST" "$APLIST"
        echo "removed. Logs stay: /var/log/farside-probe and $ALOG"
        ;;
    report)
        echo "--- daemon log $DLOG"; cat "$DLOG" 2>&1
        echo "--- agent log $ALOG"; cat "$ALOG" 2>&1
        ;;
    *) echo "usage: $0 install|remove|report" >&2; exit 2 ;;
esac
