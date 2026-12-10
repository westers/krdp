#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# farside-services.sh with a fake launchctl and a fake root folder: what it writes, what it refuses, what it asks launchd to do.
# Usage: MacServicesScriptTest.sh <farside-services.sh>
set -euo pipefail
script=$1
scratch=$(mktemp -d)
trap 'rm -rf -- "${scratch:?}"' EXIT

bin="$scratch/build/bin"
mkdir -p "$bin/farside-worker.app/Contents/MacOS" "$scratch/root" "$scratch/home"
: >"$bin/farside-console-host"
: >"$bin/farside-worker.app/Contents/MacOS/farside-worker"
printf 'x' >"$scratch/server.crt"
printf 'x' >"$scratch/server.key"

cat >"$scratch/launchctl" <<'EOF'
#!/usr/bin/env bash
echo "$*" >>"$FAKE_LOG"
if [ "$1" = print ]; then exit "${FAKE_PRINT_RC:-1}"; fi
exit 0
EOF
chmod +x "$scratch/launchctl"

export FARSIDE_ROOT="$scratch/root" FARSIDE_LAUNCHCTL="$scratch/launchctl" FAKE_LOG="$scratch/launchctl.log"
export FARSIDE_BUILD="$bin" FARSIDE_CERT="$scratch/server.crt" FARSIDE_KEY="$scratch/server.key"
export FARSIDE_OWNER=tester FARSIDE_OWNER_HOME="$scratch/home" FARSIDE_OWNER_UID=501
unset FARSIDE_LOCK_ON_DISCONNECT FARSIDE_ADDRESS

fail() { echo "FAIL: $*" >&2; exit 1; }
daemon="$scratch/root/Library/LaunchDaemons/io.github.westers.farside.console-host.plist"
agent="$scratch/root/Library/LaunchAgents/io.github.westers.farside.worker.plist"
has() { grep -qF -- "$2" "$1" || fail "$1 lacks: $2"; }
lacks() { if grep -qF -- "$2" "$1"; then fail "$1 has: $2"; fi; }

# 1. render writes both plists, under the prefix, with the defaults of Decisions D5 and D6 and lock on.
"$script" render >/dev/null
has "$daemon" "<string>$bin/farside-console-host</string>"
has "$daemon" "<string>$bin/farside-worker.app</string>"
has "$daemon" "<string>0.0.0.0</string>"
has "$daemon" "<string>$scratch/server.crt</string>"
has "$agent" "<string>--lock-on-disconnect</string>"
has "$agent" "<string>on</string>"
has "$agent" "<string>$scratch/home/Library/Logs/Farside/worker.log</string>"
lacks "$daemon" "@"
lacks "$agent" "@"
has "$daemon" "<key>Core</key><integer>0</integer>"
has "$daemon" "QT_MESSAGE_PATTERN"
has "$agent" "QT_MESSAGE_PATTERN"

# 2. the lock switch and the address are values, and a bad value is refused before anything is written.
rm -f -- "$daemon" "$agent"
FARSIDE_LOCK_ON_DISCONNECT=off FARSIDE_ADDRESS=192.168.48.20 "$script" render >/dev/null
has "$agent" "<string>off</string>"
has "$daemon" "<string>192.168.48.20</string>"
rm -f -- "$daemon" "$agent"
if FARSIDE_LOCK_ON_DISCONNECT=maybe "$script" render >/dev/null 2>&1; then fail "a bad lock value was accepted"; fi
if FARSIDE_ADDRESS='1.2.3.4</string>' "$script" render >/dev/null 2>&1; then fail "a markup address was accepted"; fi
[ ! -e "$daemon" ] || fail "a refused render wrote a file"

# 3. install refuses while the hand-loaded test worker is loaded, and writes nothing.
: >"$FAKE_LOG"
if FAKE_PRINT_RC=0 "$script" install >/dev/null 2>&1; then fail "install ran with the test worker loaded"; fi
[ ! -e "$daemon" ] || fail "a refused install wrote a file"
if grep -q bootstrap "$FAKE_LOG"; then fail "a refused install called bootstrap"; fi

# 4. install writes both plists as 644 and asks launchd to load them in the right domains.
: >"$FAKE_LOG"
"$script" install >/dev/null
[ "$(ls -l "$daemon" | cut -c1-10)" = "-rw-r--r--" ] || fail "daemon plist mode"
[ "$(ls -l "$agent" | cut -c1-10)" = "-rw-r--r--" ] || fail "agent plist mode"
grep -q "^bootstrap system $daemon\$" "$FAKE_LOG" || fail "no bootstrap of the daemon: $(cat "$FAKE_LOG")"
grep -q "^bootstrap gui/501 $agent\$" "$FAKE_LOG" || fail "no bootstrap of the agent: $(cat "$FAKE_LOG")"
[ -d "$scratch/home/Library/Logs/Farside" ] || fail "no agent log folder"
[ -d "$scratch/root/var/log/farside" ] || fail "no daemon log folder"

# 5. install twice is fine (it boots the old job out first).
: >"$FAKE_LOG"
"$script" install >/dev/null
grep -q "^bootout system/io.github.westers.farside.console-host\$" "$FAKE_LOG" || fail "second install did not boot the daemon out first"

# 6. check refuses a missing worker bundle or certificate.
mv "$bin/farside-worker.app" "$scratch/aside"
if "$script" check >/dev/null 2>&1; then fail "check passed without the worker"; fi
mv "$scratch/aside" "$bin/farside-worker.app"
if FARSIDE_CERT="$scratch/none.crt" "$script" check >/dev/null 2>&1; then fail "check passed without the certificate"; fi
"$script" check >/dev/null || fail "check failed with everything in place"

# 7. uninstall boots both out, removes both plists and keeps the logs.
: >"$FAKE_LOG"
"$script" uninstall >/dev/null
[ ! -e "$daemon" ] && [ ! -e "$agent" ] || fail "uninstall left a plist"
grep -q "^bootout system/io.github.westers.farside.console-host\$" "$FAKE_LOG" || fail "no bootout of the daemon"
grep -q "^bootout gui/501/io.github.westers.farside.worker\$" "$FAKE_LOG" || fail "no bootout of the agent"
[ -d "$scratch/root/var/log/farside" ] || fail "uninstall removed the logs"
"$script" uninstall >/dev/null || fail "a second uninstall failed"

# 8. status never changes anything.
: >"$FAKE_LOG"
"$script" status >/dev/null || true
if grep -qE '^(bootstrap|bootout|kickstart|kill) ' "$FAKE_LOG"; then fail "status changed launchd state"; fi
echo "MacServicesScriptTest: all checks passed"
