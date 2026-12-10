#!/bin/bash
# farside-build-request.sh <build|test|g1|reload|status>
# Agent side (runs on Hal): asks the build helper that Steve runs in a Terminal on the Mac to perform
# one allow-listed action, waits for the result, prints its output and exits with its status.
# Env: FARSIDE_MAC_HOST (default westers@192.168.48.20), FARSIDE_MAC_REQ_DIR (default dev/farside-spike/m2/requests,
# relative to the remote $HOME), FARSIDE_REQUEST_TIMEOUT (default 1290 s). SSH_AUTH_SOCK must be set by the caller.
set -eu
action=${1:-}
case $action in build|test|g1|reload|status) ;; *) echo "usage: $0 build|test|g1|reload|status" >&2; exit 2;; esac
HOST=${FARSIDE_MAC_HOST:-westers@192.168.48.20}
DIR=${FARSIDE_MAC_REQ_DIR:-dev/farside-spike/m2/requests}
T=${FARSIDE_REQUEST_TIMEOUT:-1290}
id="$(date +%s)-$$-$RANDOM"
ssh_() { ssh -o BatchMode=yes -o ServerAliveInterval=15 "$HOST" "$@"; }

# 1. heartbeat check and atomic request write (dotfile tmp, then rename)
if ! ssh_ 'sh -s' <<EOS
d="\$HOME/$DIR"
[ -f "\$d/.alive" ] || exit 3
a=\$(cat "\$d/.alive" 2>/dev/null || echo 0)
n=\$(date +%s)
[ \$((n - a)) -le 15 ] || exit 3
umask 077
printf '%s\n' '$action' > "\$d/.$id.tmp" && mv "\$d/.$id.tmp" "\$d/$id.req"
EOS
then
  echo "build helper is not running: Steve starts it with ~/farside-build-helper.sh" >&2
  exit 3
fi

# 2. wait for the .done file (one ssh connection, remote loop)
ssh_ 'sh -s' <<EOS || { echo "timed out waiting for build helper result (id $id)" >&2; exit 124; }
d="\$HOME/$DIR"; i=0
while [ ! -f "\$d/$id.done" ]; do
  [ \$i -lt $T ] || exit 1
  sleep 1; i=\$((i + 1))
done
EOS

# 3. fetch output and status, then remove them
out=$(ssh_ "cat \"\$HOME/$DIR/$id.out\" 2>/dev/null || true")
rc=$(ssh_ "cat \"\$HOME/$DIR/$id.done\"" | tr -dc '0-9')
ssh_ "rm -f \"\$HOME/$DIR/$id.out\" \"\$HOME/$DIR/$id.done\"" || true
printf '%s\n' "$out"
exit "${rc:-1}"
