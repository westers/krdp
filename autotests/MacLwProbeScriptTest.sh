#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# lw-probe.sh without root: what `render` prints and what the script refuses. Nothing is installed.
# Usage: MacLwProbeScriptTest.sh <lw-probe.sh>
set -euo pipefail
script=$1
scratch=$(mktemp -d)
trap 'rm -rf -- "${scratch:?}"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
checks=0
ok() { checks=$((checks + 1)); }

bin="$scratch/build/bin"
mkdir -p "$bin/farside-worker.app/Contents/MacOS"
printf '#!/bin/sh\nexit 0\n' >"$bin/farside-worker.app/Contents/MacOS/farside-worker"
chmod +x "$bin/farside-worker.app/Contents/MacOS/farside-worker"

lint() {
    if [ "$(uname -s)" = Darwin ] && command -v plutil >/dev/null 2>&1; then plutil -lint "$1" >/dev/null
    else python3 -c 'import plistlib,sys; plistlib.load(sys.stdin.buffer)' <"$1"; fi
}
has() { grep -qF -- "$2" "$1" || fail "$1 lacks: $2"; ok; }
lacks() { if grep -qF -- "$2" "$1"; then fail "$1 has: $2"; fi; ok; }

# 1. every allowed name renders a valid plist with the LoginWindow session type and only --lw-probe.
for n in env displays capture sleepwake type encode; do
    "$script" render "$bin" "$n" >"$scratch/$n.plist" || fail "render $n failed"
    lint "$scratch/$n.plist" || fail "render $n is not a valid plist"
    ok
    has "$scratch/$n.plist" "<string>LoginWindow</string>"
    has "$scratch/$n.plist" "<key>LimitLoadToSessionType</key>"
    has "$scratch/$n.plist" "<string>--lw-probe</string>"
    has "$scratch/$n.plist" "<string>$n</string>"
    has "$scratch/$n.plist" "<string>/Library/Application Support/Farside/lwprobe/farside-worker.app/Contents/MacOS/farside-worker</string>"
    lacks "$scratch/$n.plist" "$bin"
    has "$scratch/$n.plist" "<string>/var/log/farside-lwprobe/$n.log</string>"
    has "$scratch/$n.plist" "<key>RunAtLoad</key><true/>"
    has "$scratch/$n.plist" "<key>KeepAlive</key><false/>"
    has "$scratch/$n.plist" "<key>HOME</key><string>/var/root</string>"
    has "$scratch/$n.plist" "<key>QT_ENABLE_REGEXP_JIT</key><string>0</string>"
    has "$scratch/$n.plist" "<string>io.github.westers.farside.lwprobe</string>"
    lacks "$scratch/$n.plist" "--source"
    lacks "$scratch/$n.plist" "capture-broker"
    lacks "$scratch/$n.plist" "@"
done

# 2. extra arguments are passed after the name, still without --source.
"$script" render "$bin" capture --seconds 5 >"$scratch/args.plist" || fail "render with arguments failed"
lint "$scratch/args.plist" || fail "render with arguments is not a valid plist"
has "$scratch/args.plist" "<string>--seconds</string>"
has "$scratch/args.plist" "<string>5</string>"
lacks "$scratch/args.plist" "--source"
# markup in an argument is escaped, not injected
"$script" render "$bin" env 'a&b<c>' >"$scratch/esc.plist" || fail "render with markup argument failed"
lint "$scratch/esc.plist" || fail "markup argument broke the plist"
has "$scratch/esc.plist" "<string>a&amp;b&lt;c&gt;</string>"
# the real product path flag is refused outright
if "$script" render "$bin" env --source capture >/dev/null 2>&1; then fail "--source was accepted"; fi
ok

# type takes a numeric start delay; type-child is spawned only by the type parent and is not installable.
"$script" render "$bin" type 10 >"$scratch/type10.plist" || fail "render type 10 failed"
lint "$scratch/type10.plist" || fail "render type 10 is not a valid plist"
has "$scratch/type10.plist" "<string>type</string>"
has "$scratch/type10.plist" "<string>10</string>"
lacks "$scratch/type10.plist" "type-child"

# 3. refusals: bad name rc 2, path with a space rc 2, relative path, missing binary, quote in path.
set +e
"$script" render "$bin" bogus >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "bad name rc=$rc, want 2"; ok
"$script" render "$bin" type-child hid >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "type-child rc=$rc, want 2"; ok
"$script" install "$bin" type-child >/dev/null 2>&1; rc=$?
[ "$rc" != 0 ] || fail "type-child was installable"; ok
"$script" render "$bin" >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "missing name rc=$rc, want 2"; ok
sp="$scratch/with space/bin"
mkdir -p "$sp/farside-worker.app/Contents/MacOS"; : >"$sp/farside-worker.app/Contents/MacOS/farside-worker"
"$script" render "$sp" env >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "path with a space rc=$rc, want 2"; ok
q="$scratch/q\"uote/bin"
mkdir -p "$q/farside-worker.app/Contents/MacOS"; : >"$q/farside-worker.app/Contents/MacOS/farside-worker"
"$script" render "$q" env >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "path with a quote rc=$rc, want 2"; ok
"$script" render build/bin env >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "relative path rc=$rc, want 2"; ok
"$script" render "$scratch/nothing" env >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "path without the worker rc=$rc, want 2"; ok
"$script" frobnicate >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "unknown command rc=$rc, want 2"; ok

# 4. install and uninstall without root: rc 1 and the message, nothing written.
if [ "$(id -u)" = 0 ]; then
    echo "skipping the no-root checks: running as root"
else
    out=$("$script" install "$bin" env 2>&1); rc=$?
    [ "$rc" = 1 ] || fail "install without root rc=$rc, want 1"
    case "$out" in *"run with sudo"*) ;; *) fail "install without root: no message: $out" ;; esac
    ok
    out=$("$script" uninstall 2>&1); rc=$?
    [ "$rc" = 1 ] || fail "uninstall without root rc=$rc, want 1"
    case "$out" in *"run with sudo"*) ;; *) fail "uninstall without root: no message: $out" ;; esac
    ok
fi
set -e

# 5. install and uninstall bodies against a temp root (LWPROBE_TEST_ROOT, non-root only).
if [ "$(id -u)" != 0 ]; then
    r="$scratch/troot"; export LWPROBE_TEST_ROOT="$r"
    cp="$r/Library/Application Support/Farside/lwprobe"
    pl="$r/Library/LaunchAgents/io.github.westers.farside.lwprobe.plist"
    echo bundle-data >"$bin/farside-worker.app/Contents/marker"
    "$script" install "$bin" env >/dev/null || fail "test-root install failed"
    [ -f "$pl" ] || fail "no plist installed"; ok
    [ -x "$cp/farside-worker.app/Contents/MacOS/farside-worker" ] || fail "no copy of the worker"; ok
    [ -f "$cp/farside-worker.app/Contents/marker" ] || fail "the bundle was not copied whole"; ok
    lint "$pl" || fail "installed plist invalid"
    has "$pl" "<string>/Library/Application Support/Farside/lwprobe/farside-worker.app/Contents/MacOS/farside-worker</string>"
    lacks "$pl" "$bin"
    [ -z "$(find "$cp" \( -perm -g=w -o -perm -o=w \) | head -1)" ] || fail "the copy is group/other writable"; ok
    set +e
    out=$("$script" install "$bin" env 2>&1); rc=$?
    set -e
    [ "$rc" != 0 ] || fail "a second install was accepted"
    case "$out" in *"uninstall"*) ;; *) fail "no uninstall hint: $out" ;; esac
    ok
    st=$("$script" status); case "$st" in *"Farside/lwprobe"*) ;; *) fail "status does not list the copy: $st" ;; esac; ok
    # a user process changing the source after install does not touch the copy
    echo changed >"$bin/farside-worker.app/Contents/marker"
    [ "$(cat "$cp/farside-worker.app/Contents/marker")" = bundle-data ] || fail "the copy follows the source"; ok
    "$script" uninstall >/dev/null || fail "test-root uninstall failed"
    [ ! -e "$pl" ] && [ ! -e "$cp" ] || fail "uninstall left the plist or the copy"; ok
    "$script" uninstall >/dev/null || fail "a second uninstall failed"; ok
    unset LWPROBE_TEST_ROOT
fi

# 6. the login-window TEST ROUTE (task A5): render-route, and install-route / uninstall against a temp root.
bin2="$scratch/route/bin"
mkdir -p "$bin2/farside-worker.app/Contents/MacOS"
printf '#!/bin/sh\nexit 0\n' >"$bin2/farside-worker.app/Contents/MacOS/farside-worker"
printf '#!/bin/sh\nexit 0\n' >"$bin2/farside-console-host"
chmod +x "$bin2/farside-worker.app/Contents/MacOS/farside-worker" "$bin2/farside-console-host"
"$script" render-route "$bin2" westers host >"$scratch/rhost.plist" || fail "render-route host failed"
"$script" render-route "$bin2" westers worker >"$scratch/rworker.plist" || fail "render-route worker failed"
lint "$scratch/rhost.plist" || fail "route host plist is not valid"
lint "$scratch/rworker.plist" || fail "route worker plist is not valid"
ok
# the broker: a LaunchDaemon on port 3392, its own socket folder, the three variables, the root-owned copies, never the build folder
has "$scratch/rhost.plist" "<string>io.github.westers.farside.lwprobe.host</string>"
has "$scratch/rhost.plist" "<string>/Library/Application Support/Farside/lwprobe/farside-console-host</string>"
has "$scratch/rhost.plist" "<string>/Library/Application Support/Farside/lwprobe/farside-worker.app</string>"
has "$scratch/rhost.plist" "<string>--port</string>"
has "$scratch/rhost.plist" "<string>3392</string>"
has "$scratch/rhost.plist" "<string>--runtime-directory</string>"
has "$scratch/rhost.plist" "<string>/var/run/farside-lwprobe</string>"
has "$scratch/rhost.plist" "<key>FARSIDE_LWPROBE_ALLOW_ROOT_WORKER</key><string>1</string>"
has "$scratch/rhost.plist" "<key>FARSIDE_LWPROBE_USER</key><string>westers</string>"
has "$scratch/rhost.plist" "<key>QT_ENABLE_REGEXP_JIT</key><string>0</string>"
has "$scratch/rhost.plist" "<string>0.0.0.0</string>"
has "$scratch/rhost.plist" "<string>/private/var/root/farside-test/server.crt</string>"
has "$scratch/rhost.plist" "<key>KeepAlive</key><true/>"
lacks "$scratch/rhost.plist" "$bin2"
lacks "$scratch/rhost.plist" "3391"
lacks "$scratch/rhost.plist" "<string>/private/var/run/farside</string>"
lacks "$scratch/rhost.plist" "LimitLoadToSessionType"
# the worker: only in the LoginWindow session, the real capture source, the route's socket folder, the same switch
has "$scratch/rworker.plist" "<string>io.github.westers.farside.lwprobe.worker</string>"
has "$scratch/rworker.plist" "<key>LimitLoadToSessionType</key>"
has "$scratch/rworker.plist" "<string>LoginWindow</string>"
has "$scratch/rworker.plist" "<string>/Library/Application Support/Farside/lwprobe/farside-worker.app/Contents/MacOS/farside-worker</string>"
has "$scratch/rworker.plist" "<string>--source</string>"
has "$scratch/rworker.plist" "<string>capture</string>"
has "$scratch/rworker.plist" "<string>/var/run/farside-lwprobe</string>"
has "$scratch/rworker.plist" "<key>FARSIDE_LWPROBE_ALLOW_ROOT_WORKER</key><string>1</string>"
has "$scratch/rworker.plist" "<key>QT_ENABLE_REGEXP_JIT</key><string>0</string>"
has "$scratch/rworker.plist" "<string>off</string>"
lacks "$scratch/rworker.plist" "$bin2"
lacks "$scratch/rworker.plist" "FARSIDE_LWPROBE_USER"
lacks "$scratch/rworker.plist" "<string>--lw-probe</string>"
# options
"$script" render-route "$bin2" westers host --address 192.168.48.20 --certificate /private/var/root/x/a.crt --certificate-key /private/var/root/x/a.key >"$scratch/ropt.plist" || fail "render-route with options failed"
lint "$scratch/ropt.plist" || fail "route host plist with options is not valid"
has "$scratch/ropt.plist" "<string>192.168.48.20</string>"
has "$scratch/ropt.plist" "<string>/private/var/root/x/a.key</string>"
set +e
for bad in "" Root "1abc" "a b" 'a"b' "a<b" "-x" "root" "a/b" "$(printf 'a%.0s' $(seq 1 32))"; do
    "$script" render-route "$bin2" "$bad" host >/dev/null 2>&1; rc=$?
    [ "$rc" = 2 ] || fail "account '$bad' rc=$rc, want 2"; ok
done
"$script" render-route "$bin2" westers bogus >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "render-route bogus part rc=$rc, want 2"; ok
"$script" render-route "$bin2" westers host --address 1.2.3 >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "short address rc=$rc, want 2"; ok
"$script" render-route "$bin2" westers host --address 1.2.3.256 >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "address above 255 rc=$rc, want 2"; ok
"$script" render-route "$bin2" westers host --certificate "relative.crt" >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "relative certificate rc=$rc, want 2"; ok
"$script" render-route "$bin2" westers host --frob 1 >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "unknown option rc=$rc, want 2"; ok
"$script" render-route "$bin2" westers host --address >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "option without value rc=$rc, want 2"; ok
"$script" render-route "$bin" westers host >/dev/null 2>&1; rc=$?   # $bin has the worker but no broker
[ "$rc" = 2 ] || fail "build folder without the broker rc=$rc, want 2"; ok
"$script" render-route "$bin2" >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] || fail "render-route without an account rc=$rc, want 2"; ok
if [ "$(id -u)" != 0 ]; then
    out=$("$script" install-route "$bin2" westers 2>&1); rc=$?
    [ "$rc" = 1 ] || fail "install-route without root rc=$rc, want 1"
    case "$out" in *"run with sudo"*) ;; *) fail "install-route without root: no message: $out" ;; esac
    ok
fi
set -e

if [ "$(id -u)" != 0 ]; then
    r2="$scratch/rroot"; export LWPROBE_TEST_ROOT="$r2"
    cp2="$r2/Library/Application Support/Farside/lwprobe"
    rh="$r2/Library/LaunchDaemons/io.github.westers.farside.lwprobe.host.plist"
    rw="$r2/Library/LaunchAgents/io.github.westers.farside.lwprobe.worker.plist"
    pp="$r2/Library/LaunchAgents/io.github.westers.farside.lwprobe.plist"
    "$script" install-route "$bin2" westers >/dev/null || fail "test-root install-route failed"
    [ -f "$rh" ] && [ -f "$rw" ] || fail "the route plists were not installed"; ok
    lint "$rh" || fail "installed route host plist invalid"
    lint "$rw" || fail "installed route worker plist invalid"
    has "$rh" "<key>FARSIDE_LWPROBE_USER</key><string>westers</string>"
    lacks "$rh" "$bin2"
    lacks "$rw" "$bin2"
    [ "$(stat -c %a "$rh" 2>/dev/null || stat -f %Lp "$rh")" = 644 ] || fail "route host plist is not 0644"; ok
    [ "$(stat -c %a "$rw" 2>/dev/null || stat -f %Lp "$rw")" = 644 ] || fail "route worker plist is not 0644"; ok
    [ -x "$cp2/farside-console-host" ] || fail "no copy of the broker"; ok
    [ -x "$cp2/farside-worker.app/Contents/MacOS/farside-worker" ] || fail "no copy of the worker"; ok
    [ -z "$(find "$cp2" \( -perm -g=w -o -perm -o=w \) | head -1)" ] || fail "the route copy is group/other writable"; ok
    set +e
    out=$("$script" install-route "$bin2" westers 2>&1); rc=$?
    [ "$rc" = 1 ] || fail "a second install-route rc=$rc, want 1"
    case "$out" in *"uninstall"*) ;; *) fail "no uninstall hint after a second install-route: $out" ;; esac
    ok
    out=$("$script" install "$bin" env 2>&1); rc=$?
    [ "$rc" != 0 ] || fail "install was accepted while the route is installed"
    case "$out" in *"uninstall"*) ;; *) fail "no uninstall hint from install: $out" ;; esac
    ok
    set -e
    st=$("$script" status); case "$st" in *"lwprobe.host.plist"*) ;; *) fail "status does not list the route: $st" ;; esac; ok
    mkdir -p "$r2/var/run/farside-lwprobe"; : >"$r2/var/run/farside-lwprobe/worker.sock"
    "$script" uninstall >/dev/null || fail "test-root uninstall of the route failed"
    [ ! -e "$rh" ] && [ ! -e "$rw" ] && [ ! -e "$cp2" ] && [ ! -e "$r2/var/run/farside-lwprobe" ] || fail "uninstall left a route file"; ok
    # the probe job installed: install-route refuses
    "$script" install "$bin" env >/dev/null || fail "test-root probe install failed"
    set +e
    out=$("$script" install-route "$bin2" westers 2>&1); rc=$?
    set -e
    [ "$rc" = 1 ] || fail "install-route with the probe job installed rc=$rc, want 1"
    case "$out" in *"uninstall"*) ;; *) fail "no uninstall hint with the probe installed: $out" ;; esac
    ok
    [ ! -e "$rh" ] && [ ! -e "$rw" ] || fail "a refused install-route wrote a plist"; ok
    "$script" uninstall >/dev/null || fail "uninstall of the probe job failed"
    [ ! -e "$pp" ] || fail "uninstall left the probe plist"; ok
    unset LWPROBE_TEST_ROOT
fi
echo "MacLwProbeScriptTest: all checks passed ($checks checks)"
