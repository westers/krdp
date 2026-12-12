#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (macOS login window, plan A): installs ONE LaunchAgent that launchd runs only in the LoginWindow session, and
# runs `farside-worker --lw-probe <name> [args]` there. It never starts the product path (no --source), loads nothing itself.
#   render <build-bin-dir> <name> [args]   prints the plist; no root, nothing written (safe for an agent)
#   status                                 lists the plist, the log folder and what launchd knows (safe for an agent)
#   install <build-bin-dir> <name> [args]  STEVE, sudo: copies farside-worker.app to a root-owned folder and writes the plist;
#                                          the job loads at the next login window and runs the COPY, never the build folder
#   uninstall                              STEVE, sudo: boots out whichever test jobs exist (the probe job, the test route's two jobs),
#                                          removes their plists, the copy and the route's socket folder (logs stay)
#   render-route <build-bin-dir> <account> host|worker [--address A] [--certificate C] [--certificate-key K]
#                                          prints one of the test route's two plists; no root, nothing written (safe for an agent)
#   install-route <build-bin-dir> <account> [--address A] [--certificate C] [--certificate-key K]
#                                          STEVE, sudo: the login-window TEST ROUTE (task A5): a second broker on port 3392
#                                          (LaunchDaemon io.github.westers.farside.lwprobe.host, socket folder /var/run/farside-lwprobe,
#                                          FARSIDE_LWPROBE_ALLOW_ROOT_WORKER=1, FARSIDE_LWPROBE_USER=<account>) and the real worker
#                                          (--source capture) as a LoginWindow LaunchAgent io.github.westers.farside.lwprobe.worker.
#                                          Copies both binaries to the root-owned folder, loads the daemon at once; the agent loads at
#                                          the next login window. Port 3391 and the product jobs are not touched.
# Test hook: LWPROBE_TEST_ROOT=<dir> (non-root only; ignored with a warning as root) prefixes every path install/uninstall write,
# skips root-only steps (chown, launchctl) and the root check, so the test can run both against a temp dir.
# shellcheck disable=SC2015  # the A && B || C chains below mean "any step failed: report"
# Probe names: env displays capture sleepwake type encode (type-child is spawned by type itself and is NOT installable).
# `type [delaySeconds]` and `capture [delaySeconds]` wait that long (default 10) before any window-server call.   Exit codes: 1 not root or already installed, 2 bad usage/value.
set -uo pipefail

LABEL="io.github.westers.farside.lwprobe"
PLIST="/Library/LaunchAgents/$LABEL.plist"
RLABEL_HOST="io.github.westers.farside.lwprobe.host"        # the test route's broker (LaunchDaemon, port 3392)
RLABEL_WORKER="io.github.westers.farside.lwprobe.worker"    # the test route's worker (LoginWindow LaunchAgent)
RPLIST_HOST="/Library/LaunchDaemons/$RLABEL_HOST.plist"
RPLIST_WORKER="/Library/LaunchAgents/$RLABEL_WORKER.plist"
RUNDIR="/var/run/farside-lwprobe"                           # the route's own socket folder (the product's is /var/run/farside)
ROUTE_PORT=3392
HOST_REL="farside-console-host"
LOGDIR="/var/log/farside-lwprobe"
COPYDIR="/Library/Application Support/Farside/lwprobe"      # fixed constant: root-owned copy of the worker bundle
NAMES="env displays capture sleepwake type encode"
WORKER_REL="farside-worker.app/Contents/MacOS/farside-worker"

COPYBIN="$COPYDIR/$WORKER_REL"
COPYHOST="$COPYDIR/$HOST_REL"
COPYAPP="$COPYDIR/farside-worker.app"
ROUTE_ADDRESS="0.0.0.0" ROUTE_CERT="/private/var/root/farside-test/server.crt" ROUTE_KEY="/private/var/root/farside-test/server.key"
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

# ---- the test route (task A5) ----------------------------------------------------------------------------------------
valid_ipv4() { # <value>: four decimal parts, each 0..255
    local IFS=. oct
    case "$1" in *.|.*|*..*) return 1 ;; esac
    # shellcheck disable=SC2086
    set -- $1
    [ $# -eq 4 ] || return 1
    for oct in "$@"; do
        case "$oct" in ""|*[!0-9]*) return 1 ;; esac
        [ ${#oct} -le 3 ] && [ "$oct" -le 255 ] || return 1
    done
}

# route_args <build-bin-dir> <account> [options]: sets BIN, ACCOUNT, ROUTE_ADDRESS, ROUTE_CERT, ROUTE_KEY; dies with 2 on anything unusual.
route_args() {
    [ $# -ge 2 ] || die "usage: $0 $CMD <build-bin-dir> <account> [--address A] [--certificate C] [--certificate-key K]"
    BIN=$1 ACCOUNT=$2
    shift 2
    case "$BIN" in /*) ;; *) die "the build folder must be an absolute path: '$BIN'" ;; esac
    case "$BIN" in *[[:space:]\"\'\<\>\&\\]*) die "the build folder must not contain spaces, quotes or markup characters: '$BIN'" ;; esac
    [ -x "$BIN/$WORKER_REL" ] || die "no executable worker at $BIN/$WORKER_REL"
    [ -x "$BIN/$HOST_REL" ] || die "no executable broker at $BIN/$HOST_REL"
    # a macOS short name: [a-z_][a-z0-9_-]*, at most 31 characters; never root
    case "$ACCOUNT" in ""|[!a-z_]*|*[!a-z0-9_-]*) die "the account must match [a-z_][a-z0-9_-]*: '$ACCOUNT'" ;; esac
    [ ${#ACCOUNT} -le 31 ] || die "the account name is longer than 31 characters"
    [ "$ACCOUNT" != root ] || die "the account must not be root"
    local v
    while [ $# -gt 0 ]; do
        [ $# -ge 2 ] || die "$1 needs a value"
        v=$2
        case "$1" in
            --address)
                valid_ipv4 "$v" || die "--address must be a dotted IPv4 address: '$v'"
                ROUTE_ADDRESS=$v
                ;;
            --certificate|--certificate-key)
                case "$v" in /*) ;; *) die "$1 must be an absolute path: '$v'" ;; esac
                case "$v" in *[[:space:]\"\'\<\>\&\\]*) die "$1 must not contain spaces, quotes or markup characters: '$v'" ;; esac
                if [ "$1" = --certificate ]; then ROUTE_CERT=$v; else ROUTE_KEY=$v; fi
                ;;
            *) die "unknown option '$1'" ;;
        esac
        shift 2
    done
}

route_env_common() { # the environment both route jobs get
    cat <<PL
        <key>FARSIDE_LWPROBE_ALLOW_ROOT_WORKER</key><string>1</string>
        <key>HOME</key><string>/var/root</string>
        <key>QT_ENABLE_REGEXP_JIT</key><string>0</string>
PL
}

render_route_host() {
    cat <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$RLABEL_HOST</string>
    <key>ProgramArguments</key>
    <array>
        <string>$(xml_escape "$COPYHOST")</string>
        <string>--worker</string>
        <string>$(xml_escape "$COPYAPP")</string>
        <string>--certificate</string>
        <string>$(xml_escape "$ROUTE_CERT")</string>
        <string>--certificate-key</string>
        <string>$(xml_escape "$ROUTE_KEY")</string>
        <string>--address</string>
        <string>$(xml_escape "$ROUTE_ADDRESS")</string>
        <string>--port</string>
        <string>$ROUTE_PORT</string>
        <string>--runtime-directory</string>
        <string>$RUNDIR</string>
    </array>
    <key>EnvironmentVariables</key>
    <dict>
$(route_env_common)
        <key>FARSIDE_LWPROBE_USER</key><string>$(xml_escape "$ACCOUNT")</string>
        <key>USER</key><string>root</string>
        <key>LOGNAME</key><string>root</string>
        <key>SHELL</key><string>/bin/sh</string>
        <key>QT_MESSAGE_PATTERN</key><string>%{time yyyy-MM-ddTHH:mm:ss.zzz} %{type} %{message}</string>
    </dict>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><true/>
    <key>ThrottleInterval</key><integer>10</integer>
    <key>ProcessType</key><string>Background</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>$LOGDIR/route-host.log</string>
    <key>StandardErrorPath</key><string>$LOGDIR/route-host.log</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
</dict>
</plist>
PL
}

render_route_worker() {
    cat <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$RLABEL_WORKER</string>
    <key>LimitLoadToSessionType</key><string>LoginWindow</string>
    <key>ProgramArguments</key>
    <array>
        <string>$(xml_escape "$COPYBIN")</string>
        <string>--source</string>
        <string>capture</string>
        <string>--runtime-directory</string>
        <string>$RUNDIR</string>
        <string>--lock-on-disconnect</string>
        <string>off</string>
    </array>
    <key>EnvironmentVariables</key>
    <dict>
$(route_env_common)
    </dict>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><true/>
    <key>ThrottleInterval</key><integer>1</integer>
    <key>ProcessType</key><string>Interactive</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>$LOGDIR/route-worker.log</string>
    <key>StandardErrorPath</key><string>$LOGDIR/route-worker.log</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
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
        [ ! -e "$PREFIX$RPLIST_HOST" ] && [ ! -e "$PREFIX$RPLIST_WORKER" ] || die "the test route is installed: run '$0 uninstall' first" 1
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
    render-route)
        [ $# -ge 3 ] || die "usage: $0 render-route <build-bin-dir> <account> host|worker [options]"
        which=$3
        set -- "$1" "$2" "${@:4}"
        route_args "$@"
        case "$which" in
            host) render_route_host ;;
            worker) render_route_worker ;;
            *) die "render-route: host or worker, not '$which'" ;;
        esac
        ;;
    install-route)
        need_root
        route_args "$@"
        rplist_host="$PREFIX$RPLIST_HOST" rplist_worker="$PREFIX$RPLIST_WORKER" plist="$PREFIX$PLIST" copydir="$PREFIX$COPYDIR" logdir="$PREFIX$LOGDIR"
        [ ! -e "$plist" ] || die "the probe job is installed ($plist): run '$0 uninstall' first" 1
        [ ! -e "$rplist_host" ] && [ ! -e "$rplist_worker" ] || die "the test route is already installed: run '$0 uninstall' first" 1
        [ ! -e "$copydir" ] || die "$copydir already exists: run '$0 uninstall' first" 1
        thost="$rplist_host.new.$$" tworker="$rplist_worker.new.$$"
        undo_route() { rm -rf -- "${copydir:?}"; rm -f -- "${thost:?}" "${tworker:?}" "${rplist_host:?}" "${rplist_worker:?}"; }
        mkdir -p "$(dirname "$rplist_host")" "$(dirname "$rplist_worker")" "$logdir" || die "cannot create folders" 1
        render_route_host >"$thost" && render_route_worker >"$tworker" || { undo_route; die "cannot write the plists" 1; }
        if ! lint "$thost" || ! lint "$tworker"; then undo_route; die "a plist failed validation; nothing installed" 1; fi
        mkdir -p "$copydir" || { undo_route; die "cannot create $copydir" 1; }
        if ! cp -R "$BIN/farside-worker.app" "$copydir/farside-worker.app" || ! cp "$BIN/$HOST_REL" "$copydir/$HOST_REL"; then
            undo_route; die "cannot copy the binaries; nothing installed" 1
        fi
        # Root owns the copies and nobody else can write them, so a user process cannot swap the code root will run.
        if ! { as_root chown -R root:wheel "$copydir" && chmod -R go-w "$copydir" && chmod 755 "$copydir" \
               && as_root chown root:wheel "$logdir" && chmod 755 "$logdir" \
               && as_root chown root:wheel "$thost" "$tworker" && chmod 644 "$thost" "$tworker" \
               && mv -- "$thost" "$rplist_host" && mv -- "$tworker" "$rplist_worker"; }; then
            undo_route; die "cannot secure the install; nothing installed" 1
        fi
        echo "installed $rplist_host (broker on port $ROUTE_PORT, account '$ACCOUNT') and $rplist_worker (login-window worker)"
        echo "copies in $copydir; logs $logdir/route-host.log and $logdir/route-worker.log"
        if [ "$TESTMODE" = 0 ]; then
            # The daemon starts now; the worker agent loads by itself at the next login window.
            launchctl bootstrap system "$rplist_host" || { echo "lw-probe: launchctl bootstrap failed; run '$0 uninstall'" >&2; exit 1; }
            echo "broker started: it listens on port $ROUTE_PORT"
        fi
        echo "next: log out; connect the Farside client to this Mac on port $ROUTE_PORT"
        ;;
    uninstall)
        need_root
        plist="$PREFIX$PLIST" copydir="$PREFIX$COPYDIR" rplist_host="$PREFIX$RPLIST_HOST" rplist_worker="$PREFIX$RPLIST_WORKER" rundir="$PREFIX$RUNDIR"
        if [ "$TESTMODE" = 0 ]; then
            launchctl bootout "loginwindow/$LABEL" >/dev/null 2>&1 || true
            launchctl bootout "loginwindow/$RLABEL_WORKER" >/dev/null 2>&1 || true
            launchctl bootout "system/$RLABEL_HOST" >/dev/null 2>&1 || true
        fi
        for f in "$plist" "$rplist_host" "$rplist_worker"; do [ ! -e "$f" ] || rm -- "${f:?}"; done
        for d in "$copydir" "$rundir"; do [ ! -e "$d" ] || rm -rf -- "${d:?}"; done
        left=0
        for f in "$plist" "$rplist_host" "$rplist_worker"; do
            if [ -e "$f" ]; then echo "STILL PRESENT: $f"; left=1; else echo "plist gone: $f"; fi
        done
        for d in "$copydir" "$rundir"; do
            if [ -e "$d" ]; then echo "STILL PRESENT: $d"; left=1; else echo "folder gone: $d"; fi
        done
        if [ "$TESTMODE" = 0 ] && command -v launchctl >/dev/null 2>&1; then
            for job in "loginwindow/$LABEL" "loginwindow/$RLABEL_WORKER"; do
                if launchctl print "$job" >/dev/null 2>&1; then echo "STILL LOADED: $job (it goes away at the next login window)"; else echo "no $job job"; fi
            done
            if launchctl print "system/$RLABEL_HOST" >/dev/null 2>&1; then echo "STILL LOADED: system/$RLABEL_HOST"; left=1; else echo "no system/$RLABEL_HOST job"; fi
        fi
        echo "logs stay in $PREFIX$LOGDIR"
        exit "$left"
        ;;
    status)
        if [ -e "$PREFIX$PLIST" ]; then ls -l "$PREFIX$PLIST"; else echo "no plist at $PREFIX$PLIST"; fi
        if [ -e "$PREFIX$COPYDIR" ]; then ls -ld "$PREFIX$COPYDIR"; else echo "no copy folder $PREFIX$COPYDIR"; fi
        if [ -d "$PREFIX$LOGDIR" ]; then ls -l "$PREFIX$LOGDIR"; else echo "no log folder $PREFIX$LOGDIR"; fi
        for f in "$PREFIX$RPLIST_HOST" "$PREFIX$RPLIST_WORKER"; do
            if [ -e "$f" ]; then ls -l "$f"; else echo "no test-route plist at $f"; fi
        done
        if [ "$TESTMODE" = 0 ] && command -v launchctl >/dev/null 2>&1 && launchctl print "loginwindow/$LABEL" 2>/dev/null; then :; else echo "launchd: no loginwindow/$LABEL job"; fi
        if [ "$TESTMODE" = 0 ] && command -v launchctl >/dev/null 2>&1; then
            launchctl print "system/$RLABEL_HOST" >/dev/null 2>&1 && echo "launchd: system/$RLABEL_HOST is loaded" || echo "launchd: no system/$RLABEL_HOST job"
            launchctl print "loginwindow/$RLABEL_WORKER" >/dev/null 2>&1 && echo "launchd: loginwindow/$RLABEL_WORKER is loaded" || echo "launchd: no loginwindow/$RLABEL_WORKER job"
        fi
        ;;
    *) die "usage: $0 render|install <build-bin-dir> <probe-name> [args] | render-route|install-route <build-bin-dir> <account> [options] | uninstall | status" ;;
esac
