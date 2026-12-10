#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Hand-loaded LaunchAgents for testing the Mac worker. Nothing is installed in ~/Library/LaunchAgents (that is plan 3).
#   render   writes the two plists under ~/dev/farside-spike/m2/agent/        (safe for an agent)
#   status   shows what launchd knows and the tail of the logs                (safe for an agent)
#   load     STEVE: launchctl bootstrap gui/$UID worker plist
#   unload   STEVE: launchctl bootout   gui/$UID/<label>
#   grant    STEVE: one-shot permission request as the worker, ONE permission per run (Screen Recording first); run it again for the next one (the prompts name Farside Worker, not Terminal)
set -euo pipefail

BASE="$HOME/dev/farside-spike/m2"
AGENTS="$BASE/agent"
LOGS="$BASE/logs"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORKER="${FARSIDE_WORKER:-$BASE/build/bin/farside-worker.app}"
WORKER_LABEL="io.github.westers.farside.worker.test"
GRANT_LABEL="io.github.westers.farside.worker.grant"
DOMAIN="gui/$(id -u)"

# Classify `codesign -dv --verbose=2` output (stdin): prints "signed <identifier> <first Authority>", "adhoc" or "unsigned".
sig_class() {
    local out ident auth
    out="$(cat)"
    case "$out" in
        *"not signed at all"*|"") echo unsigned; return 0 ;;
        *"Signature=adhoc"*) echo adhoc; return 0 ;;
    esac
    ident="$(printf '%s\n' "$out" | sed -n 's/^Identifier=//p' | head -n 1)"
    auth="$(printf '%s\n' "$out" | sed -n 's/^Authority=//p' | head -n 1)"
    [ -n "$auth" ] || { echo adhoc; return 0; }
    echo "signed ${ident:-?} ${auth}"
}

# Print one line about the worker's signature (warning only, never refuses).
sig_report() {
    local cls
    cls="$(codesign -dv --verbose=2 "$WORKER" 2>&1 | sig_class)" || cls=unsigned
    case "$cls" in
        signed*) echo "worker signature: ${cls#signed }" ;;
        *)       echo "WARNING: AD HOC signature ($cls): macOS privacy grants will not persist across rebuilds" >&2 ;;
    esac
}

xml_escape() { printf '%s' "$1" | sed -e 's/&/\&amp;/g' -e 's/</\&lt;/g' -e 's/>/\&gt;/g'; }
# Escape for the replacement part of a sed s|..|..| (backslash, ampersand, delimiter).
sed_escape() { printf '%s' "$1" | sed -e 's/[\\&|]/\\&/g'; }

# NOTE (gate A): the templates ask for ThrottleInterval 1; launchd may enforce a 10 s minimum. Check the real restart gap.
render() {
    [ -d "$WORKER" ] || { echo "no worker bundle at $WORKER (set FARSIDE_WORKER)" >&2; exit 1; }
    mkdir -p "$AGENTS" "$LOGS"
    chmod 700 "$LOGS"
    local w l kind label
    w="$(sed_escape "$(xml_escape "$WORKER")")"
    l="$(sed_escape "$(xml_escape "$LOGS")")"
    for kind in worker grant; do
        label=$WORKER_LABEL; [ "$kind" = grant ] && label=$GRANT_LABEL
        sed -e "s|@WORKER@|$w|g" -e "s|@LOGDIR@|$l|g" "$HERE/$kind.agent.plist.in" >"$AGENTS/$label.plist"
        plutil -lint "$AGENTS/$label.plist"
    done
    sig_report
}

# Is the job known to launchd?
is_loaded() { launchctl print "$DOMAIN/$1" >/dev/null 2>&1; }

# bootout (if loaded) and wait up to ~5 s until the job is gone, then bootstrap.
reload() {
    local label=$1 i
    launchctl bootout "$DOMAIN/$label" 2>/dev/null || true
    for i in 1 2 3 4 5 6 7 8 9 10; do
        is_loaded "$label" || break
        sleep 0.5
    done
    launchctl bootstrap "$DOMAIN" "$AGENTS/$label.plist"
}

status() {
    local label
    for label in "$WORKER_LABEL" "$GRANT_LABEL"; do
        launchctl print "$DOMAIN/$label" 2>&1 | grep -E 'state|pid|last exit code|runs' || echo "$label is not loaded"
    done
    if [ -d "$WORKER" ]; then sig_report || true; fi
    for log in worker grant; do
        [ -f "$LOGS/$log.log" ] && { echo "--- $log.log (last 15 lines)"; tail -n 15 "$LOGS/$log.log"; }
    done
    return 0
}

unload() {
    if is_loaded "$WORKER_LABEL"; then
        launchctl bootout "$DOMAIN/$WORKER_LABEL"
    else
        echo "$WORKER_LABEL: not loaded"
    fi
}

[ "${FARSIDE_AGENT_SOURCE_ONLY:-}" = 1 ] && return 0 2>/dev/null
case "${1:-}" in
    render) render ;;
    status) status ;;
    load)   render; reload "$WORKER_LABEL" ;;
    unload) unload ;;
    grant)  render; reload "$GRANT_LABEL"
            echo "One permission per run. Watch System Settings > Privacy & Security; log: $LOGS/grant.log. Run grant again when its last line says to, until it says: grant: all allowed" ;;
    *) echo "usage: $0 render|status|load|unload|grant" >&2; exit 2 ;;
esac
