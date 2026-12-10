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

render() {
    [ -d "$WORKER" ] || { echo "no worker bundle at $WORKER (set FARSIDE_WORKER)" >&2; exit 1; }
    mkdir -p "$AGENTS" "$LOGS"
    chmod 700 "$LOGS"
    for kind in worker grant; do
        label=$WORKER_LABEL; [ "$kind" = grant ] && label=$GRANT_LABEL
        sed -e "s#@WORKER@#$WORKER#g" -e "s#@LOGDIR@#$LOGS#g" "$HERE/$kind.agent.plist.in" >"$AGENTS/$label.plist"
        plutil -lint "$AGENTS/$label.plist"
    done
}

status() {
    launchctl print "$DOMAIN/$WORKER_LABEL" 2>&1 | grep -E 'state|pid|last exit code|runs' || echo "$WORKER_LABEL is not loaded"
    for log in worker grant; do
        [ -f "$LOGS/$log.log" ] && { echo "--- $log.log (last 15 lines)"; tail -n 15 "$LOGS/$log.log"; }
    done
    return 0
}

case "${1:-}" in
    render) render ;;
    status) status ;;
    load)   render; launchctl bootstrap "$DOMAIN" "$AGENTS/$WORKER_LABEL.plist" ;;
    unload) launchctl bootout "$DOMAIN/$WORKER_LABEL" ;;
    grant)  render; launchctl bootout "$DOMAIN/$GRANT_LABEL" 2>/dev/null || true
            launchctl bootstrap "$DOMAIN" "$AGENTS/$GRANT_LABEL.plist"
            echo "One permission per run. Watch System Settings > Privacy & Security; log: $LOGS/grant.log. Run grant again when its last line says to, until it says: grant: all allowed" ;;
    *) echo "usage: $0 render|status|load|unload|grant" >&2; exit 2 ;;
esac
