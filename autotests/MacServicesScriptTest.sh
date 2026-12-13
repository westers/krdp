#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# farside-services.sh with a fake launchctl and a fake root folder: what it writes, what it refuses, what it asks launchd to do.
# Usage: MacServicesScriptTest.sh <farside-services.sh>
# shellcheck disable=SC2012,SC2016
set -euo pipefail
script=$1
scratch=$(mktemp -d)
trap 'chmod -R u+rwX -- "${scratch:?}" 2>/dev/null || true; rm -rf -- "${scratch:?}"' EXIT

# A self-contained build folder as the build makes it: the broker and the worker app with their libraries, a framework with
# the relative symbolic links macOS frameworks hold. The fake otool below tells what each file would load.
bin="$scratch/build/bin"
mkdir -p "$bin/farside-worker.app/Contents/MacOS" "$bin/farside-worker.app/Contents/Frameworks" "$bin/Frameworks/QtCore.framework/Versions/A" "$scratch/root" "$scratch/home"
: >"$bin/farside-console-host"
: >"$bin/farside-worker.app/Contents/MacOS/farside-worker"
: >"$bin/farside-worker.app/Contents/Frameworks/libx.dylib"
: >"$bin/Frameworks/libx.dylib"
: >"$bin/Frameworks/QtCore.framework/Versions/A/QtCore"
ln -s A "$bin/Frameworks/QtCore.framework/Versions/Current"
ln -s Versions/Current/QtCore "$bin/Frameworks/QtCore.framework/QtCore"
printf 'x' >"$scratch/server.crt"
printf 'x' >"$scratch/server.key"

# Fake launchctl. FAKE_STATE_DIR keeps what is "loaded": bootstrap of the daemon writes `running` (or `crashing` when the installed
# broker file holds BAD: a build that starts and dies), bootstrap of the agent writes `running` (or `waiting`), bootout removes them.
# `print` shows `state = ...` and a pid for a running job. The older knobs (FAKE_PRINT_RC, FAKE_STICKY, FAKE_AGENT_STUCK ...) stay.
cat >"$scratch/launchctl" <<'EOF'
#!/usr/bin/env bash
echo "$*" >>"$FAKE_LOG"
st="$FAKE_STATE_DIR"; broker="$FARSIDE_ROOT/Library/Application Support/Farside/bin/farside-console-host"
show() { s=$(cat "$1"); printf '%s = {\n\tstate = %s\n' "$2" "$s"; [ "$s" != running ] || printf '\tpid = 4242\n'; printf '}\n'; }
if [ "$1" = bootout ]; then
    if [ -n "${FAKE_BOOTOUT_MSG:-}" ]; then echo "$FAKE_BOOTOUT_MSG" >&2; exit 5; fi
    case "$2" in system/*) rm -f "$st/daemon" ;; gui/*/io.github.westers.farside.worker) rm -f "$st/agent" ;; esac
    exit 0
fi
if [ "$1" = bootstrap ] && [ -n "${FAKE_BOOTSTRAP_FAILS:-}" ]; then
    n=$(cat "$FAKE_BOOTSTRAP_FAILS"); if [ "$n" -gt 0 ]; then echo $((n - 1)) >"$FAKE_BOOTSTRAP_FAILS"; echo "Bootstrap failed: 5" >&2; exit 5; fi
fi
if [ "$1" = bootstrap ]; then
    case "$2" in
        system) if grep -q BAD "$broker" 2>/dev/null; then echo crashing >"$st/daemon"; else echo running >"$st/daemon"; fi ;;
        gui/*)  if [ -n "${FAKE_AGENT_DOWN:-}" ]; then echo waiting >"$st/agent"
                elif [ -n "${FAKE_AGENT_DOWN_ONCE:-}" ] && [ -f "$FAKE_AGENT_DOWN_ONCE" ]; then rm -f "$FAKE_AGENT_DOWN_ONCE"; echo waiting >"$st/agent"
                else echo running >"$st/agent"; fi ;;
    esac
    exit 0
fi
if [ "$1" = print ]; then
    case "$2" in
        gui/501) [ -z "${FAKE_NO_GUI:-}" ]; exit $? ;;
        gui/501/io.github.westers.farside.worker)
            [ -z "${FAKE_AGENT_STUCK:-}" ] || exit 0
            if [ -f "$st/agent" ]; then show "$st/agent" "$2"; exit 0; fi ;;
        system/io.github.westers.farside.console-host)
            if [ -n "${FAKE_STICKY:-}" ]; then n=$(cat "$FAKE_STICKY"); if [ "$n" -gt 0 ]; then echo $((n - 1)) >"$FAKE_STICKY"; exit 0; fi; fi
            if [ -f "$st/daemon" ]; then show "$st/daemon" "$2"; exit 0; fi ;;
    esac
    if [ "${FAKE_PRINT_RC:-1}" = 0 ]; then printf '%s = {\n\tstate = running\n\tpid = 4242\n}\n' "$2"; fi
    exit "${FAKE_PRINT_RC:-1}"
fi
exit 0
EOF
chmod +x "$scratch/launchctl"

# Fake otool: `-L <file>` and `-l <file>` print what $OTOOL_DATA/<basename>.refs / .rpaths holds (suffixes differ by more than
# case: the Mac volume is case-insensitive); a file without data is not a Mach-O.
mkdir -p "$scratch/otool-data"
cat >"$scratch/otool" <<'EOF'
#!/usr/bin/env bash
case "$1" in -L) k=refs ;; -l) k=rpaths ;; *) exit 1 ;; esac
f="$OTOOL_DATA/$(basename "$2").$k"
[ -f "$f" ] || exit 1
echo "$2:"
cat "$f"
EOF
chmod +x "$scratch/otool"
export OTOOL_DATA="$scratch/otool-data"
sys="	/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1.0.0)"
rp() { printf '          cmd LC_RPATH\n      cmdsize 32\n         path %s (offset 12)\n' "$1"; }
set_otool() {   # the default, self-contained answers
    printf '%s\n\t@rpath/libx.dylib (compatibility version 1.0.0)\n' "$sys" >"$OTOOL_DATA/farside-console-host.refs"
    rp '@executable_path/Frameworks' >"$OTOOL_DATA/farside-console-host.rpaths"
    cp "$OTOOL_DATA/farside-console-host.refs" "$OTOOL_DATA/farside-worker.refs"
    rp '@executable_path/../Frameworks' >"$OTOOL_DATA/farside-worker.rpaths"
    printf '\t@rpath/libx.dylib (compatibility version 1.0.0)\n%s\n' "$sys" >"$OTOOL_DATA/libx.dylib.refs"
    rp '@loader_path' >"$OTOOL_DATA/libx.dylib.rpaths"
    printf '\t@rpath/QtCore.framework/Versions/A/QtCore (compatibility version 6.0.0)\n%s\n' "$sys" >"$OTOOL_DATA/QtCore.refs"
    rp '@loader_path/../../..' >"$OTOOL_DATA/QtCore.rpaths"
}
set_otool

# Fake pgrep and codesign.
printf '#!/usr/bin/env bash\n[ -n "${FAKE_LW_PIDS:-}" ] && { echo "$FAKE_LW_PIDS"; exit 0; }\nexit 1\n' >"$scratch/pgrep"
cat >"$scratch/codesign" <<'EOF'
#!/usr/bin/env bash
echo "codesign $*" >>"$FAKE_LOG"
case "$1" in
    -dvv) echo "TeamIdentifier=${FAKE_TEAM:-not set}" >&2; exit 0 ;;
    -d) case "$*" in
            *--entitlements*)   # FAKE_ENT: the worker carries disable-library-validation (only on paths holding FAKE_ENT_ON, when that is set)
                if [ -n "${FAKE_ENT:-}" ]; then
                    case "${*: -1}" in *"${FAKE_ENT_ON:-}"*) echo '<dict><key>com.apple.security.cs.disable-library-validation</key><true/></dict>' ;; esac
                fi
                exit 0 ;;
        esac
        echo "# designated => identifier \"io.github.westers.farside.worker\" and certificate leaf = H\"${FAKE_DR:-aa}\""; exit 0 ;;
    --verify) if [ -n "${FAKE_BAD_SIGNATURE:-}" ]; then case "${*: -1}" in *"$FAKE_BAD_SIGNATURE"*) echo "invalid signature" >&2; exit 1 ;; esac; fi; exit 0 ;;
esac
exit 0
EOF
chmod +x "$scratch/pgrep" "$scratch/codesign"

# Fake lsof (FAKE_ESTABLISHED connections), fake port check (the port answers while the daemon runs), fake id and stat.
printf '#!/usr/bin/env bash\necho "COMMAND PID USER FD TYPE NODE NAME"\nn=${FAKE_ESTABLISHED:-0}; i=0; while [ "$i" -lt "$n" ]; do echo "farside-c 1 root 9u IPv4 0t0 TCP 127.0.0.1:3391->127.0.0.1:5$i (ESTABLISHED)"; i=$((i + 1)); done\n' >"$scratch/lsof"
printf '#!/usr/bin/env bash\n[ -z "${FAKE_PORT_DOWN:-}" ] || exit 1\nif [ -n "${FAKE_PORT_DOWN_ONCE:-}" ] && [ -f "$FAKE_PORT_DOWN_ONCE" ]; then rm -f "$FAKE_PORT_DOWN_ONCE"; exit 1; fi\n[ "$(cat "$FAKE_STATE_DIR/daemon" 2>/dev/null)" = running ]\n' >"$scratch/portcheck"
printf '#!/usr/bin/env bash\ncase "$1" in -un) echo "${FAKE_ID_NAME:-tester}" ;; -u) if [ -n "${2:-}" ]; then echo 501; else echo "${FAKE_ID_UID:-1000}"; fi ;; *) exit 1 ;; esac\n' >"$scratch/id"
printf '#!/usr/bin/env bash\necho "${FAKE_CONSOLE_USER:-}"\n' >"$scratch/stat"
chmod +x "$scratch/lsof" "$scratch/portcheck" "$scratch/id" "$scratch/stat"
mkdir -p "$scratch/state"

export FARSIDE_ROOT="$scratch/root" FARSIDE_LAUNCHCTL="$scratch/launchctl" FAKE_LOG="$scratch/launchctl.log"
export FARSIDE_OTOOL="$scratch/otool" FARSIDE_CODESIGN="$scratch/codesign" FARSIDE_PGREP="$scratch/pgrep"
export FARSIDE_ALLOW_UNSIGNED=1 FARSIDE_BOOTOUT_TRIES=4 FARSIDE_RETRY_SLEEP=0 FARSIDE_VERIFY_WAIT=1
export FARSIDE_LSOF="$scratch/lsof" FARSIDE_PORT_CHECK="$scratch/portcheck" FARSIDE_ID="$scratch/id" FARSIDE_STAT="$scratch/stat" FAKE_STATE_DIR="$scratch/state"
export FARSIDE_BUILD="$bin" FARSIDE_CERT="$scratch/server.crt" FARSIDE_KEY="$scratch/server.key"
export FARSIDE_OWNER=tester FARSIDE_OWNER_HOME="$scratch/home" FARSIDE_OWNER_UID=501
unset FARSIDE_LOCK_ON_DISCONNECT FARSIDE_ADDRESS

fail() { echo "FAIL: $*" >&2; exit 1; }
daemon="$scratch/root/Library/LaunchDaemons/io.github.westers.farside.console-host.plist"
agent="$scratch/root/Library/LaunchAgents/io.github.westers.farside.worker.plist"
lwagent="$scratch/root/Library/LaunchAgents/io.github.westers.farside.worker.loginwindow.plist"
real="/Library/Application Support/Farside/bin"
rootbin="$scratch/root/Library/Application Support/Farside/bin"
users="$scratch/root/Library/Application Support/Farside/login-window-users"
has() { grep -qF -- "$2" "$1" || fail "$1 lacks: $2"; }
lacks() { if grep -qF -- "$2" "$1"; then fail "$1 has: $2"; fi; }

# 1. render writes the three plists, under the prefix, with the defaults of Decisions D5 and D6 and lock on. They name the
# root-owned copy, never the build folder.
"$script" render >/dev/null
has "$daemon" "<string>$real/farside-console-host</string>"
has "$daemon" "<string>$real/farside-worker.app</string>"
has "$agent" "<string>$real/farside-worker.app/Contents/MacOS/farside-worker</string>"
has "$daemon" "<string>0.0.0.0</string>"
has "$daemon" "<string>$scratch/server.crt</string>"
has "$agent" "<string>--lock-on-disconnect</string>"
has "$agent" "<string>on</string>"
has "$agent" "<string>$scratch/home/Library/Logs/Farside/worker.log</string>"
lacks "$daemon" "@"
lacks "$agent" "@"
has "$daemon" "<key>Core</key><integer>0</integer>"
has "$daemon" "QT_MESSAGE_PATTERN"
has "$daemon" "<key>HOME</key><string>/var/root</string>"
has "$daemon" "<key>USER</key><string>root</string>"
has "$daemon" "<key>LOGNAME</key><string>root</string>"
has "$daemon" "<key>SHELL</key><string>/bin/sh</string>"
has "$agent" "QT_MESSAGE_PATTERN"

# 1b. the login-window agent: LoginWindow session, root's own folder, its own log, no lock switch, no source flag; JIT off everywhere;
# restarted only after a crash or a failure, never after the normal exit 0.
has "$lwagent" "<string>LoginWindow</string>"
has "$lwagent" "<string>--seat</string>"
has "$lwagent" "<string>login-window</string>"
has "$lwagent" "<string>$real/farside-worker.app/Contents/MacOS/farside-worker</string>"
has "$lwagent" "<string>/var/log/farside/worker-loginwindow.log</string>"
has "$lwagent" "<key>HOME</key><string>/var/root</string>"
has "$lwagent" "<key>KeepAlive</key><dict><key>SuccessfulExit</key><false/></dict>"
has "$lwagent" "<key>ThrottleInterval</key><integer>10</integer>"
lacks "$lwagent" "--source"
lacks "$lwagent" "--lock-on-disconnect"
lacks "$lwagent" "@"
for plist in "$daemon" "$agent" "$lwagent"; do
    has "$plist" "<key>QT_ENABLE_REGEXP_JIT</key><string>0</string>"
    lacks "$plist" "$bin"            # nothing runs from the build folder
done
# 1b2. the two root jobs carry the library-path pins in their environment too: code in main() runs after the static initialisers of the
# libraries, the plist does not (review B2 M12, S5/S6). Every group of the table in docs/macos-login-window.md that can be neutralised by a variable is here.
for plist in "$daemon" "$lwagent"; do
    for pin in "OPENSSL_CONF:/dev/null" "OPENSSL_MODULES:/var/empty" "OPENSSL_ENGINES:/var/empty" "SSL_CERT_FILE:/dev/null" "SSL_CERT_DIR:/var/empty" \
               "XDG_DATA_DIRS:/var/empty" "DBUS_SYSTEM_BUS_ADDRESS:unix:path=/var/empty/farside-no-bus" "DBUS_SESSION_BUS_ADDRESS:unix:path=/var/empty/farside-no-bus"; do
        has "$plist" "<key>${pin%%:*}</key><string>${pin#*:}</string>"
    done
done

# 1c. a Mac without plutil is an error, not a silent pass (a fake uname makes this host look like a Mac).
mkdir -p "$scratch/fakebin"
printf '#!/bin/sh\necho Darwin\n' >"$scratch/fakebin/uname"; chmod +x "$scratch/fakebin/uname"
out=$(PATH="$scratch/fakebin:$PATH" FARSIDE_PLUTIL="$scratch/no-such-plutil" "$script" render 2>&1) && fail "render passed without plutil on a Mac"
case "$out" in *"plutil not found"*) ;; *) fail "no plutil message: $out" ;; esac

# 2. the lock switch and the address are values, and a bad value is refused before anything is written.
rm -f -- "$daemon" "$agent" "$lwagent"
FARSIDE_LOCK_ON_DISCONNECT=off FARSIDE_ADDRESS=192.168.48.20 "$script" render >/dev/null
has "$agent" "<string>off</string>"
has "$daemon" "<string>192.168.48.20</string>"
rm -f -- "$daemon" "$agent" "$lwagent"
if FARSIDE_LOCK_ON_DISCONNECT=maybe "$script" render >/dev/null 2>&1; then fail "a bad lock value was accepted"; fi
if FARSIDE_ADDRESS='1.2.3.4</string>' "$script" render >/dev/null 2>&1; then fail "a markup address was accepted"; fi
[ ! -e "$daemon" ] || fail "a refused render wrote a file"
# the unsigned test hook is for a scratch root only: with no FARSIDE_ROOT it is refused before anything else.
out=$(FARSIDE_ROOT='' "$script" check 2>&1) && fail "FARSIDE_ALLOW_UNSIGNED was honoured without a scratch root"
case "$out" in *"only together with FARSIDE_ROOT"*) ;; *) fail "no hook message: $out" ;; esac

# 3. install refuses while the hand-loaded test worker is loaded, and writes nothing.
: >"$FAKE_LOG"
out=$(FAKE_PRINT_RC=0 "$script" install 2>&1) && fail "install ran with the test worker loaded"
case "$out" in *"hand-loaded test worker"*) ;; *) fail "the refusal does not say why: $out" ;; esac
[ ! -e "$daemon" ] && [ ! -e "$agent" ] && [ ! -e "$lwagent" ] || fail "a refused install wrote a file"
[ ! -e "$scratch/root/Library/Application Support" ] || fail "a refused install created the binary folder"
if grep -qE '^(bootstrap|bootout) ' "$FAKE_LOG"; then fail "a refused install changed launchd: $(cat "$FAKE_LOG")"; fi

# 4. install writes the three plists as 644 and asks launchd to load the daemon and the Aqua agent in the right domains.
: >"$FAKE_LOG"
"$script" install >/dev/null
[ "$(ls -l "$daemon" | cut -c1-10)" = "-rw-r--r--" ] || fail "daemon plist mode"
[ "$(ls -l "$agent" | cut -c1-10)" = "-rw-r--r--" ] || fail "agent plist mode"
[ "$(ls -l "$lwagent" | cut -c1-10)" = "-rw-r--r--" ] || fail "login-window plist mode"
grep -q "^bootstrap system $daemon\$" "$FAKE_LOG" || fail "no bootstrap of the daemon: $(cat "$FAKE_LOG")"
grep -q "^bootstrap gui/501 $agent\$" "$FAKE_LOG" || fail "no bootstrap of the agent: $(cat "$FAKE_LOG")"
# order: daemon bootout, agent bootout, then daemon bootstrap, then agent bootstrap
order=$(grep -nE '^(bootout|bootstrap) ' "$FAKE_LOG" | cut -d: -f2- | tr '\n' '|')
want="bootout system/io.github.westers.farside.console-host|bootout gui/501/io.github.westers.farside.worker|bootstrap system $daemon|bootstrap gui/501 $agent|"
[ "$order" = "$want" ] || fail "launchctl order: $order"
[ -d "$scratch/home/Library/Logs/Farside" ] || fail "no agent log folder"
[ -d "$scratch/root/var/log/farside" ] || fail "no daemon log folder"
# the login-window agent loads at the next login window, never now, and loginwindow/... is no launchctl target at all.
if grep -q "worker.loginwindow" "$FAKE_LOG"; then fail "launchd was asked about the login-window agent: $(cat "$FAKE_LOG")"; fi

# 4b. install copies the verified build to the root folder, keeps relative symbolic links, creates the allow-list once.
[ -x "$rootbin/farside-console-host" ] || fail "no broker copy"
[ -f "$rootbin/farside-worker.app/Contents/MacOS/farside-worker" ] || fail "no worker copy"
[ -f "$rootbin/Frameworks/libx.dylib" ] || fail "the libraries were not copied"
[ -L "$rootbin/Frameworks/QtCore.framework/Versions/Current" ] || fail "a relative framework link was not kept as a link"
[ "$(readlink "$rootbin/Frameworks/QtCore.framework/Versions/Current")" = A ] || fail "the framework link changed"
if [ -n "$(find "$rootbin" ! -type l \( -perm -020 -o -perm -002 \))" ]; then fail "the copy is writable by group or others"; fi
[ "$(ls -ld "$scratch/root/Library/Application Support/Farside" | cut -c1-10)" = "drwxr-xr-x" ] || fail "the Farside folder mode"
[ ! -e "$scratch/root/Library/Application Support/Farside/bin.new" ] || fail "the staging folder was left"
has "$users" "tester"
[ "$(ls -l "$users" | cut -c1-10)" = "-rw-r--r--" ] || fail "allow-list mode"
printf 'tester\nanna\n' >"$users"
out=$("$script" install 2>&1)
has "$users" "anna"                  # a second install never rewrites the list
[ -d "$scratch/root/Library/Application Support/Farside/bin.prev" ] || fail "the previous copy was not kept"
[ -f "$lwagent" ] || fail "the login-window plist was not written"
case "$out" in *"ssh tester@"*"System successfully unlocked"*) ;; *) fail "install does not print the FileVault steps: $out" ;; esac
case "$out" in *"next login window"*) ;; *) fail "install does not say when the login-window worker loads: $out" ;; esac
# a running login-window worker is named: it keeps the old build until the next login window.
out=$(FAKE_LW_PIDS=4242 "$script" install 2>&1)
case "$out" in *"4242"*"old build"*) ;; *) fail "install did not mention the running login-window worker: $out" ;; esac
# a bad account name never reaches the allow-list: refused with nothing changed.
rm -- "$users"
out=$(FARSIDE_OWNER='bad name!' "$script" install 2>&1) && fail "install accepted a bad account name"
case "$out" in *"allow-list"*) ;; *) fail "no allow-list message: $out" ;; esac
[ ! -e "$users" ] || fail "a refused install wrote the allow-list"
"$script" install >/dev/null
has "$users" "tester"

# 5. install twice is fine (it boots the old job out first).
: >"$FAKE_LOG"
"$script" install >/dev/null
grep -q "^bootout system/io.github.westers.farside.console-host\$" "$FAKE_LOG" || fail "second install did not boot the daemon out first"

# 5b. a bootstrap that fails with error 5 is retried, and the retry gives a loaded result; a stuck label is waited out.
echo 2 >"$scratch/fails"; echo 2 >"$scratch/sticky"; : >"$FAKE_LOG"
FAKE_BOOTSTRAP_FAILS="$scratch/fails" FAKE_STICKY="$scratch/sticky" "$script" install >/dev/null 2>&1 || fail "install did not survive a transient bootstrap failure"
[ "$(grep -c '^bootstrap system' "$FAKE_LOG")" = 3 ] || fail "daemon bootstrap was not retried: $(cat "$FAKE_LOG")"
# a bootstrap that keeps failing says what is installed, what is loaded and how to recover, and exits non-zero.
echo 99 >"$scratch/fails"
out=$(FAKE_BOOTSTRAP_FAILS="$scratch/fails" "$script" install 2>&1) && fail "install reported success while bootstrap failed"
case "$out" in *"As root, run these commands"*"launchctl bootstrap system"*) ;; *) fail "no recovery message: $out" ;; esac
case "$(printf '%s\n' "$out" | tail -n 1)" in *"farside-services.sh status") ;; *) fail "the last line is not the next step: $out" ;; esac
# the owner not being logged in: the agent is written but not bootstrapped, and it says so.
: >"$FAKE_LOG"
out=$(FAKE_NO_GUI=1 "$script" install 2>&1) || fail "install failed with the owner logged out"
if grep -q '^bootstrap gui' "$FAKE_LOG"; then fail "bootstrapped the agent with no login session"; fi
case "$out" in *"not logged in"*) ;; *) fail "no not-logged-in note: $out" ;; esac
[ -e "$agent" ] || fail "the agent plist was not written"

# 5c. refusals: root owner, a relative path, a bad address; the recovery lever is documented as a sudo env form.
out=$(FARSIDE_OWNER=root FARSIDE_OWNER_UID=0 "$script" install 2>&1) && fail "install accepted a root owner"
case "$out" in *root*) ;; *) fail "root refusal silent: $out" ;; esac
if FARSIDE_BUILD=relative/bin "$script" check >/dev/null 2>&1; then fail "a relative build path was accepted"; fi
for a in 999.1.1.1 1.2.3 1.2.3.4. 1.2.3.4.5 256.0.0.1 a.b.c.d; do
    if FARSIDE_ADDRESS=$a "$script" render >/dev/null 2>&1; then fail "address '$a' was accepted"; fi
done
FARSIDE_ADDRESS=255.0.10.1 "$script" render >/dev/null || fail "a good address was refused"
usage=$("$script" 2>&1 || true)
case "$usage" in *"sudo env FARSIDE_LOCK_ON_DISCONNECT=off"*) ;; *) fail "usage does not show the sudo env form" ;; esac
env FARSIDE_LOCK_ON_DISCONNECT=off "$script" render >/dev/null 2>&1 || fail "env form failed"
has "$agent" "<string>off</string>"

# 5d. sed-special characters in paths come out as the same path in the plist (the certificate paths are the ones that
# still come from outside; the binaries are always the root copy).
odd="$scratch/we&ird|dir"
mkdir -p "$odd"; printf 'x' >"$odd/server.crt"; printf 'x' >"$odd/server.key"
FARSIDE_CERT="$odd/server.crt" FARSIDE_KEY="$odd/server.key" "$script" render >/dev/null || fail "render with special characters failed"
has "$daemon" "<string>$scratch/we&amp;ird|dir/server.crt</string>"
has "$daemon" "<string>$real/farside-console-host</string>"
"$script" render >/dev/null

# 5e. status survives an unreadable log.
mkdir -p "$scratch/root/var/log/farside"; echo secret >"$scratch/root/var/log/farside/console-host.log"; chmod 000 "$scratch/root/var/log/farside/console-host.log"
mkdir -p "$scratch/home/Library/Logs/Farside"; echo mine >"$scratch/home/Library/Logs/Farside/worker.log"
out=$("$script" status 2>&1) || fail "status aborted on an unreadable log"
case "$out" in *mine*) ;; *) fail "status skipped the worker log after the unreadable one" ;; esac
chmod 644 "$scratch/root/var/log/farside/console-host.log"
"$script" install >/dev/null

# 6. check refuses a missing worker bundle or certificate.
mv "$bin/farside-worker.app" "$scratch/aside"
if "$script" check >/dev/null 2>&1; then fail "check passed without the worker"; fi
mv "$scratch/aside" "$bin/farside-worker.app"
if FARSIDE_CERT="$scratch/none.crt" "$script" check >/dev/null 2>&1; then fail "check passed without the certificate"; fi
"$script" check >/dev/null || fail "check failed with everything in place"
"$script" check-libs >/dev/null || fail "check-libs failed on a self-contained build"

# 6b. a symbolic link that is not relative and inside its bundle is refused, by check and by install, with nothing changed.
state() { (cd "$scratch/root" && find . -type f -exec cksum {} + | sort; find . -type l | sort) | cksum; }
launchd_calls() { grep -cE '^(bootstrap|bootout) ' "$FAKE_LOG" || true; }
refuse_install() {   # <what> : install must fail with the text and change neither the files nor launchd
    local what=$1 before after calls0
    before=$(state); : >"$FAKE_LOG"
    out=$("$script" install 2>&1) && fail "install accepted $what"
    [ -n "$out" ] || fail "install refused $what silently"
    after=$(state)
    [ "$before" = "$after" ] || fail "a refused install changed the installed files ($what)"
    calls0=$(launchd_calls)
    [ "$calls0" = 0 ] || fail "a refused install changed launchd ($what): $(cat "$FAKE_LOG")"
    [ ! -e "$scratch/root/Library/Application Support/Farside/bin.new" ] || fail "a refused install left the staging folder ($what)"
}
ln -s /etc/hosts "$bin/farside-worker.app/Contents/MacOS/link"
out=$("$script" check 2>&1) && fail "check accepted an absolute symbolic link"
case "$out" in *"ERROR"*"symbolic link"*) ;; *) fail "absolute link not named: $out" ;; esac
refuse_install "an absolute symbolic link"
case "$out" in *"symbolic link"*) ;; *) fail "symlink refusal silent: $out" ;; esac
rm -- "$bin/farside-worker.app/Contents/MacOS/link"
mkdir -p "$scratch/elsewhere"; : >"$scratch/elsewhere/x"
ln -s ../../../elsewhere/x "$bin/Frameworks/escape"
out=$("$script" check 2>&1) && fail "check accepted a relative link that leaves the bundle"
case "$out" in *"leaves its bundle"*) ;; *) fail "escaping link not named: $out" ;; esac
refuse_install "a relative symbolic link that leaves the bundle"
rm -- "$bin/Frameworks/escape"
ln -s nowhere "$bin/Frameworks/dangling"
out=$("$script" check 2>&1) && fail "check accepted a dangling link"
case "$out" in *"dangling"*) ;; *) fail "dangling link not named: $out" ;; esac
rm -- "$bin/Frameworks/dangling"
"$script" check >/dev/null || fail "check failed after the links were removed"

# 6c. a library a root process would load from a folder that is not root's is an ERROR and the exit code is not zero; install
# refuses and changes nothing.
mkdir -p "$scratch/libs"; : >"$scratch/libs/libwild.dylib"
printf '%s\n\t%s/libs/libwild.dylib (compatibility version 1.0.0)\n' "$sys" "$scratch" >"$OTOOL_DATA/farside-worker.refs"
out=$("$script" check 2>&1) && fail "check passed with a library outside the bundle"
case "$out" in *"ERROR"*"libwild.dylib"*) ;; *) fail "no library ERROR: $out" ;; esac
case "$out" in *"/usr/lib/libSystem"*) fail "a system library was reported: $out" ;; esac
out=$("$script" check-libs 2>&1) && fail "check-libs passed with a library outside the bundle"
refuse_install "a library outside the bundle"
case "$out" in *"libwild.dylib"*"Nothing was installed"*|*"Nothing was installed"*) ;; *) fail "install did not say nothing was installed: $out" ;; esac
set_otool
# a reference that no folder of the bundle holds, an absolute rpath outside the bundle, and the executable's own folder as a
# library folder are errors too.
printf '%s\n\t@rpath/libmissing.dylib (compatibility version 1.0.0)\n' "$sys" >"$OTOOL_DATA/farside-console-host.refs"
out=$("$script" check 2>&1) && fail "check passed with a missing library"
case "$out" in *"libmissing.dylib"*"not found inside the bundle"*) ;; *) fail "missing library not named: $out" ;; esac
set_otool
rp "$scratch/libs" >"$OTOOL_DATA/libx.dylib.rpaths"
out=$("$script" check 2>&1) && fail "check passed with an absolute rpath outside the bundle"
case "$out" in *"ERROR"*"rpath"*"$scratch/libs"*) ;; *) fail "rpath not named: $out" ;; esac
set_otool
printf '%s\n\t@executable_path/../outside.dylib (compatibility version 1.0.0)\n' "$sys" >"$OTOOL_DATA/farside-worker.refs"
: >"$scratch/build/outside.dylib"
out=$("$script" check 2>&1) && fail "check passed with a library next to the build folder"
case "$out" in *"outside.dylib"*) ;; *) fail "outside library not named: $out" ;; esac
set_otool
"$script" check >/dev/null || fail "check failed after the otool answers were restored"

# 6d. signatures: without the unsigned test hook the build must verify (broker, worker app --deep, every library and
# framework), and the copy must carry the same designated requirement as the build.
unset FARSIDE_ALLOW_UNSIGNED
"$script" check >/dev/null || fail "check failed with a fake codesign that verifies everything"
: >"$FAKE_LOG"; out=$("$script" install 2>&1) || fail "a signed install failed: $out"
grep -q "codesign --verify --deep --strict .*farside-worker.app" "$FAKE_LOG" || fail "the worker app was not verified --deep --strict: $(cat "$FAKE_LOG")"
grep -q "codesign --verify --strict .*farside-console-host" "$FAKE_LOG" || fail "the broker was not verified"
grep -q "codesign --verify --deep --strict .*Frameworks/QtCore.framework" "$FAKE_LOG" || fail "the frameworks were not verified"
grep -q "codesign --verify --deep --strict .*Frameworks/libx.dylib" "$FAKE_LOG" || fail "the libraries were not verified"
grep -q "codesign --verify --deep --strict $scratch/root/Library/Application Support/Farside/bin.new/farside-worker.app" "$FAKE_LOG" || fail "the copy was not verified"
out=$(FAKE_BAD_SIGNATURE=libx.dylib "$script" check 2>&1) && fail "check passed with an invalidly signed library"
case "$out" in *"libx.dylib"*"not validly signed"*) ;; *) fail "bad library signature not named: $out" ;; esac
refuse_install_signed() { local before; before=$(state); out=$("$@" 2>&1) && fail "install passed: $*"; [ "$before" = "$(state)" ] || fail "a refused signed install changed files"; }
FAKE_BAD_SIGNATURE=farside-console-host refuse_install_signed "$script" install
FARSIDE_CODESIGN="$scratch/no-such-codesign" refuse_install_signed "$script" install   # unsigned (no codesign result at all) is refused
# a copy with another designated requirement than the build is refused (a fake codesign that answers differently per path).
cat >"$scratch/codesign-dr" <<'EOS'
#!/usr/bin/env bash
case "$1" in -d) case "${*: -1}" in *bin.new*) echo "# designated => cdhash H\"bb\"" ;; *) echo "# designated => cdhash H\"aa\"" ;; esac; exit 0 ;; esac
exit 0
EOS
chmod +x "$scratch/codesign-dr"
FARSIDE_CODESIGN="$scratch/codesign-dr" refuse_install_signed "$script" install
case "$out" in *"designated requirement"*) ;; *) fail "no designated-requirement message: $out" ;; esac
export FARSIDE_ALLOW_UNSIGNED=1

# 6e. the verified copy goes in place with a move that can fail: the previous copy is restored, and the message says what was and was
# not changed. A daemon that was stopped when the agent would not stop is named as such, not "nothing was written".
printf '#!/bin/sh\nexit 1\n' >"$scratch/mv-fail"; chmod +x "$scratch/mv-fail"
binstate() { (cd "$rootbin" && find . -type f -exec cksum {} + | sort; find . -type l | sort) | cksum; }   # the installed copy (bin.prev may be replaced)
before=$(binstate)
out=$(FARSIDE_MV="$scratch/mv-fail" "$script" install 2>&1) && fail "install passed with a failing move"
case "$out" in *"previous copy was restored"*"stopped"*) ;; *) fail "no restore message: $out" ;; esac
[ -x "$rootbin/farside-console-host" ] || fail "the previous copy was not restored"
[ ! -e "$scratch/root/Library/Application Support/Farside/bin.new" ] || fail "the staging folder was left after a failed move"
[ "$before" = "$(binstate)" ] || fail "a failed move changed the installed files"
before=$(state)
out=$(FAKE_AGENT_STUCK=1 FARSIDE_BOOTOUT_TRIES=1 "$script" install 2>&1) && fail "install passed with an agent that would not stop"
case "$out" in *"already stopped"*) ;; *) fail "the stopped daemon was not named: $out" ;; esac
case "$out" in *"nothing was written"*) fail "a false 'nothing was written': $out" ;; esac
[ "$before" = "$(state)" ] || fail "a refused swap changed the installed files"

# 6e2. the first job that will not stop: no file was changed and no job was stopped, said exactly (no vague "nothing was written").
before=$(state)
echo 99 >"$scratch/sticky-forever"
out=$(FAKE_STICKY="$scratch/sticky-forever" FARSIDE_BOOTOUT_TRIES=1 "$script" install 2>&1) && fail "install passed with a daemon that would not stop"
case "$out" in *"no file was changed and no job was stopped by this run"*) ;; *) fail "first-job message is not exact: $out" ;; esac
case "$out" in *"nothing was changed"*|*"nothing was written"*) fail "vague claim in the first-job refusal: $out" ;; esac
[ "$before" = "$(state)" ] || fail "a refusal at the first job changed files"
# A first install (no allow-list yet) that is refused at the first job does not create the allow-list either.
mv "$users" "$users.aside" || fail "cannot set the allow-list aside"
out=$(FAKE_STICKY="$scratch/sticky-forever" FARSIDE_BOOTOUT_TRIES=1 "$script" install 2>&1) && fail "first install passed with a daemon that would not stop"
[ ! -e "$users" ] || fail "a first install refused at the first job created the allow-list"
mv "$users.aside" "$users" || fail "cannot put the allow-list back"

# 6f. an existing allow-list is checked before use: a symbolic link (also a dangling one), a directory or a file that group or others can
# write is refused with the reason, and nothing is written through it.
mv "$users" "$scratch/users.keep"
ln -s "$scratch/users.keep" "$users"
refuse_install "a symbolic link as allow-list"
case "$out" in *"symbolic link"*) ;; *) fail "link allow-list not named: $out" ;; esac
rm -- "$users"; ln -s "$scratch/nowhere" "$users"
refuse_install "a dangling symbolic link as allow-list"
case "$out" in *"symbolic link"*) ;; *) fail "dangling allow-list not named: $out" ;; esac
[ ! -e "$scratch/nowhere" ] || fail "install wrote through a dangling allow-list link"
rm -- "$users"; mkdir "$users"
refuse_install "a directory as allow-list"
case "$out" in *"not a regular file"*) ;; *) fail "directory allow-list not named: $out" ;; esac
rmdir "$users"; cp "$scratch/users.keep" "$users"; chmod 666 "$users"
refuse_install "an allow-list that others can write"
case "$out" in *"written by group or others"*) ;; *) fail "writable allow-list not named: $out" ;; esac
chmod 644 "$users"; rm -- "$scratch/users.keep"
"$script" install >/dev/null || fail "install failed with a good allow-list again"

# 6g. a refused install creates nothing: on a fresh root a refusal after staging (another designated requirement) leaves no Farside folder.
root2="$scratch/root2"; mkdir -p "$root2"
unset FARSIDE_ALLOW_UNSIGNED
out=$(FARSIDE_ROOT="$root2" FARSIDE_CODESIGN="$scratch/codesign-dr" "$script" install 2>&1) && fail "install passed with another designated requirement"
case "$out" in *"designated requirement"*) ;; *) fail "no designated-requirement refusal: $out" ;; esac
export FARSIDE_ALLOW_UNSIGNED=1
# (the scratch root has no Library folders of its own, so the parents the staging made are not counted: the Farside folder, the plists and the logs are)
[ -z "$(find "$root2" -mindepth 1 \( -name Farside -o -name 'LaunchDaemons' -o -name 'LaunchAgents' -o -name farside -o -name '*.plist' -o -name 'bin.new' \) -print -quit)" ] || fail "a refused install left files behind: $(find "$root2" | head)"

# 7. uninstall boots both out, removes the three plists and both copies, keeps the allow-list and the logs.
: >"$FAKE_LOG"
"$script" uninstall >/dev/null
for f in "$daemon" "$agent" "$lwagent"; do [ ! -e "$f" ] || fail "uninstall left $f"; done
[ ! -e "$rootbin" ] && [ ! -e "$scratch/root/Library/Application Support/Farside/bin.prev" ] || fail "uninstall left a copy"
[ -f "$users" ] || fail "uninstall removed the allow-list"
grep -q "^bootout system/io.github.westers.farside.console-host\$" "$FAKE_LOG" || fail "no bootout of the daemon"
grep -q "^bootout gui/501/io.github.westers.farside.worker\$" "$FAKE_LOG" || fail "no bootout of the agent"
if grep -q "worker.loginwindow" "$FAKE_LOG"; then fail "uninstall asked launchd about the login-window agent (no valid target): $(cat "$FAKE_LOG")"; fi
[ -d "$scratch/root/var/log/farside" ] || fail "uninstall removed the logs"
"$script" uninstall >/dev/null || fail "a second uninstall failed"

# 7b. uninstall says so when a job is still loaded (and keeps the binaries), shows the error launchctl gave, and names a
# running login-window worker with the command that stops it.
"$script" install >/dev/null
out=$(FAKE_PRINT_RC=0 FARSIDE_BOOTOUT_TRIES=1 FAKE_BOOTOUT_MSG="Boot-out failed: 5: Input/output error" "$script" uninstall 2>&1) && fail "uninstall reported success while a job is still loaded"
case "$out" in *"STILL LOADED"*) ;; *) fail "no STILL LOADED note: $out" ;; esac
case "$out" in *"Input/output error"*) ;; *) fail "the bootout error was swallowed: $out" ;; esac
for f in "$daemon" "$agent" "$lwagent"; do [ ! -e "$f" ] || fail "uninstall left a plist at boot: $f"; done
[ -d "$rootbin" ] || fail "uninstall removed the binaries of a job that is still loaded"
out=$(FAKE_LW_PIDS="4242 4243" "$script" uninstall 2>&1) || fail "uninstall failed with a login-window worker running: $out"
case "$out" in *"sudo kill 4242 4243"*"next login window"*) ;; *) fail "no stop command for the login-window worker: $out" ;; esac
case "$out" in *"binaries are being removed"*) ;; *) fail "uninstall did not say the worker's binaries are being removed: $out" ;; esac
# when a job is still loaded the binaries are kept, and the text says so instead of "being removed".
"$script" install >/dev/null
out=$(FAKE_LW_PIDS=4242 FAKE_PRINT_RC=0 FARSIDE_BOOTOUT_TRIES=1 "$script" uninstall 2>&1) && fail "uninstall passed with jobs still loaded"
case "$out" in *"binaries are kept"*) ;; *) fail "kept binaries not stated: $out" ;; esac
case "$out" in *"binaries are being removed"*) fail "claimed the binaries are removed while kept: $out" ;; esac
[ -d "$rootbin" ] || fail "the binaries were removed"
"$script" uninstall >/dev/null
[ ! -e "$rootbin" ] || fail "the second uninstall left the binaries"

# 8. status never changes anything.
: >"$FAKE_LOG"
"$script" status >/dev/null || true
if grep -qE '^(bootstrap|bootout|kickstart|kill) ' "$FAKE_LOG"; then fail "status changed launchd state"; fi

# ===== final fix wave, part 2 =====================================================================================================
reset_all() {   # a clean scratch install state: nothing installed, nothing loaded
    "$script" uninstall >/dev/null 2>&1 || true
    rm -f -- "${scratch:?}/state/"* "${scratch:?}/once" 2>/dev/null || true
    rm -rf -- "${scratch:?}/root/Library/Application Support/Farside/bin.rejected"
}
setbuild() { printf '%s' "$1" >"$bin/farside-console-host"; }
broker_is() { [ "$(cat "$rootbin/farside-console-host" 2>/dev/null)" = "$1" ] || fail "the installed broker is not $1 ($2)"; }
daemon_is() { [ "$(cat "$scratch/state/daemon" 2>/dev/null)" = "$1" ] || fail "the daemon state is not $1 ($2)"; }
rejected="$scratch/root/Library/Application Support/Farside/bin.rejected"
prevdir="$scratch/root/Library/Application Support/Farside/bin.prev"
plists_sum() { cat "$daemon" "$agent" "$lwagent" 2>/dev/null | cksum; }
last_line() { printf '%s\n' "$1" | tail -n 1; }
unset FARSIDE_FAIL_AT FAKE_AGENT_STUCK FAKE_STICKY FAKE_PRINT_RC

# 9. S1: install verifies what it started before it says done, and takes the new build out again when that fails.
reset_all; setbuild v1
out=$("$script" install 2>&1) || fail "a good install failed: $out"
case "$out" in *"install: verified: the daemon runs, port 3391 answers, the worker agent runs"*"install: done"*) ;; *) fail "no verification line before done: $out" ;; esac
daemon_is running "after a good install"
plists_before=$(plists_sum)
# 9a. a build whose broker starts and dies: rejected, the previous build is back, running, and the last lines say so.
setbuild BAD
: >"$FAKE_LOG"
out=$("$script" install 2>&1) && fail "a build that crashes at start was accepted"
case "$out" in *"install: done"*) fail "done was printed for a rejected build: $out" ;; esac
case "$out" in *"the new build was rejected"*"is not running (launchd state: crashing)"*"THE PREVIOUS BUILD RUNS AGAIN"*) ;; *) fail "no rejection and restore text: $out" ;; esac
case "$(last_line "$out")" in "farside-services: next:"*"sudo "*" install") ;; *) fail "the last line is not the next step: $(last_line "$out")" ;; esac
broker_is v1 "after a rejected build"
[ "$(cat "$rejected/farside-console-host")" = BAD ] || fail "the rejected build was not kept aside"
[ ! -d "$prevdir" ] || fail "the restore left bin.prev (it would be rolled back to a second time)"
daemon_is running "after the restore"
[ "$(plists_sum)" = "$plists_before" ] || fail "the plists changed after a rejected install"
# 9b. the broker runs but nothing answers on the port; 9c. the Aqua agent does not run. One attempt each, then the previous build verifies.
setbuild v2
: >"$scratch/once"
out=$(FARSIDE_VERIFY_WAIT=0 FAKE_PORT_DOWN_ONCE="$scratch/once" "$script" install 2>&1) && fail "install passed with nothing answering on the port"
case "$out" in *"nothing answers on port 3391"*"THE PREVIOUS BUILD RUNS AGAIN"*) ;; *) fail "port failure not reported: $out" ;; esac
broker_is v1 "after the port failure"
: >"$scratch/once"
out=$(FARSIDE_VERIFY_WAIT=0 FAKE_AGENT_DOWN_ONCE="$scratch/once" "$script" install 2>&1) && fail "install passed with the Aqua agent not running"
case "$out" in *"the worker agent gui/501/io.github.westers.farside.worker is not running"*"THE PREVIOUS BUILD RUNS AGAIN"*) ;; *) fail "agent failure not reported: $out" ;; esac
broker_is v1 "after the agent failure"
[ "$(cat "$scratch/state/agent")" = running ] || fail "the agent of the previous build is not running"
# the verification skips the agent when nobody is signed in
out=$(FAKE_NO_GUI=1 FAKE_AGENT_DOWN=1 "$script" install 2>&1) || fail "install failed for an owner that is not signed in: $out"
broker_is v2 "after a good install with nobody signed in"
setbuild v1; "$script" install >/dev/null; setbuild v2     # v1 installed again, v2 is the next build

# 9d. the previous build cannot be started again either: exact commands, last, and exit 1.
out=$(FAKE_PORT_DOWN=1 "$script" install 2>&1) && fail "install passed with the port down"
case "$out" in *"THE PREVIOUS BUILD IS NOT RUNNING"*"sudo launchctl bootout system/"*"sudo launchctl bootstrap system "*) ;; *) fail "no manual commands: $out" ;; esac
case "$(last_line "$out")" in *"farside-services.sh status") ;; *) fail "the last line is not the status command: $(last_line "$out")" ;; esac
case "$out" in *"line "[0-9]*|*"syntax error"*|*"command not found"*) fail "a raw shell error in the output: $out" ;; esac
"$script" install >/dev/null || fail "install after a failed restore did not work"
broker_is v2 "after install following a failed restore"

# 9e. S3: every failure after the first job was stopped goes through the same handler, also the allow-list (and a raw error is never last).
setbuild v3
before_plists=$(plists_sum)
rm -f -- "$users"
out=$(FARSIDE_FAIL_AT=allow-list "$script" install 2>&1) && fail "install passed with the allow-list failing"
case "$out" in *"failure injected at allow-list"*"THE PREVIOUS BUILD RUNS AGAIN"*) ;; *) fail "allow-list failure not handled: $out" ;; esac
case "$(last_line "$out")" in "farside-services: next:"*) ;; *) fail "the last line is not ours: $(last_line "$out")" ;; esac
broker_is v2 "after an allow-list failure"; daemon_is running "after an allow-list failure"
[ "$(plists_sum)" = "$before_plists" ] || fail "an allow-list failure changed the plists"
"$script" install >/dev/null; has "$users" tester; broker_is v3 "install after the allow-list failure"
setbuild v4
before_plists=$(plists_sum)
out=$(FARSIDE_FAIL_AT=plists "$script" install 2>&1) && fail "install passed with the plist write failing"
case "$out" in *"failure injected at plists"*"THE PREVIOUS BUILD RUNS AGAIN"*) ;; *) fail "plist failure not handled: $out" ;; esac
broker_is v3 "after a plist failure (the swap was undone)"; daemon_is running "after a plist failure"
[ "$(cat "$rejected/farside-console-host")" = v4 ] || fail "the new copy was not kept aside after a plist failure"
[ "$(plists_sum)" = "$before_plists" ] || fail "a plist failure left a mixed set of plists"
# a first install that fails has nothing to go back to: it leaves no service and no plist, and says so.
reset_all; setbuild BAD
out=$("$script" install 2>&1) && fail "a first install of a crashing build passed"
case "$out" in *"THERE WAS NO PREVIOUS BUILD"*) ;; *) fail "a first failed install does not say there was no previous build: $out" ;; esac
[ ! -e "$daemon" ] && [ ! -e "$agent" ] && [ ! -e "$lwagent" ] && [ ! -e "$rootbin" ] || fail "a failed first install left plists or binaries in place"
[ ! -e "$scratch/state/daemon" ] || fail "a failed first install left the daemon loaded"

# 10. S2: rollback puts bin.prev and its plists back, starts and verifies them; nothing to roll back to is a clear refusal.
reset_all; setbuild v1
FARSIDE_LOCK_ON_DISCONNECT=on "$script" install >/dev/null
setbuild v2
FARSIDE_LOCK_ON_DISCONNECT=off "$script" install >/dev/null
has "$agent" "<string>off</string>"
: >"$FAKE_LOG"
out=$("$script" rollback 2>&1) || fail "rollback failed: $out"
case "$out" in *"THE PREVIOUS BUILD RUNS AGAIN"*"rollback: done"*) ;; *) fail "rollback did not say it is done: $out" ;; esac
broker_is v1 "after rollback"; daemon_is running "after rollback"
[ "$(cat "$rejected/farside-console-host")" = v2 ] || fail "rollback did not keep the replaced build aside"
[ ! -d "$prevdir" ] || fail "rollback left bin.prev"
has "$agent" "<string>on</string>"                  # the previous plists are back, not the new ones
order=$(grep -nE '^(bootout|bootstrap) ' "$FAKE_LOG" | cut -d: -f2- | tr '\n' '|')
[ "$order" = "bootout system/io.github.westers.farside.console-host|bootout gui/501/io.github.westers.farside.worker|bootout gui/501/io.github.westers.farside.worker|bootout system/io.github.westers.farside.console-host|bootstrap system $daemon|bootstrap gui/501 $agent|" ] || fail "rollback launchctl order: $order"
before=$(state)
out=$("$script" rollback 2>&1) && fail "a second rollback passed with no previous copy"
case "$out" in *"no previous copy to go back to"*"nothing was changed"*) ;; *) fail "no clear refusal: $out" ;; esac
[ "$before" = "$(state)" ] || fail "a refused rollback changed files"
# a rollback whose previous copy will not start: the commands, last.
setbuild v3; "$script" install >/dev/null
out=$(FAKE_PORT_DOWN=1 "$script" rollback 2>&1) && fail "rollback passed with the port down"
case "$out" in *"THE PREVIOUS BUILD IS NOT RUNNING"*"sudo launchctl bootstrap system "*) ;; *) fail "rollback failure gives no commands: $out" ;; esac

# 11. S9: install, rollback and uninstall refuse while a client is connected (skipped when the broker is not running).
reset_all; setbuild v1; "$script" install >/dev/null; setbuild v2; "$script" install >/dev/null
before=$(state); : >"$FAKE_LOG"
for verb in install rollback uninstall; do
    out=$(FAKE_ESTABLISHED=2 "$script" "$verb" 2>&1) && fail "$verb ran with a client connected"
    case "$out" in *"a client is connected on port 3391"*"drop it and the Mac would lock"*"FARSIDE_FORCE=1"*) ;; *) fail "$verb: no client refusal text: $out" ;; esac
done
[ "$before" = "$(state)" ] || fail "a refusal for a connected client changed files"
if grep -qE '^(bootstrap|bootout) ' "$FAKE_LOG"; then fail "a refusal for a connected client changed launchd: $(cat "$FAKE_LOG")"; fi
out=$(FARSIDE_FORCE=1 FAKE_ESTABLISHED=2 "$script" install 2>&1) || fail "FARSIDE_FORCE=1 did not allow install: $out"
case "$out" in *"FARSIDE_FORCE=1: going on with a client connected"*) ;; *) fail "the forced install does not say what it does: $out" ;; esac
rm -f "$scratch/state/daemon" "$scratch/state/agent"          # the broker is not running: nothing to drop
FAKE_ESTABLISHED=2 "$script" install >/dev/null || fail "install refused for a client although the broker is not running"
FARSIDE_FORCE=1 FAKE_ESTABLISHED=1 "$script" uninstall >/dev/null || fail "forced uninstall failed"

# 12. S8: uninstall validates like install, and finds the owner's agent from a root login shell (console user, no SUDO_USER).
reset_all; setbuild v1; "$script" install >/dev/null
: >"$FAKE_LOG"
out=$(env -u FARSIDE_OWNER -u FARSIDE_OWNER_UID FAKE_ID_NAME=root FAKE_CONSOLE_USER=tester "$script" uninstall 2>&1) || fail "uninstall from a root login shell failed: $out"
grep -q '^bootout gui/501/io.github.westers.farside.worker$' "$FAKE_LOG" || fail "uninstall from a root shell did not boot out the console user's agent: $(cat "$FAKE_LOG")"
"$script" install >/dev/null
before=$(state)
out=$(env -u FARSIDE_OWNER -u FARSIDE_OWNER_UID FAKE_ID_NAME=root FAKE_CONSOLE_USER='bad name!' "$script" uninstall 2>&1) && fail "uninstall accepted a console user with a bad name"
case "$out" in *"console user 'bad name!'"*) ;; *) fail "bad console user not named: $out" ;; esac
out=$(env -u FARSIDE_OWNER -u FARSIDE_OWNER_UID FAKE_ID_NAME=root FAKE_CONSOLE_USER=root "$script" uninstall 2>&1) && fail "uninstall ran for a root owner"
case "$out" in *"owner resolves to root"*) ;; *) fail "root owner not refused: $out" ;; esac
out=$(env -u FARSIDE_OWNER -u FARSIDE_OWNER_UID FAKE_ID_NAME=root FAKE_CONSOLE_USER=tester "$script" install 2>&1) && fail "install accepted an owner taken from the console"
case "$out" in *"install needs the account it is for"*) ;; *) fail "console owner not refused for install: $out" ;; esac
out=$(FARSIDE_ADDRESS=999.1.1.1 "$script" uninstall 2>&1) && fail "uninstall accepted a bad address"
out=$(FARSIDE_LOCK_ON_DISCONNECT=maybe "$script" uninstall 2>&1) && fail "uninstall accepted a bad lock value"
out=$(FARSIDE_BUILD=relative "$script" uninstall 2>&1) && fail "uninstall accepted a relative build path"
out=$(FARSIDE_PORT=http "$script" uninstall 2>&1) && fail "uninstall accepted a bad port"
[ "$before" = "$(state)" ] || fail "a refused uninstall changed files"
# the owner is FARSIDE_OWNER before SUDO_USER (the doc says so)
rm -f -- "$users"
SUDO_USER=anna "$script" install >/dev/null
has "$users" tester; lacks "$users" anna

# 13. S4: the entitlement. No team id (the self-signed local identity): one WARNING line and check goes on. A team id: check fails and
# install refuses, for the build folder and for the installed copy.
unset FARSIDE_ALLOW_UNSIGNED
out=$("$script" check 2>&1) || fail "check failed for a worker without the entitlement"
case "$out" in *WARNING*) fail "a WARNING without the entitlement: $out" ;; esac
out=$(FAKE_ENT=1 "$script" check 2>&1) || fail "check failed for the entitlement without a team id: $out"
[ "$(printf '%s\n' "$out" | grep -c '^WARNING:')" = 1 ] || fail "not exactly one WARNING line: $out"
case "$out" in *"WARNING:"*"com.apple.security.cs.disable-library-validation"*"no team id"*) ;; *) fail "the WARNING does not name the entitlement: $out" ;; esac
out=$(FAKE_ENT=1 FAKE_TEAM=ABCDE12345 "$script" check 2>&1) && fail "check passed for the entitlement with a team id"
case "$out" in *"team id ABCDE12345"*"FARSIDE_SIGNING_HAS_TEAM_ID=ON"*) ;; *) fail "team id failure not explained: $out" ;; esac
FAKE_ENT=1 FAKE_TEAM=ABCDE12345 refuse_install_signed "$script" install
# the installed copy (the build folder is clean here: the fake puts the entitlement only on paths under /Farside/bin)
"$script" install >/dev/null || fail "a signed install failed"
out=$(FAKE_ENT=1 FAKE_ENT_ON=/Farside/bin FAKE_TEAM=ABCDE12345 "$script" check 2>&1) && fail "check passed with the entitlement on the installed worker"
case "$out" in *"installed copy"*"ABCDE12345"*) ;; *) fail "installed copy not named: $out" ;; esac
out=$(FAKE_ENT=1 FAKE_ENT_ON=/Farside/bin "$script" check 2>&1) || fail "check failed for an installed worker with the entitlement and no team id"
case "$out" in *"WARNING:"*"installed copy"*) ;; *) fail "no WARNING for the installed copy: $out" ;; esac
export FARSIDE_ALLOW_UNSIGNED=1
reset_all

echo "MacServicesScriptTest: all checks passed"
