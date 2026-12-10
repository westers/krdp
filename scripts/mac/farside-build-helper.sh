#!/bin/zsh
# farside-build-helper.sh -- long-running signed-build helper for the Farside macOS server work.
#
# PURPOSE
#   The signing keychain unlock state is per login/security session, so a build started over ssh
#   cannot sign. This helper runs in Steve's own Terminal on the Mac (where he unlocks the keychain
#   once) and builds on request from agents, so nobody but Steve ever handles the keychain password.
#
# START (Steve, in a Terminal on the Mac, once):
#       ~/farside-build-helper.sh
#   It prompts for the keychain password (typed into `security`, never stored, echoed, logged, or
#   placed in argv/env), checks it can sign, then polls ~/dev/farside-spike/m2/requests/ every 1 s.
#   STOP: Ctrl-C, or close the Terminal.
#
# PROTOCOL
#   Request: a file <id>.req in the requests dir (dir 0700, file owned by this user, regular file,
#   id = [A-Za-z0-9_-]+) whose whole content is ONE allow-listed action word:
#       build   cmake --build in m2/build (signing identity "Farside Local Signing")
#       test    Mac ctest with FARSIDE_TEST_CODESIGN_* set, TMPDIR=<m2>/tmp
#       g1      build + ctest + signature evidence into <m2>/tmp/g1.txt (verdict G1 PASS/FAIL)
#       reload  ~/fa unload, build, ~/fa load (worker bundle never replaced under a running worker)
#       status  read-only snapshot
#   Anything else is rejected (done status 99). Result: <id>.out (tail ~400 lines) and <id>.done
#   (exit status). One request at a time, oldest first, 20 minute timeout each. The request file
#   content is only compared to the allow-list; it is never passed to a shell or used as an argument.
#   Heartbeat: requests/.alive holds the epoch seconds, refreshed every ~3 s. Log: m2/logs/helper.log
#   (action word, id, result only; no secrets). The helper never runs sudo or changes trust settings.
#
# TRUST MODEL
#   Anything that can write into the requests dir as this user can have the allow-listed actions run
#   and code signed with the identity. This is MORE than an ssh session can do on its own: a Hal ssh
#   session cannot use the keychain Steve unlocked in the GUI session (the unlock is per security
#   session), and this helper deliberately bridges exactly that gap. Anyone able to run commands as
#   this user over ssh can therefore trigger signing, run code via ctest, and (reload) launchctl
#   bootstrap the worker, for as long as the helper runs. Steve authorised that on 2026-12-09
#   ("can you automate the builds from now on"); agents may request only the allow-listed actions and
#   never see the password. Stop = Ctrl-C / close Terminal.
#
# TEST MODE (no unlock, no real actions): FARSIDE_HELPER_DRYRUN=1, with optional
#   FARSIDE_HELPER_ROOT=<scratch dir>, FARSIDE_HELPER_TIMEOUT=<s>, FARSIDE_HELPER_EXIT_AFTER=<n>,
#   FARSIDE_HELPER_DRYRUN_SLEEP=<s> (makes `build` sleep, to exercise the timeout).
set -eu
setopt null_glob
export PATH=/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin:$PATH

DRYRUN=${FARSIDE_HELPER_DRYRUN:-0}
M2=${FARSIDE_HELPER_ROOT:-$HOME/dev/farside-spike/m2}
REQ=$M2/requests
LOGDIR=$M2/logs
LOG=$LOGDIR/helper.log
ALIVE=$REQ/.alive
KC=$HOME/Library/Keychains/farside-signing.keychain-db
ID="Farside Local Signing"
TIMEOUT=${FARSIDE_HELPER_TIMEOUT:-1200}
TAIL=400
ACTIONS=(build test g1 reload status)
EXIT_AFTER=0
[[ $DRYRUN == 1 ]] && EXIT_AFTER=${FARSIDE_HELPER_EXIT_AFTER:-0}
CHILD=0
SCRATCH=

log() { print -r -- "$(date '+%Y-%m-%dT%H:%M:%S') $*" >> $LOG }
beat() { print -r -- "$(date +%s)" > $ALIVE.tmp && mv -f $ALIVE.tmp $ALIVE }

killtree() {  # kill pid and all descendants
  local p=$1 c
  for c in $(pgrep -P $p 2>/dev/null); do killtree $c; done
  kill -TERM $p 2>/dev/null || true
}

cleanup() {
  if [[ $CHILD -gt 0 ]]; then killtree $CHILD; fi
  rm -f -- $ALIVE $ALIVE.tmp
  if [[ -n $SCRATCH && -d $SCRATCH ]]; then rm -rf -- ${SCRATCH:?}; fi
  log "helper stopped"
}
trap 'cleanup; exit 130' INT TERM
trap 'cleanup' EXIT

mkdir -p -m 700 $REQ $LOGDIR
chmod 700 $REQ
[[ $(stat -f %u $REQ) == $(id -u) ]] || { print "requests dir not owned by me" >&2; exit 1; }
# private temp dir under $M2 (not /tmp): created 0700, must be ours, mode 0700, not a symlink
TMPD=$M2/tmp
if [[ -L $TMPD ]]; then print "$TMPD is a symlink; refusing" >&2; exit 1; fi
mkdir -p -m 700 $TMPD
if [[ -L $TMPD || ! -d $TMPD || $(stat -f %u $TMPD) != $(id -u) || $(stat -f %Lp $TMPD) != 700 ]]; then
  print "$TMPD must be a real directory owned by me with mode 0700; refusing" >&2; exit 1
fi
# housekeeping: stale rejected-request leftovers
find $REQ -maxdepth 1 -name '.rejected-*' -mtime +1 -exec rm -f -- {} + 2>/dev/null || true

if [[ $DRYRUN != 1 ]]; then
  print "Unlocking signing keychain (type the keychain password when prompted)..."
  security unlock-keychain "$KC" || { print "unlock failed" >&2; exit 1; }
  SCRATCH=$(mktemp -d $TMPD/helper-sign.XXXXXX)
  cp /usr/bin/true $SCRATCH/probe
  if codesign --force --sign "$ID" --keychain "$KC" $SCRATCH/probe >/dev/null 2>&1 \
     && codesign --verify --strict $SCRATCH/probe >/dev/null 2>&1; then
    print "Signing check OK."
  else
    print "Signing check FAILED (wrong password or identity missing)." >&2; exit 1
  fi
  rm -rf -- ${SCRATCH:?}; SCRATCH=
fi

# ---- actions (all output to stdout/stderr, captured by the caller) ----
BUILD=$M2/build
ensure_configured() {
  if ! grep -q "^FARSIDE_CODESIGN_IDENTITY:STRING=$ID" $BUILD/CMakeCache.txt 2>/dev/null; then
    cmake -S $M2/src -B $BUILD -DFARSIDE_CODESIGN_IDENTITY="$ID" -DFARSIDE_CODESIGN_KEYCHAIN="$KC" || return 1
  fi
}
do_build() { ensure_configured && cmake --build $BUILD; }
do_test() {
  FARSIDE_TEST_CODESIGN_IDENTITY="$ID" FARSIDE_TEST_CODESIGN_KEYCHAIN="$KC" TMPDIR=$TMPD \
    ctest --test-dir $BUILD -j1 --output-on-failure
}
do_g1() {
  local B=$BUILD/bin req v1 v2
  do_build || { echo "G1 FAIL: build"; return 1; }
  do_test || echo "(ctest reported failures)"
  {
    echo "== worker requirement"; codesign -d -r- "$B/farside-worker.app" 2>&1
    echo "== broker"; codesign -dv --verbose=4 "$B/farside-console-host" 2>&1
    echo "== verify worker"; codesign --verify --strict --verbose=2 "$B/farside-worker.app" 2>&1; echo "exit=$?"
    echo "== verify broker"; codesign --verify --strict --verbose=2 "$B/farside-console-host" 2>&1; echo "exit=$?"
  } > $TMPD/g1.txt || true
  req=$(codesign -d -r- "$B/farside-worker.app" 2>&1) || true
  codesign --verify --strict "$B/farside-worker.app" >/dev/null 2>&1 && v1=0 || v1=$?
  codesign --verify --strict "$B/farside-console-host" >/dev/null 2>&1 && v2=0 || v2=$?
  if [[ "$req" == *"certificate leaf"* && "$req" != *cdhash* && $v1 -eq 0 && $v2 -eq 0 ]]; then
    echo "G1 PASS (evidence: $TMPD/g1.txt)"; return 0
  fi
  echo "G1 FAIL (see $TMPD/g1.txt): leaf/cdhash/verify worker=$v1 broker=$v2"; return 1
}
do_reload() {
  local rc=0
  [[ -x $HOME/fa ]] || { echo "~/fa missing"; return 1; }
    $HOME/fa unload || echo "(unload returned $?)"
  do_build || rc=$?
  $HOME/fa load || { echo "load failed"; [[ $rc -eq 0 ]] && rc=1; }
  return $rc
}
do_status() {
  echo "helper pid $$, time $(date)"
  echo "== fa status"; [[ -x $HOME/fa ]] && $HOME/fa status 2>&1 || echo "(no ~/fa)"
  echo "== binaries"; ls -l $BUILD/bin 2>&1 | head -20
  echo "== last log"; tail -n 8 $LOG
}

run_action() {  # $1 action; runs in a subshell (background), output to stdout
  if [[ $DRYRUN == 1 ]]; then
    echo "DRYRUN action=$1"
    [[ ( $1 == build || $1 == reload ) && ${FARSIDE_HELPER_DRYRUN_SLEEP:-0} -gt 0 ]] && sleep ${FARSIDE_HELPER_DRYRUN_SLEEP}
    return 0
  fi
  case $1 in
    build) do_build ;; test) do_test ;; g1) do_g1 ;; reload) do_reload ;; status) do_status ;;
  esac
}

finish() {  # id rc : write .done atomically
  print -r -- "$2" > $REQ/$1.done.tmp && mv -f $REQ/$1.done.tmp $REQ/$1.done
}

reject() {  # id(or empty) reason
  log "REJECT id=${1:-?} reason=$2"
  if [[ -n $1 ]]; then
    print -r -- "rejected: $2" > $REQ/$1.out
    finish $1 99
  fi
}

handle() {  # $1 = path of a *.req entry
  local f=$1 name=${1:t} id proc content action a ok=0 rc=0 start
  id=${name:r}
  if [[ ! $id =~ '^[A-Za-z0-9_-]+$' ]]; then
    mv -f -- $f $REQ/.rejected-badname-$$-$RANDOM; reject "" "bad name"; return
  fi
  proc=$REQ/.proc
  mv -f -- $f $proc 2>/dev/null || { reject $id "cannot claim"; return; }
  if [[ -e $REQ/$id.done ]]; then
    mv -f -- $proc $REQ/.rejected-$id-$RANDOM; reject "" "duplicate id $id"; return
  fi
  if [[ -L $proc ]]; then mv -f -- $proc $REQ/.rejected-$id-$RANDOM; reject $id "symlink"; return; fi
  if [[ ! -f $proc ]]; then mv -f -- $proc $REQ/.rejected-$id-$RANDOM; reject $id "not a regular file"; return; fi
  if [[ $(stat -f %u $proc) != $(id -u) ]]; then
    mv -f -- $proc $REQ/.rejected-$id-$RANDOM; reject $id "wrong owner"; return
  fi
  if [[ $(stat -f %z $proc) -gt 32 ]]; then
    mv -f -- $proc $REQ/.rejected-$id-$RANDOM; reject $id "too large"; return
  fi
  content=$(<$proc)
  rm -f -- $proc
  for a in $ACTIONS; do [[ $content == $a ]] && { ok=1; action=$a; }; done
  if [[ $ok != 1 ]]; then reject $id "unknown action"; return; fi

  log "START action=$action id=$id"
  start=$SECONDS
  ( run_action $action ) > $REQ/$id.full 2>&1 &
  CHILD=$!
  local timedout=0
  while kill -0 $CHILD 2>/dev/null; do
    beat
    if (( SECONDS - start >= TIMEOUT )); then timedout=1; killtree $CHILD; sleep 1; kill -KILL $CHILD 2>/dev/null || true; break; fi
    sleep 1
  done
  wait $CHILD 2>/dev/null && rc=0 || rc=$?
  CHILD=0
  if [[ $timedout == 1 ]]; then
    rc=124; print "TIMEOUT after ${TIMEOUT}s, action killed" >> $REQ/$id.full
    if [[ $action == reload ]]; then   # never leave the worker unloaded
      if [[ $DRYRUN == 1 ]]; then echo "DRYRUN: would run ~/fa load after reload timeout" >> $REQ/$id.full
      elif [[ -x $HOME/fa ]]; then ( $HOME/fa load ) >> $REQ/$id.full 2>&1 || echo "(fa load after timeout failed)" >> $REQ/$id.full; fi
    fi
  fi
  tail -n $TAIL $REQ/$id.full > $REQ/$id.out.tmp && mv -f $REQ/$id.out.tmp $REQ/$id.out
  rm -f -- $REQ/$id.full
  finish $id $rc
  log "END action=$action id=$id rc=$rc secs=$((SECONDS - start))"
}

log "helper started pid $$ dryrun=$DRYRUN"
print "Build helper running. Requests: $REQ   Stop: Ctrl-C."
done_count=0
tick=0
while true; do
  if (( tick % 3 == 0 )); then beat; fi
  tick=$((tick + 1))
  for f in $REQ/*.req(NOm); do
    handle $f
    done_count=$((done_count + 1))
    if [[ $EXIT_AFTER -gt 0 && $done_count -ge $EXIT_AFTER ]]; then exit 0; fi
  done
  sleep 1
done
