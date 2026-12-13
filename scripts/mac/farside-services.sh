#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Farside's launchd services on this Mac (plan 3, extended by plan B task 10):
#   console-host   LaunchDaemon  /Library/LaunchDaemons   root, starts at boot, listens on port 3391
#   worker         LaunchAgent   /Library/LaunchAgents    the console user, starts at every login (Aqua session only)
#   worker.loginwindow  LaunchAgent  /Library/LaunchAgents  root, LoginWindow session only: serves the login screen
# The binaries run from a root-owned copy in /Library/Application Support/Farside/bin (the previous copy stays in bin.prev),
# never from the build folder. The copy holds farside-console-host, farside-worker.app and Frameworks (every library they
# load; the build makes it, scripts/mac/farside-bundle.sh), so no root process loads a library from a folder a normal user
# can write.
#   render     renders the three plists to a scratch folder, lints them, prints them, removes the folder (safe for an agent)
#   check      checks the build folder (signatures, libraries, symbolic links), the certificate and the settings (safe for an agent)
#   check-libs only the library and symbolic-link scan of the build folder                                         (safe for an agent)
#   status     shows what launchd knows and the log tails; changes nothing                                          (safe for an agent)
#   install    STEVE, sudo: checks, copies the binaries, writes the three plists, loads the daemon and the Aqua agent
#              (the login-window agent loads at the next login window), creates the allow-list once
#   uninstall  STEVE, sudo: unloads, removes the three plists and both binary copies (the allow-list and the logs stay)
# Install as the logged-in user: `sudo scripts/mac/farside-services.sh install` (the owner is $SUDO_USER; a plain root login is refused).
# Settings are environment variables, and sudo drops them, so pass them through env:
#   sudo env FARSIDE_LOCK_ON_DISCONNECT=off scripts/mac/farside-services.sh install     (recovery lever: no lock when a client leaves)
#   also: FARSIDE_BUILD, FARSIDE_ADDRESS (0.0.0.0), FARSIDE_CERT, FARSIDE_KEY, FARSIDE_OWNER. Test hooks: FARSIDE_ROOT,
#   FARSIDE_LAUNCHCTL, FARSIDE_OTOOL, FARSIDE_CODESIGN, FARSIDE_PGREP, FARSIDE_OWNER_HOME, FARSIDE_OWNER_UID, FARSIDE_BOOTOUT_TRIES,
#   FARSIDE_ALLOW_UNSIGNED=1 (only with FARSIDE_ROOT: a scratch root has no signed build).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${FARSIDE_ROOT:-}"                       # test hook: prefix for every system path
LAUNCHCTL="${FARSIDE_LAUNCHCTL:-launchctl}"    # test hook
OTOOL="${FARSIDE_OTOOL:-otool}"                # test hook
CODESIGN="${FARSIDE_CODESIGN:-codesign}"       # test hook
PGREP="${FARSIDE_PGREP:-pgrep}"                # test hook
PLUTIL="${FARSIDE_PLUTIL:-plutil}"             # test hook
BOOTOUT_TRIES="${FARSIDE_BOOTOUT_TRIES:-20}"   # test hook: how many half seconds a bootout is waited for
ALLOW_UNSIGNED="${FARSIDE_ALLOW_UNSIGNED:-}"   # test hook, honoured only together with FARSIDE_ROOT
DLABEL="io.github.westers.farside.console-host"
ALABEL="io.github.westers.farside.worker"
LLABEL="io.github.westers.farside.worker.loginwindow"
TEST_LABEL="io.github.westers.farside.worker.test"
DPLIST="$ROOT/Library/LaunchDaemons/$DLABEL.plist"
APLIST="$ROOT/Library/LaunchAgents/$ALABEL.plist"
LPLIST="$ROOT/Library/LaunchAgents/$LLABEL.plist"
DLOGDIR="$ROOT/var/log/farside"
BINDIR_REAL="/Library/Application Support/Farside/bin"   # the path the plists carry
BINROOT="$ROOT/Library/Application Support/Farside"
BINDIR="$ROOT$BINDIR_REAL"                               # where this script writes
PREVDIR="$BINROOT/bin.prev"
USERSFILE="$BINROOT/login-window-users"
LOGDIR_REAL="/var/log/farside"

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
    if [ -n "$ALLOW_UNSIGNED" ] && [ -z "$ROOT" ]; then
        die "FARSIDE_ALLOW_UNSIGNED is a test hook and works only together with FARSIDE_ROOT"
    fi
}

# On a Mac the plists must lint: a missing plutil is an error, never a silent pass.
lint() {
    if [ "$(uname -s)" = Darwin ]; then
        command -v "$PLUTIL" >/dev/null 2>&1 || die "plutil not found: the plists cannot be checked"
        "$PLUTIL" -lint "$@" >/dev/null
    fi
}

# render_to <daemon plist path> <agent plist path> <login-window agent plist path>
render_to() {
    validate
    sed -e "s|@BIN@|$(sub "$BINDIR_REAL")|g" -e "s|@CERT@|$(sub "$CERT")|g" -e "s|@KEY@|$(sub "$KEY")|g" \
        -e "s|@ADDRESS@|$(sub "$ADDRESS")|g" -e "s|@LOGDIR@|$(sub "$LOGDIR_REAL")|g" \
        "$HERE/console-host.daemon.plist.in" >"$1"
    sed -e "s|@WORKER@|$(sub "$BINDIR_REAL/farside-worker.app")|g" -e "s|@LOCK@|$LOCK|g" -e "s|@LOGDIR@|$(sub "$ALOGDIR")|g" \
        "$HERE/worker.service.agent.plist.in" >"$2"
    sed -e "s|@WORKER@|$(sub "$BINDIR_REAL/farside-worker.app")|g" -e "s|@LOGDIR@|$(sub "$LOGDIR_REAL")|g" \
        "$HERE/worker.loginwindow.agent.plist.in" >"$3"
    lint "$1" "$2" "$3"
}

# ---- what a root process would load, and from where -------------------------------------------------------------------
LIB_ERRORS=0
lib_error() { echo "ERROR: $*" >&2; LIB_ERRORS=$((LIB_ERRORS + 1)); }

otool_refs() { "$OTOOL" -L "$1" 2>/dev/null | tail -n +2 | sed -e 's/^[[:space:]]*//' -e 's/ (compatibility version.*$//' || true; }
otool_rpaths() {
    "$OTOOL" -l "$1" 2>/dev/null | awk '/cmd LC_RPATH/ {r=1; next} r && /^ *path / {sub(/^ *path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print; r=0}' || true
}
is_macho() { "$OTOOL" -L "$1" >/dev/null 2>&1; }
within() { case "$1" in "$2"|"$2"/*) return 0 ;; esac; return 1; }

# True when the path and every folder above it belong to root and are not writable by group or others.
root_safe() {
    local p=$1
    while :; do
        [ -e "$p" ] || return 1
        [ -z "$(find "$p" -maxdepth 0 \( ! -user root -o -perm -020 -o -perm -002 \) 2>/dev/null)" ] || return 1
        [ "$p" = / ] && return 0
        p=$(dirname "$p")
    done
}

expand_token() {   # <path with @loader_path or @executable_path> <loader folder> <executable folder>
    case "$1" in
        @loader_path*) printf '%s' "$2${1#@loader_path}" ;;
        @executable_path*) printf '%s' "$3${1#@executable_path}" ;;
        *) printf '%s' "$1" ;;
    esac
}

# Prints the path a reference loads ("" for a macOS system library); returns 1 when nothing is found.
load_target() {   # <reference> <file that holds it> <executable folder>
    local ref=$1 f=$2 exedir=$3 ldir rp cand
    ldir=$(dirname "$f")
    case "$ref" in
        /usr/lib/*|/System/*) return 0 ;;
        @rpath/*)
            while IFS= read -r rp; do
                [ -n "$rp" ] || continue
                cand="$(expand_token "$rp" "$ldir" "$exedir")/${ref#@rpath/}"
                if [ -e "$cand" ]; then printf '%s' "$cand"; return 0; fi
            done <<EOF
$(otool_rpaths "$f")
EOF
            return 1 ;;
        @loader_path/*|@executable_path/*)
            cand=$(expand_token "$ref" "$ldir" "$exedir")
            [ -e "$cand" ] || return 1
            printf '%s' "$cand" ;;
        /*) [ -e "$ref" ] || return 1; printf '%s' "$ref" ;;
        *) return 1 ;;
    esac
}

# The parts of a build folder (or of its root-owned copy) that hold code.
bundle_items() { local i; for i in farside-console-host farside-worker.app Frameworks qt.conf; do [ -e "$1/$i" ] && echo "$i"; done; return 0; }

# Every Mach-O file in the tree must load only system libraries and files inside the tree, or a file that root owns in
# folders that only root can write. Counts what it finds in LIB_ERRORS.
scan_file() {   # <tree> <real path of the tree> <file>
    local tree=$1 treereal=$2 f=$3 exedir rp ref got real dir
    case "$f" in "$tree/farside-worker.app/"*) exedir="$tree/farside-worker.app/Contents/MacOS" ;; *) exedir=$tree ;; esac
    while IFS= read -r ref; do
        [ -n "$ref" ] || continue
        if ! got=$(load_target "$ref" "$f" "$exedir"); then
            lib_error "$f names $ref and it is not found inside the bundle"
            continue
        fi
        [ -n "$got" ] || continue
        real=$(realpath "$got")
        within "$real" "$treereal" && continue
        root_safe "$real" && continue
        lib_error "$f would load $ref from $real, a folder that is not owned by root or is writable by group or others"
    done <<EOF
$(otool_refs "$f")
EOF
    while IFS= read -r rp; do
        [ -n "$rp" ] || continue
        dir=$(expand_token "$rp" "$(dirname "$f")" "$exedir")
        case "$dir" in /*) ;; *) lib_error "$f has the rpath $rp, which is not a path"; continue ;; esac
        if [ -d "$dir" ] && within "$(realpath "$dir")" "$treereal"; then continue; fi
        if [ -d "$dir" ] && root_safe "$(realpath "$dir")"; then continue; fi
        lib_error "$f has the rpath $rp ($dir), outside the bundle and not a folder only root can write"
    done <<EOF
$(otool_rpaths "$f")
EOF
}

# A symbolic link is allowed only when it is relative and ends inside the part of the bundle it lives in (macOS frameworks
# hold such links: Versions/Current). An absolute link, a link that leaves its part, or a dangling link is an error.
scan_links() {   # <tree>
    local tree=$1 item l t r itemreal
    for item in $(bundle_items "$tree"); do
        [ -d "$tree/$item" ] || continue
        itemreal=$(realpath "$tree/$item")
        while IFS= read -r l; do
            [ -n "$l" ] || continue
            t=$(readlink "$l")
            case "$t" in /*) lib_error "$l is a symbolic link with the absolute target $t (a root-owned copy must not follow it)"; continue ;; esac
            [ -e "$l" ] || { lib_error "$l is a dangling symbolic link"; continue; }
            r=$(realpath "$l")
            within "$r" "$itemreal" || lib_error "$l is a symbolic link that leaves its bundle (it ends at $r)"
        done <<EOF
$(find "$tree/$item" -type l)
EOF
    done
}

check_bundle() {   # <tree> <what it is called in messages>
    local tree=$1 label=$2 treereal f item
    LIB_ERRORS=0
    command -v "$OTOOL" >/dev/null 2>&1 || die "otool not found: the libraries of $label cannot be checked"
    treereal=$(realpath "$tree")
    scan_links "$tree"
    for item in $(bundle_items "$tree"); do
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            is_macho "$f" || continue
            scan_file "$tree" "$treereal" "$f"
        done <<EOF
$(find "$tree/$item" -type f)
EOF
    done
    [ "$LIB_ERRORS" = 0 ] || die "$LIB_ERRORS problem(s) in $label: it is not self-contained (the build bundles every library with scripts/mac/farside-bundle.sh) or holds a symbolic link a root-owned copy must not follow. Nothing was installed."
}

# Signatures: the broker, the worker app (deep), and every library and framework in Frameworks.
verify_signed() {   # <tree> <what it is called in messages>
    local tree=$1 label=$2 f
    if [ -n "$ALLOW_UNSIGNED" ]; then echo "check: unsigned $label allowed (test hook)"; return 0; fi
    "$CODESIGN" --verify --strict "$tree/farside-console-host" >/dev/null 2>&1 || die "the broker in $label is not validly signed"
    "$CODESIGN" --verify --deep --strict "$tree/farside-worker.app" >/dev/null 2>&1 || die "the worker bundle in $label is not validly signed"
    if [ -d "$tree/Frameworks" ]; then
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            "$CODESIGN" --verify --deep --strict "$f" >/dev/null 2>&1 || die "$f in $label is not validly signed"
        done <<EOF
$(find "$tree/Frameworks" -maxdepth 1 \( -name '*.framework' -o -name '*.dylib' \))
EOF
    fi
}

check_all() {   # the build folder: files, signatures, libraries
    [ -f "$BUILD/farside-console-host" ] || die "no broker at $BUILD/farside-console-host"
    [ -d "$BUILD/farside-worker.app" ] || die "no worker bundle at $BUILD/farside-worker.app"
    verify_signed "$BUILD" "the build folder"
    check_bundle "$BUILD" "the build folder"
}

check() {
    validate
    check_all
    # The certificate may be in a root-only folder: a normal user cannot look, so only a root run (or a test) checks it.
    if [ "$(id -u)" = 0 ] || [ -n "$ROOT" ]; then
        [ -f "$CERT" ] || die "no certificate at $CERT"
        [ -f "$KEY" ] || die "no certificate key at $KEY"
    fi
    echo "check: ok (build $BUILD, address $ADDRESS, lock on disconnect $LOCK)"
}

check_libs() {
    validate
    [ -f "$BUILD/farside-console-host" ] || die "no broker at $BUILD/farside-console-host"
    [ -d "$BUILD/farside-worker.app" ] || die "no worker bundle at $BUILD/farside-worker.app"
    check_bundle "$BUILD" "the build folder"
    echo "check-libs: ok (every library the broker and the worker load is inside $BUILD or a macOS system folder)"
}

is_loaded() { "$LAUNCHCTL" print "$1" >/dev/null 2>&1; }

# Boot a job out and wait (bounded) until launchd no longer knows the label: an immediate bootstrap of the same label can
# fail with error 5. A bootout that fails while the job stays loaded is reported with launchctl's own words; a job that was
# not loaded to begin with is fine. Returns 1 when the job is still loaded at the end.
boot_out_try() {
    local n=0 out rc=0
    out=$("$LAUNCHCTL" bootout "$1" 2>&1) || rc=$?
    while is_loaded "$1"; do
        n=$((n + 1))
        if [ "$n" -gt "$BOOTOUT_TRIES" ]; then
            echo "farside-services: $1 is still loaded after bootout (launchctl said, exit $rc: ${out:-nothing})" >&2
            return 1
        fi
        sleep 0.5
    done
    return 0
}
boot_out() {   # only used for the first job: no file and no job was changed yet when it fails
    boot_out_try "$1" || die "$1 would not stop; no file was changed and no job was stopped by this run. Try: sudo launchctl bootout $1"
}

recovery_report() {
    # shellcheck disable=SC2012
    {
        echo "farside-services: could not load $1 ($2)."
        echo "  plists written: $(ls "$DPLIST" "$APLIST" "$LPLIST" 2>/dev/null | tr '\n' ' ')"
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

# ---- the root-owned copy of the binaries ------------------------------------------------------------------------------
copy_tree() {   # keeps relative symbolic links and the signatures
    if command -v ditto >/dev/null 2>&1; then ditto "$1" "$2"; else cp -a "$1" "$2"; fi
}

verify_copy() {   # <staged folder>
    local new=$1 want got
    if [ -n "$(find "$new" ! -type l \( -perm -020 -o -perm -002 \) 2>/dev/null)" ]; then
        die "the staged copy has files that group or others can write; nothing was installed"
    fi
    if [ -z "$ROOT" ] && [ -n "$(find "$new" \( ! -user root -o ! -group wheel \) 2>/dev/null)" ]; then
        die "the staged copy is not owned by root:wheel; nothing was installed"
    fi
    check_bundle "$new" "the copy"
    verify_signed "$new" "the copy"
    if [ -z "$ALLOW_UNSIGNED" ]; then
        want=$("$CODESIGN" -d -r- "$BUILD/farside-worker.app" 2>&1 | grep 'designated =>' || true)
        got=$("$CODESIGN" -d -r- "$new/farside-worker.app" 2>&1 | grep 'designated =>' || true)
        [ -n "$want" ] && [ "$want" = "$got" ] || die "the copied worker has another designated requirement than the build; nothing was installed"
    fi
}

STAGE_DIR=""
CREATED_BINROOT=""   # set when this run created the Farside folder: a refusal removes it again (nothing is left behind)
MOVE="${FARSIDE_MV:-mv}"   # test hook: the move that puts the verified copy in place
# Copies the verified build to <BINROOT>/bin.new. Changes nothing that is installed.
stage_binaries() {
    local item
    STAGE_DIR="$BINROOT/bin.new"
    [ -d "$BINROOT" ] || CREATED_BINROOT=1
    install -d -m 755 "$BINROOT"
    rm -rf -- "${STAGE_DIR:?}"                  # our own staging folder
    install -d -m 755 "$STAGE_DIR"
    for item in $(bundle_items "$BUILD"); do
        if [ -d "$BUILD/$item" ]; then copy_tree "$BUILD/$item" "$STAGE_DIR/$item"; else install -m "$([ "$item" = qt.conf ] && echo 644 || echo 755)" "$BUILD/$item" "$STAGE_DIR/$item"; fi
    done
    if [ -z "$ROOT" ]; then chown -R root:wheel "$STAGE_DIR"; fi
    chmod -R go-w "$STAGE_DIR"
    verify_copy "$STAGE_DIR"
}

# The stopped jobs' binaries are swapped for the verified copy; the one before stays in bin.prev.
swap_binaries() {
    local had=""
    if [ -d "$BINDIR" ]; then
        rm -rf -- "${PREVDIR:?}"
        mv "$BINDIR" "$PREVDIR" || die "cannot move the installed copy to bin.prev; the daemon and the Aqua agent were stopped and their plists are unchanged (run install again, or: sudo launchctl bootstrap system $DPLIST)"
        had=1
    fi
    if ! "$MOVE" "$STAGE_DIR" "$BINDIR"; then
        if [ -n "$had" ]; then
            mv "$PREVDIR" "$BINDIR" || die "cannot put the verified copy in place AND cannot restore the previous copy (it is $PREVDIR); the services are stopped"
            die "cannot put the verified copy in place; the previous copy was restored. The daemon and the Aqua agent were stopped and not restarted (run install again, or: sudo launchctl bootstrap system $DPLIST)"
        fi
        die "cannot put the verified copy in place; the daemon and the Aqua agent were stopped (nothing was installed before)"
    fi
    STAGE_DIR=""
}

# The allow-list is created once, with the installing user, and never rewritten. Its folder belongs to root and is not
# writable by group or others (the broker refuses a list that others can write).
# An existing allow-list is trusted only when it is a plain file that root owns and nobody else can write; a symbolic link (also a
# dangling one: root would write through it) or anything else is refused with the reason. Run before anything is changed.
check_existing_allow_list() {
    if [ -L "$BINROOT" ]; then die "$BINROOT is a symbolic link; nothing was installed"; fi
    if [ -L "$USERSFILE" ]; then die "the allow-list $USERSFILE is a symbolic link (root would write or read through it); remove it and run install again. Nothing was installed"; fi
    [ -e "$USERSFILE" ] || return 0
    [ -f "$USERSFILE" ] || die "the allow-list $USERSFILE is not a regular file; nothing was installed"
    if [ -n "$(find "$USERSFILE" -maxdepth 0 \( -perm -020 -o -perm -002 \))" ]; then
        die "the allow-list $USERSFILE can be written by group or others; fix it (chmod go-w) and run install again. Nothing was installed"
    fi
    if [ -z "$ROOT" ] && [ -n "$(find "$USERSFILE" -maxdepth 0 \( ! -user root -o ! -group wheel \))" ]; then
        die "the allow-list $USERSFILE is not owned by root:wheel; fix it and run install again. Nothing was installed"
    fi
}
allow_list_name_ok() { [[ $OWNER =~ ^[A-Za-z0-9_][A-Za-z0-9_.-]{0,30}$ ]]; }
ensure_allow_list() {
    install -d -m 755 "$BINROOT"
    if [ -z "$ROOT" ]; then chown root:wheel "$BINROOT"; fi
    chmod go-w "$BINROOT"
    if [ -e "$USERSFILE" ]; then echo "install: allow-list kept: $USERSFILE"; return 0; fi
    allow_list_name_ok || die "the account name '$OWNER' cannot go into the allow-list"
    printf '# Accounts that may sign in at this Mac'"'"'s login window through Farside, one name per line.\n%s\n' "$OWNER" >"$USERSFILE"
    chmod 644 "$USERSFILE"
    if [ -z "$ROOT" ]; then chown root:wheel "$USERSFILE"; fi
    echo "install: allow-list written with $OWNER: $USERSFILE"
}

cleanup_install() {
    [ -z "${INSTALL_SCRATCH:-}" ] || rm -rf -- "${INSTALL_SCRATCH:?}"
    [ -z "$STAGE_DIR" ] || rm -rf -- "${STAGE_DIR:?}"
    if [ -n "$CREATED_BINROOT" ]; then rmdir "$BINROOT" 2>/dev/null || true; fi   # only succeeds while it is empty (a refused install)
}

loginwindow_pids() { "$PGREP" -f "farside-worker --seat login-window" 2>/dev/null | tr '\n' ' ' || true; }

install_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "install needs sudo"
    check    # signatures, libraries and symbolic links of the build folder: a build that is not self-contained is refused
    check_existing_allow_list
    if [ ! -e "$USERSFILE" ]; then
        allow_list_name_ok || die "the account name '$OWNER' cannot go into the allow-list (letters, digits, _ . -, at most 31 characters); nothing was installed"
    fi
    is_loaded "gui/$OWNER_UID/$TEST_LABEL" && die "the hand-loaded test worker ($TEST_LABEL) is loaded; run 'farside-agent.sh unload' first (two workers would fight over the broker socket)"
    if [ -z "$ROOT" ] && command -v lsof >/dev/null 2>&1; then
        if lsof -nP -iTCP:3391 -sTCP:LISTEN >/dev/null 2>&1 && ! is_loaded "system/$DLABEL"; then
            die "something already listens on port 3391 (a broker started by hand?); stop it first"
        fi
    fi
    INSTALL_SCRATCH="$(mktemp -d)"
    trap cleanup_install EXIT
    # Everything that can refuse happens before anything is changed: render, stage the copy and verify it.
    render_to "$INSTALL_SCRATCH/d.plist" "$INSTALL_SCRATCH/a.plist" "$INSTALL_SCRATCH/l.plist"
    stage_binaries
    mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents" "$DLOGDIR" "$ALOGDIR"
    chmod 755 "$DLOGDIR"
    if [ -z "$ROOT" ]; then chown "$OWNER" "$ALOGDIR"; chmod 700 "$ALOGDIR"; fi
    # A job that is already loaded is booted out first, so the new binaries and plists take effect.
    boot_out "system/$DLABEL"
    boot_out_try "gui/$OWNER_UID/$ALABEL" || die "the daemon system/$DLABEL was already stopped and is not running now; the agent would not stop and the binaries and plists are unchanged. Run install again, or: sudo launchctl bootstrap system $DPLIST"
    # Past the point where a refusal leaves nothing behind: only now is the allow-list created (a first install).
    ensure_allow_list
    swap_binaries
    install -m 644 "$INSTALL_SCRATCH/d.plist" "$DPLIST"
    install -m 644 "$INSTALL_SCRATCH/a.plist" "$APLIST"
    install -m 644 "$INSTALL_SCRATCH/l.plist" "$LPLIST"
    if [ -z "$ROOT" ]; then chown root:wheel "$DPLIST" "$APLIST" "$LPLIST"; fi
    boot_strap system "$DPLIST"
    # The agent loads into the owner's login session. Without one (nobody logged in) it loads by itself at the next login.
    if "$LAUNCHCTL" print "gui/$OWNER_UID" >/dev/null 2>&1; then
        boot_strap "gui/$OWNER_UID" "$APLIST"
    else
        echo "install: $OWNER is not logged in; the worker loads at the next login"
    fi
    echo "install: done. Binaries: $BINDIR_REAL (the previous copy: bin.prev). Logs: $DLOGDIR/console-host.log, $DLOGDIR/worker-loginwindow.log and $ALOGDIR/worker.log"
    echo "install: the login-window worker loads at the next login window (log out, or restart the Mac)."
    local pids
    pids=$(loginwindow_pids)
    if [ -n "$pids" ]; then echo "install: a login-window worker is running now (pid $pids) and keeps the old build until the next login window."; fi
    echo "FileVault: after a restart nothing of Farside runs until the disk is unlocked. From another computer run:"
    echo "  ssh $OWNER@<this Mac>     and give the account password; the Mac answers 'System successfully unlocked'."
    echo "  The broker starts about 3 s later. Accounts allowed at the login window: $USERSFILE"
}

uninstall_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "uninstall needs sudo"
    local still="" domain pids
    boot_out_try "gui/$OWNER_UID/$ALABEL" || still="$still gui/$OWNER_UID/$ALABEL"
    boot_out_try "system/$DLABEL" || still="$still system/$DLABEL"
    # The login-window job lives in the LoginWindow session, which launchctl cannot name from here (loginwindow/<n>/<label> is
    # no valid target). Removing its plist is enough: it is gone at the next login window.
    pids=$(loginwindow_pids)
    if [ -n "$pids" ]; then
        if [ -z "$still" ]; then
            echo "uninstall: a login-window worker is running (pid $pids). Its plist and its binaries are being removed now; stop it with:  sudo kill $pids" >&2
        else
            echo "uninstall: a login-window worker is running (pid $pids). Its plist is being removed; its binaries are kept because a job is still loaded; stop it with:  sudo kill $pids" >&2
        fi
        echo "uninstall: it is gone at the next login window anyway, because its plist is removed." >&2
    fi
    rm -f -- "${DPLIST:?}" "${APLIST:?}" "${LPLIST:?}"   # the plists first: nothing is started from a missing binary
    if [ -z "$still" ]; then
        rm -rf -- "${BINDIR:?}" "${PREVDIR:?}"      # our own folders; the allow-list and the logs stay
    fi
    if [ -n "$still" ]; then
        for domain in $still; do echo "uninstall: $domain is STILL LOADED (try: sudo launchctl bootout $domain); the binaries were kept, run uninstall again" >&2; done
        exit 1
    fi
    echo "uninstall: done. The allow-list ($USERSFILE) and the logs stay."
}

status() {
    local label domain
    for domain in "system/$DLABEL" "gui/$OWNER_UID/$ALABEL"; do
        echo "== $domain"
        "$LAUNCHCTL" print "$domain" 2>&1 | grep -E 'state|pid|last exit code|runs|path' | head -n 8 || echo "not loaded"
    done
    echo "== $LLABEL (LoginWindow session: not queryable from here; it is loaded only while the login window is up)"
    echo "== plists"
    ls -l "$DPLIST" "$APLIST" "$LPLIST" 2>&1 || true
    echo "== binaries"
    ls -ld "$BINDIR" "$PREVDIR" "$USERSFILE" 2>&1 || true
    for label in "$DLOGDIR/console-host.log" "$DLOGDIR/worker-loginwindow.log" "$ALOGDIR/worker.log"; do
        if [ -f "$label" ]; then
            echo "--- $label (last 15 lines)"
            tail -n 15 "$label" 2>&1 || echo "(cannot read it as this user; try sudo)"
        fi
    done
    return 0
}

case "${1:-}" in
    render) RSCRATCH="$(mktemp -d)"; trap 'rm -rf -- "${RSCRATCH:?}"' EXIT
            render_to "$RSCRATCH/console-host.plist" "$RSCRATCH/worker.plist" "$RSCRATCH/worker-loginwindow.plist"
            if [ -n "$ROOT" ]; then mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents"
                cp "$RSCRATCH/console-host.plist" "$DPLIST"; cp "$RSCRATCH/worker.plist" "$APLIST"; cp "$RSCRATCH/worker-loginwindow.plist" "$LPLIST"
            else
                echo "--- console-host.plist"; cat "$RSCRATCH/console-host.plist"; echo "--- worker.plist"; cat "$RSCRATCH/worker.plist"
                echo "--- worker-loginwindow.plist"; cat "$RSCRATCH/worker-loginwindow.plist"
            fi
            echo "render: ok" ;;
    check) check ;;
    check-libs) check_libs ;;
    status) status ;;
    install) install_services ;;
    uninstall) uninstall_services ;;
    *) echo "usage: $0 render|check|check-libs|status|install|uninstall
  install/uninstall: sudo $0 install   (settings through env: sudo env FARSIDE_LOCK_ON_DISCONNECT=off $0 install)
  three plists: console-host (daemon), worker (Aqua agent), worker.loginwindow (LoginWindow agent)" >&2; exit 2 ;;
esac
