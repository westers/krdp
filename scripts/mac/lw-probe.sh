#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (macOS login window, plan A): installs ONE LaunchAgent that launchd runs only in the LoginWindow session, and
# runs `farside-worker --lw-probe <name> [args]` there. It never starts the product path (no --source), loads nothing itself.
#   render <build-bin-dir> <name> [args]   prints the plist; no root, nothing written (safe for an agent)
#   status                                 lists the plist, the log folder and what launchd knows (safe for an agent)
#   install <build-bin-dir> <name> [args]  STEVE, sudo: copies farside-worker.app to a root-owned folder and writes the plist;
#                                          the job loads at the next login window and runs the COPY, never the build folder
#   uninstall                              STEVE, sudo: boots the job out, removes the plist and the copy (logs stay)
# Test hook: LWPROBE_TEST_ROOT=<dir> (non-root only; ignored with a warning as root) prefixes every path install/uninstall write,
# skips root-only steps (chown, launchctl) and the root check, so the test can run both against a temp dir.
# shellcheck disable=SC2015  # the A && B || C chains below mean "any step failed: report"
# Probe names: env displays capture sleepwake type encode (type-child is spawned by type itself and is NOT installable).
# `type [delaySeconds]` and `capture [delaySeconds]` wait that long (default 10) before any window-server call.   Exit codes: 1 not root or already installed, 2 bad usage/value.
set -uo pipefail

LABEL="io.github.westers.farside.lwprobe"
PLIST="/Library/LaunchAgents/$LABEL.plist"
LOGDIR="/var/log/farside-lwprobe"
COPYDIR="/Library/Application Support/Farside/lwprobe"      # fixed constant: root-owned copy of the worker bundle
NAMES="env displays capture sleepwake type encode"
WORKER_REL="farside-worker.app/Contents/MacOS/farside-worker"

COPYBIN="$COPYDIR/$WORKER_REL"
PREFIX="" TESTMODE=0
if [ -n "${LWPROBE_TEST_ROOT:-}" ]; then
    if [ "$(id -u)" = 0 ]; then echo "lw-probe: ignoring LWPROBE_TEST_ROOT as root" >&2
    else PREFIX="${LWPROBE_TEST_ROOT%/}" TESTMODE=1; fi
fi

die() { echo "lw-probe: $*" >&2; exit "${2:-2}"; }
xml_escape() { printf '%s' "$1" | sed -e 's/&/\&amp;/g' -e 's/</\&lt;/g' -e 's/>/\&gt;/g'; }

need_root() { [ "$TESTMODE" = 1 ] || [ "$(id -u)" = 0 ] || die "run with sudo" 1; }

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
        <string>$(xml_escape "$COPYBIN")</string>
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
        <key>QT_ENABLE_REGEXP_JIT</key><string>0</string>
    </dict>
</dict>
</plist>
PL
}

# On macOS a missing plutil is an error, not a silent pass.
lint() {
    [ "$(uname -s)" = Darwin ] || return 0
    command -v plutil >/dev/null 2>&1 || { echo "lw-probe: plutil not found; cannot validate the plist" >&2; return 1; }
    plutil -lint "$1" >/dev/null
}
as_root() { [ "$TESTMODE" = 1 ] || "$@"; }   # chown and friends: only a real root run does them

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
        plist="$PREFIX$PLIST" logdir="$PREFIX$LOGDIR" copydir="$PREFIX$COPYDIR"
        [ ! -e "$plist" ] || die "$plist already exists: run '$0 uninstall' first" 1
        [ ! -e "$copydir" ] || die "$copydir already exists: run '$0 uninstall' first" 1
        tmp="$plist.new.$$"
        mkdir -p "$(dirname "$plist")" "$logdir" || die "cannot create folders" 1
        render "$@" >"$tmp" || { rm -f -- "${tmp:?}"; die "cannot write $tmp" 1; }
        if ! lint "$tmp"; then rm -f -- "${tmp:?}"; die "the plist failed validation; nothing installed" 1; fi
        mkdir -p "$copydir" || die "cannot create $copydir" 1
        if ! cp -R "$BIN/farside-worker.app" "$copydir/farside-worker.app"; then
            rm -rf -- "${copydir:?}"; rm -f -- "${tmp:?}"; die "cannot copy the worker bundle; nothing installed" 1
        fi
        # Root owns the copy and nobody else can write it, so a user process cannot swap the code root will run.
        if ! { as_root chown -R root:wheel "$copydir" && chmod -R go-w "$copydir" && chmod 755 "$copydir" \
               && as_root chown root:wheel "$logdir" && chmod 755 "$logdir" \
               && as_root chown root:wheel "$tmp" && chmod 644 "$tmp" && mv -- "$tmp" "$plist"; }; then
            rm -rf -- "${copydir:?}"; rm -f -- "${tmp:?}"; die "cannot secure the install; nothing installed" 1
        fi
        echo "installed $plist (probe '$NAME', copy $copydir, log $logdir/$NAME.log)"
        echo "installed; log out (or reboot) and wait 60 s at the login window, then sign in again"
        ;;
    uninstall)
        need_root
        plist="$PREFIX$PLIST" copydir="$PREFIX$COPYDIR"
        [ "$TESTMODE" = 1 ] || launchctl bootout "loginwindow/$LABEL" >/dev/null 2>&1 || true
        [ ! -e "$plist" ] || rm -- "${plist:?}"
        [ ! -e "$copydir" ] || rm -rf -- "${copydir:?}"
        left=0
        if [ -e "$plist" ]; then echo "STILL PRESENT: $plist"; left=1; else echo "plist gone: $plist"; fi
        if [ -e "$copydir" ]; then echo "STILL PRESENT: $copydir"; left=1; else echo "copy gone: $copydir"; fi
        if [ "$TESTMODE" = 0 ] && command -v launchctl >/dev/null 2>&1 && launchctl print "loginwindow/$LABEL" >/dev/null 2>&1; then
            echo "STILL LOADED: loginwindow/$LABEL (it goes away at the next login window)"
        else echo "no loginwindow/$LABEL job"; fi
        echo "logs stay in $PREFIX$LOGDIR"
        exit "$left"
        ;;
    status)
        if [ -e "$PREFIX$PLIST" ]; then ls -l "$PREFIX$PLIST"; else echo "no plist at $PREFIX$PLIST"; fi
        if [ -e "$PREFIX$COPYDIR" ]; then ls -ld "$PREFIX$COPYDIR"; else echo "no copy folder $PREFIX$COPYDIR"; fi
        if [ -d "$PREFIX$LOGDIR" ]; then ls -l "$PREFIX$LOGDIR"; else echo "no log folder $PREFIX$LOGDIR"; fi
        if [ "$TESTMODE" = 0 ] && command -v launchctl >/dev/null 2>&1 && launchctl print "loginwindow/$LABEL" 2>/dev/null; then :; else echo "launchd: no loginwindow/$LABEL job"; fi
        ;;
    *) die "usage: $0 render|install <build-bin-dir> <probe-name> [args] | uninstall | status" ;;
esac
