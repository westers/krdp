#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Farside's two launchd services on this Mac (plan 3):
#   console-host  LaunchDaemon  /Library/LaunchDaemons   root, starts at boot, listens on port 3391
#   worker        LaunchAgent   /Library/LaunchAgents    the console user, starts at every login (Aqua session only)
#   render     renders both plists to a scratch folder, lints them, prints them, removes the folder (safe for an agent)
#   check      checks the build folder, the certificate and the settings           (safe for an agent)
#   status     shows what launchd knows and the log tails; changes nothing        (safe for an agent)
#   install    STEVE, sudo: writes both plists and loads both jobs
#   uninstall  STEVE, sudo: unloads both jobs and removes both plists (logs stay)
# Install as the logged-in user: `sudo scripts/mac/farside-services.sh install` (the owner is $SUDO_USER; a plain root login is refused).
# Settings are environment variables, and sudo drops them, so pass them through env:
#   sudo env FARSIDE_LOCK_ON_DISCONNECT=off scripts/mac/farside-services.sh install     (recovery lever: no lock when a client leaves)
#   also: FARSIDE_BUILD, FARSIDE_ADDRESS (0.0.0.0), FARSIDE_CERT, FARSIDE_KEY, FARSIDE_OWNER. Test hooks: FARSIDE_ROOT, FARSIDE_LAUNCHCTL,
#   FARSIDE_OWNER_HOME, FARSIDE_OWNER_UID.
# The login window is NOT served here: no worker can run before somebody logs in (stage 2 of the spec).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${FARSIDE_ROOT:-}"                       # test hook: prefix for every system path
LAUNCHCTL="${FARSIDE_LAUNCHCTL:-launchctl}"    # test hook
DLABEL="io.github.westers.farside.console-host"
ALABEL="io.github.westers.farside.worker"
TEST_LABEL="io.github.westers.farside.worker.test"
DPLIST="$ROOT/Library/LaunchDaemons/$DLABEL.plist"
APLIST="$ROOT/Library/LaunchAgents/$ALABEL.plist"
DLOGDIR="$ROOT/var/log/farside"

OWNER="${FARSIDE_OWNER:-${SUDO_USER:-$(id -un)}}"
OWNER_HOME="${FARSIDE_OWNER_HOME:-$(dscl . -read "/Users/$OWNER" NFSHomeDirectory 2>/dev/null | awk '{print $2}')}"
OWNER_UID="${FARSIDE_OWNER_UID:-$(id -u "$OWNER")}"
BUILD="${FARSIDE_BUILD:-$OWNER_HOME/dev/farside-spike/m2/build/bin}"
ADDRESS="${FARSIDE_ADDRESS:-0.0.0.0}"
CERT="${FARSIDE_CERT:-/private/var/root/farside-test/server.crt}"
KEY="${FARSIDE_KEY:-/private/var/root/farside-test/server.key}"
LOCK="${FARSIDE_LOCK_ON_DISCONNECT:-on}"
ALOGDIR="$OWNER_HOME/Library/Logs/Farside"

die() { echo "farside-services: $*" >&2; exit 1; }
xml_escape() { printf '%s' "$1" | sed -e 's/&/\&amp;/g' -e 's/</\&lt;/g' -e 's/>/\&gt;/g'; }
# Escape for the replacement part of a sed s|..|..| (backslash, ampersand, delimiter).
sed_escape() { printf '%s' "$1" | sed -e 's/[\\&|]/\\&/g'; }
sub() { sed_escape "$(xml_escape "$1")"; }

validate() {
    case "$LOCK" in on|off) ;; *) die "FARSIDE_LOCK_ON_DISCONNECT must be on or off, not '$LOCK'" ;; esac
    local oct IFS=.
    case "$ADDRESS" in *.) die "FARSIDE_ADDRESS must be a dotted IPv4 address, not '$ADDRESS'" ;; esac
    # shellcheck disable=SC2086
    set -- $ADDRESS
    [ $# -eq 4 ] || die "FARSIDE_ADDRESS must be a dotted IPv4 address, not '$ADDRESS'"
    for oct in "$@"; do
        case "$oct" in ""|*[!0-9]*) die "FARSIDE_ADDRESS must be a dotted IPv4 address, not '$ADDRESS'" ;; esac
        [ ${#oct} -le 3 ] && [ "$oct" -le 255 ] || die "FARSIDE_ADDRESS part '$oct' is above 255"
    done
    IFS=$' \t\n'
    [ -n "$OWNER_HOME" ] || die "cannot find the home folder of $OWNER"
    if [ "$OWNER" = root ] || [ "$OWNER_UID" = 0 ]; then
        die "the owner resolves to root: run it as 'sudo' from the logged-in user's account (or set FARSIDE_OWNER); the worker must run in that user's session, not gui/0"
    fi
    local v
    for v in "$BUILD" "$CERT" "$KEY" "$OWNER_HOME"; do
        case "$v" in /*) ;; *) die "path must be absolute: '$v'" ;; esac
    done
}

lint() { if [ "$(uname -s)" = Darwin ] && command -v plutil >/dev/null 2>&1; then plutil -lint "$@" >/dev/null; fi; }

# render <daemon plist path> <agent plist path>
render_to() {
    validate
    sed -e "s|@BIN@|$(sub "$BUILD")|g" -e "s|@CERT@|$(sub "$CERT")|g" -e "s|@KEY@|$(sub "$KEY")|g" \
        -e "s|@ADDRESS@|$(sub "$ADDRESS")|g" -e "s|@LOGDIR@|$(sub "$DLOGDIR")|g" \
        "$HERE/console-host.daemon.plist.in" >"$1"
    sed -e "s|@WORKER@|$(sub "$BUILD/farside-worker.app")|g" -e "s|@LOCK@|$LOCK|g" -e "s|@LOGDIR@|$(sub "$ALOGDIR")|g" \
        "$HERE/worker.service.agent.plist.in" >"$2"
    lint "$1" "$2"
}

check() {
    validate
    [ -f "$BUILD/farside-console-host" ] || die "no broker at $BUILD/farside-console-host"
    [ -d "$BUILD/farside-worker.app" ] || die "no worker bundle at $BUILD/farside-worker.app"
    if [ -z "$ROOT" ]; then
        codesign --verify --strict "$BUILD/farside-worker.app" 2>/dev/null || die "the worker bundle is not validly signed"
        codesign --verify --strict "$BUILD/farside-console-host" 2>/dev/null || die "the broker is not validly signed"
    fi
    # The certificate may be in a root-only folder: a normal user cannot look, so only a root run (or a test) checks it.
    if [ "$(id -u)" = 0 ] || [ -n "$ROOT" ]; then
        [ -f "$CERT" ] || die "no certificate at $CERT"
        [ -f "$KEY" ] || die "no certificate key at $KEY"
    fi
    echo "check: ok (build $BUILD, address $ADDRESS, lock on disconnect $LOCK)"
}

is_loaded() { "$LAUNCHCTL" print "$1" >/dev/null 2>&1; }

# Boot a job out and wait (bounded, 10 s) until launchd no longer knows the label: an immediate bootstrap of the same
# label can fail with error 5.
boot_out() {
    local n=0
    "$LAUNCHCTL" bootout "$1" 2>/dev/null || true
    while is_loaded "$1"; do
        n=$((n + 1))
        [ "$n" -le 20 ] || die "$1 is still loaded 10 s after bootout; nothing was written. Try: sudo launchctl bootout $1"
        sleep 0.5
    done
}

recovery_report() {
    {
        echo "farside-services: could not load $1 ($2)."
        echo "  plists written: $(ls "$DPLIST" "$APLIST" 2>/dev/null | tr '\n' ' ')"
        echo "  loaded now:     $(for l in "system/$DLABEL" "gui/$OWNER_UID/$ALABEL"; do is_loaded "$l" && printf '%s ' "$l"; done)"
        echo "  to retry:       sudo $0 install      to undo: sudo $0 uninstall"
        echo "  by hand:        sudo launchctl bootstrap $1 $2"
    } >&2
}

# Retry a few times (bootstrap right after a bootout can fail with error 5).
boot_strap() {
    local n=0
    until "$LAUNCHCTL" bootstrap "$1" "$2"; do
        n=$((n + 1))
        if [ "$n" -ge 4 ]; then recovery_report "$1" "$2"; exit 1; fi
        sleep 1
    done
}

install_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "install needs sudo"
    check
    is_loaded "gui/$OWNER_UID/$TEST_LABEL" && die "the hand-loaded test worker ($TEST_LABEL) is loaded; run 'farside-agent.sh unload' first (two workers would fight over the broker socket)"
    if [ -z "$ROOT" ] && command -v lsof >/dev/null 2>&1; then
        if lsof -nP -iTCP:3391 -sTCP:LISTEN >/dev/null 2>&1 && ! is_loaded "system/$DLABEL"; then
            die "something already listens on port 3391 (a broker started by hand?); stop it first"
        fi
    fi
    mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents" "$DLOGDIR" "$ALOGDIR"
    chmod 755 "$DLOGDIR"
    if [ -z "$ROOT" ]; then chown "$OWNER" "$ALOGDIR"; chmod 700 "$ALOGDIR"; fi
    INSTALL_SCRATCH="$(mktemp -d)"
    trap 'rm -rf -- "${INSTALL_SCRATCH:?}"' EXIT
    render_to "$INSTALL_SCRATCH/d.plist" "$INSTALL_SCRATCH/a.plist"
    # A job that is already loaded is booted out first, so the new plist takes effect.
    boot_out "system/$DLABEL"
    boot_out "gui/$OWNER_UID/$ALABEL"
    install -m 644 "$INSTALL_SCRATCH/d.plist" "$DPLIST"
    install -m 644 "$INSTALL_SCRATCH/a.plist" "$APLIST"
    if [ -z "$ROOT" ]; then chown root:wheel "$DPLIST" "$APLIST"; fi
    boot_strap system "$DPLIST"
    # The agent loads into the owner's login session. Without one (nobody logged in) it loads by itself at the next login.
    if "$LAUNCHCTL" print "gui/$OWNER_UID" >/dev/null 2>&1; then
        boot_strap "gui/$OWNER_UID" "$APLIST"
    else
        echo "install: $OWNER is not logged in; the worker loads at the next login"
    fi
    echo "install: done. Logs: $DLOGDIR/console-host.log and $ALOGDIR/worker.log"
}

uninstall_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "uninstall needs sudo"
    "$LAUNCHCTL" bootout "gui/$OWNER_UID/$ALABEL" 2>/dev/null || true
    "$LAUNCHCTL" bootout "system/$DLABEL" 2>/dev/null || true
    rm -f -- "${DPLIST:?}" "${APLIST:?}"
    echo "uninstall: done. The logs stay in $DLOGDIR and $ALOGDIR"
}

status() {
    local label domain
    for domain in "system/$DLABEL" "gui/$OWNER_UID/$ALABEL"; do
        echo "== $domain"
        "$LAUNCHCTL" print "$domain" 2>&1 | grep -E 'state|pid|last exit code|runs|path' | head -n 8 || echo "not loaded"
    done
    echo "== plists"
    ls -l "$DPLIST" "$APLIST" 2>&1 || true
    for label in "$DLOGDIR/console-host.log" "$ALOGDIR/worker.log"; do
        if [ -f "$label" ]; then
            echo "--- $label (last 15 lines)"
            tail -n 15 "$label" 2>&1 || echo "(cannot read it as this user; try sudo)"
        fi
    done
    return 0
}

case "${1:-}" in
    render) RSCRATCH="$(mktemp -d)"; trap 'rm -rf -- "${RSCRATCH:?}"' EXIT
            render_to "$RSCRATCH/console-host.plist" "$RSCRATCH/worker.plist"
            if [ -n "$ROOT" ]; then mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents"
                cp "$RSCRATCH/console-host.plist" "$DPLIST"; cp "$RSCRATCH/worker.plist" "$APLIST"
            else
                echo "--- console-host.plist"; cat "$RSCRATCH/console-host.plist"; echo "--- worker.plist"; cat "$RSCRATCH/worker.plist"
            fi
            echo "render: ok" ;;
    check) check ;;
    status) status ;;
    install) install_services ;;
    uninstall) uninstall_services ;;
    *) echo "usage: $0 render|check|status|install|uninstall
  install/uninstall: sudo $0 install   (settings through env: sudo env FARSIDE_LOCK_ON_DISCONNECT=off $0 install)" >&2; exit 2 ;;
esac
