#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (macOS login window, plan A): installs ONE LaunchAgent that launchd runs only in the LoginWindow session, and
# runs `farside-worker --lw-probe <name> [args]` there. It never starts the product path (no --source), loads nothing itself.
#   render <build-bin-dir> <name> [args]   prints the plist; no root, nothing written (safe for an agent)
#   status                                 lists the plist, the log folder and what launchd knows (safe for an agent)
#   install <build-bin-dir> <name> [args]  STEVE, sudo: writes the plist; the job loads at the next login window
#   uninstall                              STEVE, sudo: boots the job out and removes the plist (logs stay)
# shellcheck disable=SC2015  # the A && B || C chains below mean "any step failed: report"
# Probe names: env displays capture sleepwake type encode.   Exit codes: 1 not root or already installed, 2 bad usage/value.
set -uo pipefail

LABEL="io.github.westers.farside.lwprobe"
PLIST="/Library/LaunchAgents/$LABEL.plist"
LOGDIR="/var/log/farside-lwprobe"
NAMES="env displays capture sleepwake type encode"
WORKER_REL="farside-worker.app/Contents/MacOS/farside-worker"

die() { echo "lw-probe: $*" >&2; exit "${2:-2}"; }
xml_escape() { printf '%s' "$1" | sed -e 's/&/\&amp;/g' -e 's/</\&lt;/g' -e 's/>/\&gt;/g'; }

need_root() { [ "$(id -u)" = 0 ] || die "run with sudo" 1; }

# check_args <build-bin-dir> <name> [args...]: sets BIN and NAME, dies with 2 on anything unusual.
check_args() {
    [ $# -ge 2 ] || die "usage: $0 $CMD <build-bin-dir> <probe-name> [args]"
    BIN=$1 NAME=$2
    shift 2
    case "$BIN" in /*) ;; *) die "the build folder must be an absolute path: '$BIN'" ;; esac
    case "$BIN" in *[[:space:]\"\'\<\>\&\\]*) die "the build folder must not contain spaces, quotes or markup characters: '$BIN'" ;; esac
    [ -x "$BIN/$WORKER_REL" ] || die "no executable worker at $BIN/$WORKER_REL"
    case " $NAMES " in *" $NAME "*) ;; *) die "unknown probe name '$NAME' (one of: $NAMES)" ;; esac
    local a
    for a in "$@"; do
        case "$a" in --source|--source=*) die "'$a' would start the product path; the probe job runs only --lw-probe" ;; esac
    done
}

render() { # <bin> <name> [args]
    local a
    cat <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$LABEL</string>
    <key>LimitLoadToSessionType</key><string>LoginWindow</string>
    <key>ProgramArguments</key>
    <array>
        <string>$(xml_escape "$1/$WORKER_REL")</string>
        <string>--lw-probe</string>
        <string>$2</string>
PL
    shift 2
    for a in "$@"; do printf '        <string>%s</string>\n' "$(xml_escape "$a")"; done
    cat <<PL
    </array>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><false/>
    <key>StandardOutPath</key><string>$LOGDIR/$NAME.log</string>
    <key>StandardErrorPath</key><string>$LOGDIR/$NAME.log</string>
    <key>EnvironmentVariables</key>
    <dict>
        <key>HOME</key><string>/var/root</string>
    </dict>
</dict>
</plist>
PL
}

lint() { if [ "$(uname -s)" = Darwin ] && command -v plutil >/dev/null 2>&1; then plutil -lint "$1" >/dev/null; fi; }

CMD="${1:-}"
[ $# -eq 0 ] || shift
case "$CMD" in
    render)
        check_args "$@"
        render "$@"
        ;;
    install)
        need_root
        check_args "$@"
        [ ! -e "$PLIST" ] || die "$PLIST already exists: run '$0 uninstall' first" 1
        mkdir -p "$LOGDIR" && chmod 755 "$LOGDIR" && chown root:wheel "$LOGDIR" || die "cannot create $LOGDIR" 1
        tmp="$PLIST.new.$$"
        render "$@" >"$tmp" || { rm -f -- "${tmp:?}"; die "cannot write $tmp" 1; }
        if ! lint "$tmp"; then rm -f -- "${tmp:?}"; die "the plist failed plutil -lint; nothing installed" 1; fi
        chown root:wheel "$tmp" && chmod 644 "$tmp" && mv -- "$tmp" "$PLIST" || { rm -f -- "${tmp:?}"; die "cannot install $PLIST" 1; }
        echo "installed $PLIST (probe '$NAME', log $LOGDIR/$NAME.log)"
        echo "installed; log out (or reboot) and wait 60 s at the login window, then sign in again"
        ;;
    uninstall)
        need_root
        launchctl bootout "loginwindow/$LABEL" >/dev/null 2>&1 || true
        if [ -e "$PLIST" ]; then rm -- "${PLIST:?}"; echo "removed $PLIST"; else echo "no $PLIST (nothing to remove)"; fi
        echo "logs stay in $LOGDIR"
        ;;
    status)
        if [ -e "$PLIST" ]; then ls -l "$PLIST"; else echo "no plist at $PLIST"; fi
        if [ -d "$LOGDIR" ]; then ls -l "$LOGDIR"; else echo "no log folder $LOGDIR"; fi
        if command -v launchctl >/dev/null 2>&1 && launchctl print "loginwindow/$LABEL" 2>/dev/null; then :; else echo "launchd: no loginwindow/$LABEL job"; fi
        ;;
    *) die "usage: $0 render|install <build-bin-dir> <probe-name> [args] | uninstall | status" ;;
esac
