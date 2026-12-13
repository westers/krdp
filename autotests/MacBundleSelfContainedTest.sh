#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# The root-run Farside binaries (the broker and the worker app) must load no library from outside their own bundle folder
# and the macOS system folders, so no folder a normal user can write (Homebrew, /usr/local, a build tree, a home folder) is
# ever searched. Independent of farside-services.sh (it uses its own otool reading) so a bug there cannot hide a bug here.
# Usage: MacBundleSelfContainedTest.sh <folder holding farside-console-host and farside-worker.app> [farside-services.sh]   (macOS only)
# With the script it also runs its check-libs on the folder: both readings of the build must agree.
set -euo pipefail
bin=${1:?usage: MacBundleSelfContainedTest.sh <bin folder> [farside-services.sh]}
services=${2:-}
fail=0
bad() { echo "FAIL: $*" >&2; fail=1; }

[ -f "$bin/farside-console-host" ] || { echo "FAIL: no broker in $bin" >&2; exit 1; }
[ -f "$bin/farside-worker.app/Contents/MacOS/farside-worker" ] || { echo "FAIL: no worker in $bin" >&2; exit 1; }
[ -d "$bin/Frameworks" ] || bad "no Frameworks folder beside the broker"
[ -d "$bin/farside-worker.app/Contents/Frameworks" ] || bad "no Frameworks folder in the worker bundle"

# scan <file> <folder that holds its @rpath libraries>
scan() {
    local f=$1 libdir=$2 ref rp ldir cand
    ldir=$(dirname "$f")
    while IFS= read -r ref; do
        [ -n "$ref" ] || continue
        case "$ref" in
            /usr/lib/*|/System/Library/*) ;;
            @rpath/*) [ -e "$libdir/${ref#@rpath/}" ] || bad "$f: $ref is not in $libdir" ;;
            @loader_path/*) cand="$ldir/${ref#@loader_path/}"; [ -e "$cand" ] || bad "$f: $ref does not exist" ;;
            @executable_path/*) bad "$f: $ref (the executable folder is not a bundle folder for a library)" ;;
            *) bad "$f: loads $ref from outside the bundle" ;;
        esac
    done < <(otool -L "$f" | tail -n +2 | sed -e 's/^[[:space:]]*//' -e 's/ (compatibility version.*$//')
    while IFS= read -r rp; do
        [ -n "$rp" ] || continue
        case "$rp" in
            @loader_path*|@executable_path*) ;;
            *) bad "$f: absolute rpath $rp" ;;
        esac
    done < <(otool -l "$f" | awk '/cmd LC_RPATH/ {r=1; next} r && /^ *path / {sub(/^ *path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print; r=0}')
}

count=0
scan_tree() {   # <tree root> <folder that holds the @rpath libraries>
    local f
    while IFS= read -r f; do
        file -b "$f" | grep -q 'Mach-O' || continue
        scan "$f" "$2"
        count=$((count + 1))
    done < <(find "$1" -type f)
}
scan "$bin/farside-console-host" "$bin/Frameworks"; count=$((count + 1))
scan_tree "$bin/Frameworks" "$bin/Frameworks"
scan_tree "$bin/farside-worker.app" "$bin/farside-worker.app/Contents/Frameworks"

# No symbolic link may leave its bundle or be absolute (a root copy must not follow a link into a user folder).
while IFS= read -r l; do
    t=$(readlink "$l")
    case "$t" in /*) bad "$l: absolute symbolic link to $t"; continue ;; esac
    r=$(realpath "$l" 2>/dev/null) || { bad "$l: dangling symbolic link"; continue; }
    case "$r" in "$(realpath "$bin")"/*) ;; *) bad "$l: symbolic link leaves the build folder ($r)" ;; esac
done < <(find "$bin/Frameworks" "$bin/farside-worker.app" -type l)

# Everything is signed (inside-out), so the copy a root install makes still verifies.
codesign --verify --strict "$bin/farside-console-host" 2>/dev/null || bad "the broker is not validly signed"
codesign --verify --deep --strict "$bin/farside-worker.app" 2>/dev/null || bad "the worker app does not verify with --deep --strict"
while IFS= read -r f; do
    file -b "$f" | grep -q 'Mach-O' || continue
    codesign --verify --strict "$f" 2>/dev/null || bad "$f is not validly signed"
done < <(find "$bin/Frameworks" -type f)

if [ -n "$services" ]; then
    FARSIDE_BUILD="$bin" FARSIDE_OWNER_HOME="$HOME" "$services" check-libs >/dev/null || bad "farside-services.sh check-libs refuses this build"
fi

[ "$fail" = 0 ] || exit 1
echo "MacBundleSelfContainedTest: $count Mach-O files, all inside the bundle or the system folders"
