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
#   rollback   STEVE, sudo: stops the services, puts the previous copy (bin.prev) and its three plists back, starts and verifies them
#   uninstall  STEVE, sudo: unloads, removes the three plists and the binary copies, bin.prev included (the allow-list and the logs stay)
# install verifies what it started (the daemon runs, the port answers, the Aqua agent runs when the owner is signed in) before it says
# "done". Any failure after the first job was stopped, and a failed verification, restore the previous build by themselves and say
# which build runs; the last lines printed say what to do next. install, rollback and uninstall refuse while a client is connected
# unless FARSIDE_FORCE=1 (a connected client is dropped and the Mac locks).
# Install as the logged-in user: `sudo scripts/mac/farside-services.sh install` (the owner is $FARSIDE_OWNER, else $SUDO_USER; a plain
# root login is refused by install; uninstall, rollback and status then take the console user).
# Settings are environment variables, and sudo drops them, so pass them through env:
#   sudo env FARSIDE_LOCK_ON_DISCONNECT=off scripts/mac/farside-services.sh install     (recovery lever: no lock when a client leaves)
#   also: FARSIDE_BUILD, FARSIDE_ADDRESS (0.0.0.0), FARSIDE_CERT, FARSIDE_KEY, FARSIDE_OWNER, FARSIDE_PORT (3391: the broker port the
#   verification and the connected-client check look at), FARSIDE_FORCE=1. Test hooks: FARSIDE_ROOT, FARSIDE_LAUNCHCTL, FARSIDE_OTOOL,
#   FARSIDE_CODESIGN, FARSIDE_PGREP, FARSIDE_LSOF, FARSIDE_STAT, FARSIDE_ID, FARSIDE_PORT_CHECK (a command: exit 0 when the port answers),
#   FARSIDE_VERIFY_WAIT (seconds, 10), FARSIDE_OWNER_HOME, FARSIDE_OWNER_UID, FARSIDE_BOOTOUT_TRIES, FARSIDE_FAIL_AT (only with
#   FARSIDE_ROOT: makes one step fail), FARSIDE_ALLOW_UNSIGNED=1 (only with FARSIDE_ROOT: a scratch root has no signed build).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${FARSIDE_ROOT:-}"                       # test hook: prefix for every system path
LAUNCHCTL="${FARSIDE_LAUNCHCTL:-launchctl}"    # test hook
OTOOL="${FARSIDE_OTOOL:-otool}"                # test hook
CODESIGN="${FARSIDE_CODESIGN:-codesign}"       # test hook
PGREP="${FARSIDE_PGREP:-pgrep}"                # test hook
PLUTIL="${FARSIDE_PLUTIL:-plutil}"             # test hook
LSOF="${FARSIDE_LSOF:-lsof}"                   # test hook
STAT="${FARSIDE_STAT:-stat}"                   # test hook
IDCMD="${FARSIDE_ID:-id}"                      # test hook
PORT_CHECK="${FARSIDE_PORT_CHECK:-}"           # test hook: command, exit 0 when the port answers
PORT="${FARSIDE_PORT:-3391}"
VERIFY_WAIT="${FARSIDE_VERIFY_WAIT:-10}"       # seconds the started services get to come up
RETRY_SLEEP="${FARSIDE_RETRY_SLEEP:-1}"         # test hook: seconds between two tries of a bootstrap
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
REJECTED="$BINROOT/bin.rejected"                         # the build a failed install or a rollback took out
PLISTS_PREV="$BINROOT/plists.prev"                       # the three plists that belong to bin.prev
PLISTS_NEXT="$BINROOT/plists.next"                       # the plists of the installed copy, on their way to become plists.prev
USERSFILE="$BINROOT/login-window-users"
LOGDIR_REAL="/var/log/farside"

# The owner: FARSIDE_OWNER, then SUDO_USER, then the account that runs the script; from a root login shell (no sudo) the console user.
OWNER_SOURCE=given
if [ -n "${FARSIDE_OWNER:-}" ]; then OWNER=$FARSIDE_OWNER
elif [ -n "${SUDO_USER:-}" ]; then OWNER=$SUDO_USER
else
    OWNER=$("$IDCMD" -un)
    if [ "$OWNER" = root ]; then
        console_user=$("$STAT" -f %Su /dev/console 2>/dev/null || true)
        if [ -n "$console_user" ] && [ "$console_user" != root ]; then OWNER=$console_user; OWNER_SOURCE=console; fi
    fi
fi
OWNER_HOME="${FARSIDE_OWNER_HOME:-$(dscl . -read "/Users/$OWNER" NFSHomeDirectory 2>/dev/null | tail -n 1 | sed -e 's/^NFSHomeDirectory:[[:space:]]*//' -e 's/^[[:space:]]*//' || true)}"
OWNER_UID="${FARSIDE_OWNER_UID:-$("$IDCMD" -u "$OWNER" 2>/dev/null || true)}"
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
    case "$PORT" in ""|*[!0-9]*) die "FARSIDE_PORT must be a port number, not '$PORT'" ;; esac
    [ "$PORT" -ge 1 ] && [ "$PORT" -le 65535 ] || die "FARSIDE_PORT must be between 1 and 65535, not '$PORT'"
    case "$VERIFY_WAIT" in ""|*[!0-9]*) die "FARSIDE_VERIFY_WAIT must be a number of seconds, not '$VERIFY_WAIT'" ;; esac
    if [ "$OWNER_SOURCE" = console ]; then   # taken from /dev/console: held to the same name rules as the allow-list
        allow_list_name_ok || die "the console user '$OWNER' has a name the allow-list cannot hold; set FARSIDE_OWNER"
    fi
    [ -n "$OWNER_UID" ] || die "there is no account called '$OWNER' (no user id)"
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

# The worker is signed with the hardened runtime. com.apple.security.cs.disable-library-validation lets a root process load code that
# is not signed by the same team; it is needed only while the signing identity has no team id (library validation compares team ids,
# and the self-signed "Farside Local Signing" has none). With a team identity the entitlement must be gone.
LIBVAL_ENTITLEMENT="com.apple.security.cs.disable-library-validation"
LIBVAL_WARNED=""
check_entitlement() {   # <tree> <what it is called in messages>
    local tree=$1 label=$2 out team
    [ -z "$ALLOW_UNSIGNED" ] || return 0
    [ -d "$tree/farside-worker.app" ] || return 0
    out=$("$CODESIGN" -d --entitlements - "$tree/farside-worker.app" 2>&1 || true)
    case "$out" in *"$LIBVAL_ENTITLEMENT"*) ;; *) return 0 ;; esac
    out=$("$CODESIGN" -dvv "$tree/farside-worker.app" 2>&1 || true)
    team=$(printf '%s\n' "$out" | sed -n 's/^TeamIdentifier=//p' | head -n 1)
    case "$team" in
        ""|"not set")
            [ -z "$LIBVAL_WARNED" ] || return 0      # one line is enough: the installed copy is the same signature as the build
            LIBVAL_WARNED=1
            echo "WARNING: the worker in $label is signed with $LIBVAL_ENTITLEMENT (the signing identity has no team id, so macOS cannot validate the bundled libraries without it, and a root process can load unsigned code through it); sign with a team identity and build with -DFARSIDE_SIGNING_HAS_TEAM_ID=ON to drop it (docs/macos-login-window.md)" >&2 ;;
        *) die "the worker in $label is signed with $LIBVAL_ENTITLEMENT although the signing identity has the team id $team; rebuild with -DFARSIDE_SIGNING_HAS_TEAM_ID=ON so the entitlement is dropped. Nothing was installed" ;;
    esac
}

check_all() {   # the build folder: files, signatures, libraries
    [ -f "$BUILD/farside-console-host" ] || die "no broker at $BUILD/farside-console-host"
    [ -d "$BUILD/farside-worker.app" ] || die "no worker bundle at $BUILD/farside-worker.app"
    verify_signed "$BUILD" "the build folder"
    check_entitlement "$BUILD" "the build folder"
    check_bundle "$BUILD" "the build folder"
}

check() {
    validate
    check_all
    # The installed copy: a worker that still carries the entitlement with a team identity is an error here too.
    if [ -d "$BINDIR/farside-worker.app" ]; then check_entitlement "$BINDIR" "the installed copy"; fi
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

# Retry a few times (bootstrap right after a bootout can fail with error 5). Returns 1 when launchd would not load the job.
bootstrap_try() {   # <domain> <plist>
    local n=0
    until "$LAUNCHCTL" bootstrap "$1" "$2"; do
        n=$((n + 1))
        if [ "$n" -ge 4 ]; then echo "farside-services: launchd would not load $2 into $1" >&2; return 1; fi
        sleep "$RETRY_SLEEP"
    done
}

# ---- what is running, and is the broker usable --------------------------------------------------------------------------
job_field() {   # <label path> <state|pid>: the first "state = x" or "pid = n" line of launchctl print
    "$LAUNCHCTL" print "$1" 2>/dev/null | awk -v k="$2" '$1 == k && $2 == "=" {print $3; exit}' || true
}
job_running() { [ "$(job_field "$1" state)" = running ] && [ -n "$(job_field "$1" pid)" ]; }
owner_logged_in() { "$LAUNCHCTL" print "gui/$OWNER_UID" >/dev/null 2>&1; }

port_answers() {   # a TCP connect to the broker port on this Mac
    if [ -n "$PORT_CHECK" ]; then "$PORT_CHECK" "$PORT"; return; fi
    (exec 3<>"/dev/tcp/127.0.0.1/$PORT") 2>/dev/null
}

VERIFY_WHY=""
# Up to VERIFY_WAIT seconds for: the daemon running (state running, with a pid), the port answering, and, when the owner is signed in,
# the Aqua agent running. Sets VERIFY_WHY to the first thing still wrong. Returns 1 when something is.
verify_services() {
    local tries=$((VERIFY_WAIT * 2)) i=0 need_agent=""
    owner_logged_in && need_agent=1
    while :; do
        VERIFY_WHY=""
        if ! job_running "system/$DLABEL"; then
            VERIFY_WHY="the daemon system/$DLABEL is not running (launchd state: $(job_field "system/$DLABEL" state))"
        elif ! port_answers; then
            VERIFY_WHY="nothing answers on port $PORT of this Mac (the broker started and is not listening)"
        elif [ -n "$need_agent" ] && ! job_running "gui/$OWNER_UID/$ALABEL"; then
            VERIFY_WHY="the worker agent gui/$OWNER_UID/$ALABEL is not running (launchd state: $(job_field "gui/$OWNER_UID/$ALABEL" state))"
        fi
        [ -n "$VERIFY_WHY" ] || return 0
        [ "$i" -lt "$tries" ] || return 1
        i=$((i + 1))
        sleep 0.5
    done
}

# A connected client is dropped when the broker stops, and the worker locks the Mac when its client goes. Skipped when the broker is
# not running. FARSIDE_FORCE=1 goes on.
refuse_if_client_connected() {   # <verb>
    local n
    job_running "system/$DLABEL" || return 0
    command -v "$LSOF" >/dev/null 2>&1 || { [ "${FARSIDE_FORCE:-}" = 1 ] && return 0; die "$1: lsof not found, so it cannot be seen whether a client is connected; nothing was changed. Run again with FARSIDE_FORCE=1 to go on anyway"; }
    n=$("$LSOF" -nP -iTCP:"$PORT" -sTCP:ESTABLISHED 2>/dev/null | tail -n +2 | wc -l | tr -d ' ' || true)
    [ "${n:-0}" -gt 0 ] || return 0
    if [ "${FARSIDE_FORCE:-}" = 1 ]; then
        echo "$1: FARSIDE_FORCE=1: going on with a client connected on port $PORT; it is dropped now and the Mac locks." >&2
        return 0
    fi
    die "$1: a client is connected on port $PORT; $1 would drop it and the Mac would lock. Nothing was changed. Disconnect the client first, or run again with FARSIDE_FORCE=1 (sudo env FARSIDE_FORCE=1 $0 $1)"
}

# A failure the tests can ask for (only with a scratch root): FARSIDE_FAIL_AT=<step>.
inject() { [ -n "$ROOT" ] && [ "${FARSIDE_FAIL_AT:-}" = "$1" ] || return 0; echo "farside-services: failure injected at $1 (test hook)" >&2; return 1; }

show_log_tail() {
    [ -f "$DLOGDIR/console-host.log" ] || return 0
    echo "farside-services: the last lines of $DLOGDIR/console-host.log:" >&2
    tail -n 15 "$DLOGDIR/console-host.log" 2>&1 | sed -e 's/^/  | /' >&2 || true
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
    PRIOR_BIN=${had:-0}
    if ! "$MOVE" "$STAGE_DIR" "$BINDIR"; then
        if [ -n "$had" ]; then
            mv "$PREVDIR" "$BINDIR" || die "cannot put the verified copy in place AND cannot restore the previous copy (it is $PREVDIR); the services are stopped"
            die "cannot put the verified copy in place; the previous copy was restored. The daemon and the Aqua agent were stopped; they are started again from it"
        fi
        die "cannot put the verified copy in place; the daemon and the Aqua agent were stopped (nothing was installed before)"
    fi
    STAGE_DIR=""
    SWAPPED=1
}

# The three plists that belong to the copy that goes to bin.prev, kept beside it for a restore. They are copied first (plists.next) and
# become plists.prev only once the swap went through, so a refusal before it leaves the pair bin.prev / plists.prev as it was.
save_previous_plists() {
    local p
    rm -rf -- "${PLISTS_NEXT:?}"
    mkdir -p "$PLISTS_NEXT"
    for p in "$DPLIST" "$APLIST" "$LPLIST"; do
        if [ -f "$p" ]; then cp -p "$p" "$PLISTS_NEXT/"; fi
    done
}
promote_previous_plists() { rm -rf -- "${PLISTS_PREV:?}"; mv "$PLISTS_NEXT" "$PLISTS_PREV"; }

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
    inject allow-list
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

# ---- going back to the previous build ---------------------------------------------------------------------------------
# What this run changed, so a restore puts back exactly that (set as the run goes).
ARMED=0              # the first job was stopped: a failure from here on restores the previous build
SWAPPED=0            # bin and bin.prev were swapped
PRIOR_BIN=0          # there was an installed copy before the swap (now bin.prev)
PLISTS_TOUCHED=0     # the plists were (about to be) replaced
FAIL_REASON=""

# Files back: the rejected copy aside, bin.prev as bin, the saved plists in place (a plist the previous install did not have goes).
restore_files() {
    local p
    rm -rf -- "${PLISTS_NEXT:?}"
    if [ "$SWAPPED" = 1 ]; then
        if [ -d "$BINDIR" ]; then rm -rf -- "${REJECTED:?}"; mv "$BINDIR" "$REJECTED" || return 1; fi
        if [ "$PRIOR_BIN" = 1 ] && [ -d "$PREVDIR" ]; then mv "$PREVDIR" "$BINDIR" || return 1; fi
    elif [ ! -d "$BINDIR" ] && [ -d "$PREVDIR" ]; then
        mv "$PREVDIR" "$BINDIR" || return 1      # a swap that died half way
    fi
    if [ "$PLISTS_TOUCHED" = 1 ]; then
        for p in "$DPLIST" "$APLIST" "$LPLIST"; do
            if [ -f "$PLISTS_PREV/$(basename "$p")" ]; then cp -p "$PLISTS_PREV/$(basename "$p")" "$p" || return 1; else rm -f -- "${p:?}"; fi
        done
    fi
    if [ "$SWAPPED" = 1 ]; then rm -rf -- "${PLISTS_PREV:?}"; fi
    return 0
}

# The commands that bring the previous build back by hand, for what is on disk now.
print_manual_commands() {
    echo "  sudo launchctl bootout system/$DLABEL"
    echo "  sudo launchctl bootout gui/$OWNER_UID/$ALABEL"
    if [ -d "$PREVDIR" ]; then
        if [ -d "$BINDIR" ]; then echo "  sudo mv \"$BINDIR\" \"$REJECTED\""; fi
        echo "  sudo mv \"$PREVDIR\" \"$BINDIR\""
    fi
    if [ -d "$PLISTS_PREV" ]; then
        local p
        for p in "$DPLIST" "$APLIST" "$LPLIST"; do
            if [ -f "$PLISTS_PREV/$(basename "$p")" ]; then echo "  sudo cp -p \"$PLISTS_PREV/$(basename "$p")\" \"$p\""; fi
        done
    fi
    echo "  sudo launchctl bootstrap system $DPLIST"
    echo "  sudo launchctl bootstrap gui/$OWNER_UID $APLIST      (only when $OWNER is signed in)"
    echo "  sudo $0 status"
}

# Stop what runs, put the previous build back, start it and verify it. Prints what state the Mac is in, last. Returns 0 when the
# previous build runs again (or there never was one), 1 when it does not.
restore_previous() {   # <why>
    local why=$1 ok=1 touched=0
    echo "farside-services: $why" >&2
    echo "farside-services: putting the previous build back ..." >&2
    boot_out_try "gui/$OWNER_UID/$ALABEL" || true
    boot_out_try "system/$DLABEL" || true
    [ "$SWAPPED" = 1 ] || [ "$PLISTS_TOUCHED" = 1 ] && touched=1
    if [ "$touched" = 1 ] && { is_loaded "system/$DLABEL" || is_loaded "gui/$OWNER_UID/$ALABEL"; }; then
        # Files this run replaced cannot be put back under a job that still runs from them.
        echo "farside-services: a job would not stop, so the files were not touched." >&2
        ok=0
    elif ! restore_files; then
        echo "farside-services: a file could not be put back." >&2
        ok=0
    fi
    if [ "$ok" = 1 ]; then
        if [ -f "$DPLIST" ] && [ -d "$BINDIR" ]; then
            is_loaded "system/$DLABEL" || bootstrap_try system "$DPLIST" || ok=0
            if [ "$ok" = 1 ] && [ -f "$APLIST" ] && owner_logged_in && ! is_loaded "gui/$OWNER_UID/$ALABEL"; then
                bootstrap_try "gui/$OWNER_UID" "$APLIST" || ok=0
            fi
            if [ "$ok" = 1 ] && ! verify_services; then echo "farside-services: the previous build does not verify: $VERIFY_WHY" >&2; ok=0; fi
            if [ "$ok" = 1 ]; then
                echo "farside-services: THE PREVIOUS BUILD RUNS AGAIN (the daemon runs and port $PORT answers). The build that was taken out, if any, is in $REJECTED." >&2
                echo "farside-services: next: read the log lines above or $DLOGDIR/console-host.log, fix the build, then run: sudo $0 install" >&2
                return 0
            fi
        else
            echo "farside-services: THERE WAS NO PREVIOUS BUILD: Farside is stopped and its plists are removed, as before this run. The build that was taken out is in $REJECTED." >&2
            echo "farside-services: next: read the log lines above or $DLOGDIR/console-host.log, fix the build, then run: sudo $0 install" >&2
            return 0
        fi
    fi
    {
        echo "farside-services: THE PREVIOUS BUILD IS NOT RUNNING and could not be put back automatically. Farside is down. As root, run these commands, in this order:"
        print_manual_commands
    } >&2
    return 1
}

cleanup_install() {
    [ -z "${INSTALL_SCRATCH:-}" ] || rm -rf -- "${INSTALL_SCRATCH:?}" 2>/dev/null || true
    [ -z "$STAGE_DIR" ] || rm -rf -- "${STAGE_DIR:?}" 2>/dev/null || true
    if [ -n "$CREATED_BINROOT" ]; then rmdir "$BINROOT" 2>/dev/null || true; fi   # only succeeds while it is empty (a refused install)
}

# One handler for every way out of install: after the first job was stopped, any failure restores the previous build.
install_exit() {
    local rc=$?
    trap - EXIT
    set +e
    if [ "$rc" -ne 0 ] && [ "$ARMED" = 1 ]; then
        ARMED=0
        restore_previous "${FAIL_REASON:-install stopped (exit $rc) after the services were stopped.}"
    fi
    cleanup_install
    exit "$rc"
}

loginwindow_pids() { "$PGREP" -f "farside-worker --seat login-window" 2>/dev/null | tr '\n' ' ' || true; }

install_services() {
    [ "$($IDCMD -u)" = 0 ] || [ -n "$ROOT" ] || die "install needs sudo"
    [ "$OWNER_SOURCE" = console ] && die "install needs the account it is for: run 'sudo $0 install' from that account, or set FARSIDE_OWNER (a root login shell is not enough); nothing was installed"
    check    # signatures, libraries and symbolic links of the build folder: a build that is not self-contained is refused
    check_existing_allow_list
    if [ ! -e "$USERSFILE" ]; then
        allow_list_name_ok || die "the account name '$OWNER' cannot go into the allow-list (letters, digits, _ . -, at most 31 characters); nothing was installed"
    fi
    is_loaded "gui/$OWNER_UID/$TEST_LABEL" && die "the hand-loaded test worker ($TEST_LABEL) is loaded; run 'farside-agent.sh unload' first (two workers would fight over the broker socket)"
    if [ -z "$ROOT" ] && command -v lsof >/dev/null 2>&1; then
        if lsof -nP -iTCP:"$PORT" -sTCP:LISTEN >/dev/null 2>&1 && ! is_loaded "system/$DLABEL"; then
            die "something already listens on port $PORT (a broker started by hand?); stop it first"
        fi
    fi
    refuse_if_client_connected install
    INSTALL_SCRATCH="$(mktemp -d)"
    trap install_exit EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM HUP
    # Everything that can refuse happens before anything is changed: render, stage the copy and verify it.
    render_to "$INSTALL_SCRATCH/d.plist" "$INSTALL_SCRATCH/a.plist" "$INSTALL_SCRATCH/l.plist"
    stage_binaries
    mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents" "$DLOGDIR" "$ALOGDIR"
    chmod 755 "$DLOGDIR"
    if [ -z "$ROOT" ]; then chown "$OWNER" "$ALOGDIR"; chmod 700 "$ALOGDIR"; fi
    # A job that is already loaded is booted out first, so the new binaries and plists take effect.
    boot_out "system/$DLABEL"
    # From here on a failure restores the previous build (install_exit): the old daemon is stopped.
    ARMED=1
    boot_out_try "gui/$OWNER_UID/$ALABEL" || die "the daemon system/$DLABEL was already stopped and is not running now; the agent would not stop and the binaries and plists are unchanged"
    # Past the point where a refusal leaves nothing behind: only now is the allow-list created (a first install).
    ensure_allow_list
    save_previous_plists
    swap_binaries
    promote_previous_plists
    PLISTS_TOUCHED=1
    inject plists
    install -m 644 "$INSTALL_SCRATCH/d.plist" "$DPLIST"
    install -m 644 "$INSTALL_SCRATCH/a.plist" "$APLIST"
    install -m 644 "$INSTALL_SCRATCH/l.plist" "$LPLIST"
    if [ -z "$ROOT" ]; then chown root:wheel "$DPLIST" "$APLIST" "$LPLIST"; fi
    bootstrap_try system "$DPLIST" || die "launchd would not load the daemon with the new build"
    # The agent loads into the owner's login session. Without one (nobody logged in) it loads by itself at the next login.
    if owner_logged_in; then
        bootstrap_try "gui/$OWNER_UID" "$APLIST" || die "launchd would not load the worker agent with the new build"
    else
        echo "install: $OWNER is not logged in; the worker loads at the next login"
    fi
    if ! verify_services; then
        FAIL_REASON="the new build was rejected: it did not start properly: $VERIFY_WHY."
        die "$FAIL_REASON"
    fi
    ARMED=0
    rm -rf -- "${REJECTED:?}"      # a build an earlier failure took out is not needed any more
    echo "install: verified: the daemon runs, port $PORT answers$(owner_logged_in && echo ", the worker agent runs")."
    echo "install: done. Binaries: $BINDIR_REAL (the previous copy: bin.prev; the way back: sudo $0 rollback). Logs: $DLOGDIR/console-host.log, $DLOGDIR/worker-loginwindow.log and $ALOGDIR/worker.log"
    echo "install: the login-window worker loads at the next login window (log out, or restart the Mac)."
    local pids
    pids=$(loginwindow_pids)
    if [ -n "$pids" ]; then echo "install: a login-window worker is running now (pid $pids) and keeps the old build until the next login window."; fi
    echo "FileVault: after a restart nothing of Farside runs until the disk is unlocked. From another computer run:"
    echo "  ssh $OWNER@<this Mac>     and give the account password; the Mac answers 'System successfully unlocked'."
    echo "  The broker starts about 3 s later. Accounts allowed at the login window: $USERSFILE"
}

# Puts the previous copy and its plists back (the build it replaces goes to bin.rejected), starts and verifies it.
rollback_services() {
    [ "$($IDCMD -u)" = 0 ] || [ -n "$ROOT" ] || die "rollback needs sudo"
    validate
    [ -d "$PREVDIR" ] && [ -f "$PREVDIR/farside-console-host" ] && [ -d "$PREVDIR/farside-worker.app" ] \
        || die "rollback: there is no previous copy to go back to ($PREVDIR is missing or incomplete); nothing was changed"
    refuse_if_client_connected rollback
    boot_out "system/$DLABEL"
    if ! boot_out_try "gui/$OWNER_UID/$ALABEL"; then
        bootstrap_try system "$DPLIST" || true
        die "rollback: the worker agent would not stop; the daemon was started again and nothing else was changed"
    fi
    SWAPPED=1; PRIOR_BIN=1
    if [ -n "$(find "$PLISTS_PREV" -maxdepth 1 -type f -name '*.plist' 2>/dev/null)" ]; then PLISTS_TOUCHED=1; fi
    if restore_previous "rollback: putting $PREVDIR back as the installed copy."; then
        echo "rollback: done."
    else
        exit 1
    fi
}

uninstall_services() {
    [ "$($IDCMD -u)" = 0 ] || [ -n "$ROOT" ] || die "uninstall needs sudo"
    validate
    refuse_if_client_connected uninstall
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
        rm -rf -- "${BINDIR:?}" "${PREVDIR:?}" "${REJECTED:?}" "${PLISTS_PREV:?}" "${PLISTS_NEXT:?}"      # our own folders; the allow-list and the logs stay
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
    echo "== binaries (bin = installed, bin.prev = the way back for rollback, bin.rejected = taken out by a failed install or a rollback)"
    ls -ld "$BINDIR" "$PREVDIR" "$REJECTED" "$USERSFILE" 2>&1 || true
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
    rollback) rollback_services ;;
    uninstall) uninstall_services ;;
    *) echo "usage: $0 render|check|check-libs|status|install|rollback|uninstall
  install/rollback/uninstall: sudo $0 install   (settings through env: sudo env FARSIDE_LOCK_ON_DISCONNECT=off $0 install)
  rollback: back to the previous copy (bin.prev); install and rollback verify the services and restore the previous build when they do not start
  install/rollback/uninstall refuse while a client is connected, unless FARSIDE_FORCE=1 (sudo env FARSIDE_FORCE=1 $0 install)
  three plists: console-host (daemon), worker (Aqua agent), worker.loginwindow (LoginWindow agent)" >&2; exit 2 ;;
esac
