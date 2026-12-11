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
echo "MacLwProbeScriptTest: all checks passed ($checks checks)"
