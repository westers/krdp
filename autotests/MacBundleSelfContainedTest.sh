#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# The root-run Farside binaries (the broker and the worker app) must load no library from outside their own bundle folder
# and the macOS system folders, so no folder a normal user can write (Homebrew, /usr/local, a build tree, a home folder) is
# ever searched. Independent of farside-services.sh (it uses its own otool reading) so a bug there cannot hide a bug here.
# Usage: MacBundleSelfContainedTest.sh <folder holding farside-console-host and farside-worker.app> [farside-services.sh [farside-bundle.sh]]   (macOS only)
# A third argument (farside-bundle.sh) adds the re-run check. With the script it also runs its check-libs on the folder: both readings of the build must agree.
set -euo pipefail
bin=${1:?usage: MacBundleSelfContainedTest.sh <bin folder> [farside-services.sh]}
services=${2:-}
bundler=${3:-}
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

# Strings baked into the files (final review B2 I5): the load-command scan above cannot see a path a library compiled in (Homebrew's
# OPENSSLDIR, a FreeRDP install prefix, a D-Bus socket). Every library that carries a Homebrew, /usr/local or home-folder path must be in the
# table of docs/macos-login-window.md ("Paths baked into the libraries"), where each path is either neutralised (the two root plists and the
# programs pin the variables) or shown to be inert. A file that is not in the table fails: somebody has to decide about its paths first. The
# two programs themselves must carry none.
reviewed_baked() {   # <file name>
    case "$1" in
        libavcodec.*|libavdevice.*|libavfilter.*|libavformat.*|libavutil.*|libswresample.*|libswscale.*|libvpx.*) return 0 ;;   # the configure line, text only
        libcrypto.3.dylib|libcrypto.4.dylib) return 0 ;;                  # OPENSSLDIR, modules, engines: pinned by OPENSSL_* and SSL_CERT_* in the root plists
        libdbus-1.*) return 0 ;;                                            # default bus address: pinned by DBUS_*_BUS_ADDRESS
        libglib-2.0.*|libintl.*) return 0 ;;                                # XDG_DATA_DIRS default (pinned), message catalogue folders (data only)
        libfreerdp3.*|libwinpr3.*) return 0 ;;                              # install prefix: add-in loading and the NTLM SAM are never reached (see the table)
        QtNetwork) return 0 ;;                                              # /usr/local/ssl: Unix CA folders, not read on macOS (Keychain)
    esac
    return 1
}
baked=0
while IFS= read -r f; do
    file -b "$f" | grep -q 'Mach-O' || continue
    hits=$(strings -a "$f" | grep -E '/opt/homebrew|/usr/local|/Users/|/home/' | sort -u || true)
    [ -n "$hits" ] || continue
    baked=$((baked + 1))
    echo "baked-path: $(basename "$f"): $(printf '%s\n' "$hits" | head -n 2 | tr '\n' ' ' | cut -c1-160)"
    reviewed_baked "$(basename "$f")" || bad "$f carries a path under Homebrew, /usr/local or a home folder and is not in the table of docs/macos-login-window.md: $(printf '%s\n' "$hits" | head -n 3 | tr '\n' ' ')"
done < <(find "$bin/farside-console-host" "$bin/Frameworks" "$bin/farside-worker.app" -type f)

# Qt searches nothing outside the bundle: qt.conf is in place, and the real binaries (told to look elsewhere through the environment)
# print only folders inside the build folder. Run from the built binaries: a path under Homebrew, /usr/local or a home folder fails.
[ -f "$bin/qt.conf" ] || bad "no qt.conf beside the broker"
[ -f "$bin/farside-worker.app/Contents/Resources/qt.conf" ] || bad "no qt.conf in the worker bundle"
binreal=$(realpath "$bin")
check_paths() {   # <label> <command...>
    local label=$1 out line p
    shift
    out=$(QT_PLUGIN_PATH=/opt/homebrew/share/qt/plugins QT_QPA_PLATFORM_PLUGIN_PATH=/usr/local/plugins OPENSSL_CONF=/opt/homebrew/etc/openssl@3/openssl.cnf OPENSSL_MODULES=/opt/homebrew/lib "$@" --print-library-paths 2>&1) || { bad "$label --print-library-paths failed: $out"; return; }
    [ -n "$out" ] || bad "$label printed no library paths"
    while IFS= read -r line; do
        case "$line" in
            "env OPENSSL_CONF /dev/null"|"env OPENSSL_MODULES /var/empty"|"env OPENSSL_ENGINES /var/empty") continue ;;   # the bundled libcrypto must not read Homebrew's openssl.cnf
            env\ *) bad "$label: the OpenSSL environment is not pinned: $line"; continue ;;
            library-path\ *|plugins-path\ *) p=${line#* } ;;
            *) bad "$label printed an unexpected line: $line"; continue ;;
        esac
        case "$p" in
            "$binreal"/*|"$bin"/*) ;;
            *) bad "$label: Qt would search $p, outside the bundle" ;;
        esac
    done <<EOT
$out
EOT
}
check_paths "the broker" "$bin/farside-console-host"
check_paths "the worker" "$bin/farside-worker.app/Contents/MacOS/farside-worker"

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

# Running the bundling step again on an already bundled broker is a clean no-op (on a copy: the build folder is not touched).
if [ -n "$bundler" ]; then
    work=$(mktemp -d)
    trap 'rm -rf -- "${work:?}"' EXIT
    cp -R "$bin/Frameworks" "$work/Frameworks"
    cp "$bin/farside-console-host" "$work/farside-console-host"
    before=$(cd "$work" && find Frameworks farside-console-host -type f -exec cksum {} + | sort | cksum)
    if ! out=$(/bin/bash "$bundler" --dest "$work/Frameworks" --rpath @executable_path/Frameworks "$work/farside-console-host" 2>&1); then
        bad "re-running the bundler on a bundled tree failed: $out"
    else
        case "$out" in *"already bundled"*) ;; *) bad "re-run did not say it was a no-op: $out" ;; esac
        after=$(cd "$work" && find Frameworks farside-console-host -type f -exec cksum {} + | sort | cksum)
        [ "$before" = "$after" ] || bad "re-running the bundler changed the bundled files"
    fi
fi

[ "$fail" = 0 ] || exit 1
echo "MacBundleSelfContainedTest: $count Mach-O files, all inside the bundle or the system folders; $baked libraries carry a reviewed baked-in path"
