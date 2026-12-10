# Farside macOS Server, Plan 3: Wake, Lock on Disconnect, launchd Services

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (the method Steve chose). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Steve connects from the Hal client to the Mac mini while its display is asleep (even locked and asleep) and sees the screen within a few seconds; the display stays awake while he is connected; every way a connection can end leaves the Mac locked; and the broker and the worker start by themselves, after a logout and login and after a reboot with login at the Mac, with no hand-started program.

**Architecture:** Plans 2a to 2b-ii left a root broker and a user worker joined by wire 24. The broker already sends the worker a `DisplayPolicy` record (the same one the Linux Console uses to wake its display); the Mac worker ignores it today. Plan 3 teaches the worker to obey it, through three small seams with fakes (`DisplayPower`, `ScreenSession`, `SessionMarker`) and one plain C++ class, `SessionGuard`, that owns all the decisions: wake and hold on the first viewer, re-wake a display that falls asleep, lock one second after the last viewer is gone (a blip is not a disconnect), lock when the worker ends for any reason, and lock at start when the previous worker died during a session. The real macOS calls live in two small files behind the seams. The services are two launchd plists rendered by one script (`farside-services.sh`) that Steve runs with `sudo`. Three early probe tasks (lock method, wake from the worker's own signed identity, launchd at boot and login) settle what cannot be known by reading.

**Tech Stack:** C++20, Qt 6.12 (Core, Test), IOKit power assertions and CoreGraphics session calls (C APIs, no ObjC), `dlopen` for one private symbol (only if Task 22 allows it), CMake/Ninja, Bash (`launchctl`, `plutil`). No new dependency. No wire change. No change to shared server code.

**Spec:** `docs/superpowers/specs/2026-12-08-farside-macos-server-design.md` (section 3 table "launchd job", 4.1 step 3 "wake and stay awake", 4.2 "Disconnect: always lock", 5 "Install", 6 step 3 "Done when: works after logout/login and a reboot (with login at the Mac)", 7 risks "macOS re-prompts for screen recording", 8 stage 2). Earlier plans, in this folder: `2026-12-08-farside-macos-2-broker-and-login.md`, `2026-12-09-farside-macos-2b-screen-and-input.md`, `2026-12-10-farside-macos-2b-ii-input.md` (their Global Constraints, the Steve-only rule and the build helper rules still hold). Evidence that shaped this plan: `/home/westers/dev/farside/evidence/2026-12-08-macos-spike/SERVER-FINDINGS.md` (display sleep, `caffeinate -d -u`, the spike's IOPM calls in `server-probe/unlock.m` and `type.m`), `/home/westers/dev/farside/evidence/2026-12-09-macos-2b-i/live-results.md` (G8, G10: the worker restarted every second while the display slept, "no display is available (is it asleep?)"), `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/README.md`.

## Scope

In scope (spec step 3, all of section 4.1 step 3 and 4.2, and the launchd rows of section 3):

1. Wake the display when a viewer connects and hold it awake while any viewer is connected, with no `caffeinate`. The worker owns the power assertions and releases them on every way out. This includes a Mac that is locked and asleep.
2. Lock the Mac on every disconnect: the last viewer leaves, the network drops, the client crashes, the worker loses the broker, the worker is stopped or killed, or the worker restarts after dying during a session.
3. The broker as a `LaunchDaemon` and the worker as a `LaunchAgent` that survive logout/login and a reboot. Installed by a script for now.
4. Tests with fakes for every new platform seam, and live gate C with numbered checks at the Mac.

Deferred, and why:

- **The login window (nobody logged in) is stage 2**, a separate design (spec section 2 and 8). Step 3's "done when" says "with login at the Mac", so a reboot ends at the desktop. Plan 3 only proves that a client at the login window gets a clear refusal, not a black screen (gate C check C10).
- Installer, root-owned bundle, final signing: step 6. Plan 3 runs the services from the build tree (Decision D4).
- Monitors, resize, zero monitors: step 4. Clipboard and sound: step 5.
- Waking a Mac that is in system sleep (Wake on LAN). `pmset` shows `sleep 0` (never) on this Mac. Display sleep is covered; system sleep is not.

The spec does not contradict itself on step 3. Two points where this plan is narrower or different than the spec text are named in "Rulings" (R7, R11) and in "Decisions for Steve" (D2, D7).

## Global Constraints

(Copied from plans 2a to 2b-ii, unchanged except where marked "3".)

- Linux behaviour does not change (log lines, user-visible strings, timing). **3:** this plan changes no shared server code at all (`server/*.cpp`, `server/*.h`, `src/*`). It adds files under `server/mac/`, edits `server/mac/` files, adds scripts under `scripts/mac/`, and registers tests. `server/DisplayWakePolicy.h` is included as it is. The Linux sets must still pass because three new tests also build on Linux (Tasks 25, 26, 29).
- `server/consoleworker.cpp` gets no `#ifdef`s (spec 3.1). The Mac worker is separate code in `server/mac/`.
- Broker and worker ship together. The wire stays `ConsoleWorkerWire::ProtocolVersion` 24. This plan needs no wire change; if a task finds it must change a record, stop and report (Decision D7 names the one tempting case).
- The Console port on macOS is **3391**. Never 3389.
- Sign-in is PAM; TLS only; NLA off; `ExtSecurity=false` (spec 4.1). Do not change it.
- Only the user whose desktop is on the console may connect. Anyone else, or nobody signed in, gets a refusal with a reason, never a black screen (spec 4.1).
- Unsupported features are not advertised (spec 4.7).
- Passwords, key codes and typed text are never logged. **3:** the new log lines are fixed phrases with counts and the words `on`/`off`. The marker file holds only the boot time and the login session number of this Mac (no secret).
- **A blank Console is a bug, never an expected limitation** (CLAUDE.md product contract). A display that is asleep or a screen that is locked must not end in a black picture. Tasks 28 and 32 test it.
- The branch `macos-step3` (from `master` `c12d16a0`) is not released, pushed or merged without Steve's OK (Decision D9).
- Hal (this workstation): build and `ctest -L unit` / `-L loopback` only, with `TMPDIR=/tmp/m1`. Never the daemon, gpu or full sets. Never touch `~/dev/krdp/build`, `~/dev/krdp/.deps`, installed services or `~/.config`. Hal's own display, power and lock are never touched by anything in this plan. Nothing in this plan connects to Hal as a server.
- Full suite on Sol only (`ssh -o BatchMode=yes sol`). Never touch Sol's apt packages or holds.
- Every new test is added to `autotests/TestLabels.cmake`: tests that need no hardware in the `unit` list, tests that need the hardware encoder (like `MacWorkerTest`) in the `gpu` list.
- Every commit message ends with:

```
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM
```

- Mac (`westers@192.168.48.20`, `ssh -o BatchMode=yes`): an agent may read state (`ls`, `launchctl print`, `pmset -g`, `pmset -g assertions`, `ioreg`, `codesign -d`, `plutil -lint`, `defaults read`, `sysadminctl -screenLock status`, `tail` of logs) and may build and test only through the allow-listed helper or the unsigned block. It never uses `sudo`, never loads or unloads a launchd job, never changes power or display state (`pmset` with anything but `-g`, `caffeinate`, `displaysleepnow`), never posts input, never locks or unlocks the Mac, never touches permissions or keychains. Work only under `~/dev/farside-spike/`.
- **Steve-only steps.** A step marked **Steve** is run by Steve himself with the exact command given. An agent never runs it and never substitutes another command. This covers: everything with `sudo`; `launchctl bootstrap|bootout|kickstart|kill`; starting or stopping the broker, the worker, `caffeinate`; locking or unlocking the Mac; `pmset displaysleepnow`; logging out; rebooting; answering a macOS prompt; connecting a client. When the next step is a Steve step, the agent stops, names it, and waits.
- **Edits to existing files use the edit tool with an anchor that occurs exactly once** (every anchor in this plan was checked with `grep -c` against the tree at `c12d16a0`; if an anchor no longer matches exactly once, read the file and make the equivalent edit by hand, never guess).
- **No background task, helper process or watcher is left running by any task** (every Definition of Done says so). The Steve-run processes (broker, helper, installed services) are Steve's and are listed in the Definition of Done of the task that leaves them.
- Housekeeping (CLAUDE.md): every task that runs something ends with a cleanup pass that names what it found and what it removed. Probe files go in Task 33; scratch on the Mac stays under `~/dev/farside-spike/`.
- The signing identity is **Farside Local Signing** (SHA-1 `38B1F743D69EBB7E6FBC273018C4F75973C75E0B`). Its private key never leaves the Mac, is never in a repository, an argument list, a log or this plan. Agents never type or see the keychain password.

## Common commands

**Linux (Hal)**, "the Linux sets":

```bash
export W=/home/westers/dev/krdp/.work/macos-step3
export P=/home/westers/dev/krdp/.work/macos-server/.deps/kpipewire   # read-only use of the existing KPipeWire prefix; never modified
cmake -S $W -B $W/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON \
  -DBUILD_PLASMA_SESSION=ON -DCMAKE_PREFIX_PATH=$P -DKPipeWire_DIR=$P/lib/x86_64-linux-gnu/cmake/KPipeWire
TMPDIR=/var/tmp nice -n 19 cmake --build $W/build -j8
mkdir -p -m 700 /tmp/m1
ulimit -c 0
for L in unit loopback; do TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen KRDP_CLIENT_SRC=/home/westers/dev/krdp-client \
  LD_LIBRARY_PATH=$P/lib/x86_64-linux-gnu:$W/build/bin:$W/build/lib \
  ctest --test-dir $W/build -L $L --output-on-failure --timeout 300 -j1 || break; done
python3 -I $W/scripts/check-platform-boundary.py
```

Expected: every test passes (a skip is acceptable only where it also skips on `master`) and the boundary check prints `platform boundary: clean`. At the start of plan 3 the unit set was 173/173 and the loopback set 15/15 (2b-ii close-out, `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/README.md`); Task 21 records the real numbers. Each task says how many tests it adds on Linux. To run one test: `... ctest --test-dir $W/build -R '^MacSessionGuardTest$' --output-on-failure` with the same environment variables.

**Mac**, "sync, build and test on the Mac". If key authentication needs the agent: `export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX`.

```bash
export W=/home/westers/dev/krdp/.work/macos-step3
export MAC=westers@192.168.48.20
ssh -o BatchMode=yes $MAC 'mkdir -p ~/dev/farside-spike/m2/src'
rsync -a --exclude '/.git' --exclude '/build' --exclude '/.deps' --exclude '/.work' \
  -e 'ssh -o BatchMode=yes' $W/ $MAC:dev/farside-spike/m2/src/
ssh -o BatchMode=yes $MAC 'bash -s' <<'REMOTE'
set -e
cd ~/dev/farside-spike && source ./env.sh
export CMAKE_PREFIX_PATH=$S/prefix-server:$CMAKE_PREFIX_PATH
cmake -S m2/src -B m2/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON -DBUILD_PLASMA_SESSION=OFF
cmake --build m2/build -j8
ulimit -c 0
mkdir -p -m 700 /tmp/fm2
TMPDIR=/tmp/fm2 ctest --test-dir m2/build --output-on-failure --timeout 180 -j1
REMOTE
```

The sync has no `--delete`: a file of an older branch can linger in the Mac's source tree (the Mac tree is shared by every branch). If a build picks up a stale file, name it and remove it by hand (own folder, `${var:?}`). To run one Mac test, append `-R '^MacSessionGuardTest$'` to the `ctest` line. The cache in `m2/build` keeps the signing identity the helper set; the agent's configure line above passes neither identity variable and must not. **For the signed build and the Mac suite prefer the helper** (Steve runs `~/farside-build-helper.sh` in his Terminal): sync with the `rsync` line above (and nothing else from the block), then:

```bash
export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX
$W/scripts/mac/farside-build-request.sh build   # signed build of the synced tree
$W/scripts/mac/farside-build-request.sh test    # Mac ctest, signed
```

Exit status 3 and "build helper is not running" means Steve has not started it: use the unsigned block above, which is enough for every unit test. Only live steps need the signed build. The helper's `reload` action unloads and loads the **hand-loaded test agent** (`io.github.westers.farside.worker.test`); it knows nothing about the installed services of Task 29 (see Decision D8).

## What was and was not verified while writing this plan

Verified by reading (tree `c12d16a0`): the spec; `MacWorker.h/.cpp`, `workermain.cpp`, `server/mac/CMakeLists.txt`, `consolehost.cpp` (macOS broker), `MacWorkerGate`, `MacConsoleSeat`, `CaptureSupervisor`, `ScreenCaptureKitStream.mm` (the string "no display is available (is it asleep?)"), `FrameSource.h`, `MacInputEnvironment.mm/.h`, `scripts/mac/*` (`farside-agent.sh`, `worker.agent.plist.in`, the build helper request client); on Linux `DisplayWakeGuard`, `DisplayWakePolicy.h`, the `DisplayPolicy` wire record and its use in `consoleworker.cpp` (lines 3438 to 3450), `ConsoleHostController::displayPolicy()` and `syncDisplayPolicy()`, `ConsoleWorkerEndpoint::setDisplayPolicy`, `ConsoleReleaseLockGuard.h`, and the Linux re-lock code (`requestRelock`: ScreenSaver `Lock`, then logind `LockSession`). The spike's IOPM calls (`unlock.m` lines 224 to 236, `type.m` lines 156 to 160) and its LaunchAgent plist.

Verified on the Mac, read-only, 2026-12-10 (no state changed): macOS 27.2.1; FileVault on; `pmset -g`: `sleep 0`, `displaysleep 10`, `womp 1`, `autorestart 0`; a `caffeinate` of Steve's holds `PreventUserIdleSystemSleep`, `PreventUserIdleDisplaySleep` and `UserIsActive` (it must be stopped before any wake check); `sysadminctl -screenLock status` says "screenLock delay is 300 seconds" (so a plain display sleep locks only after 5 minutes: it is no substitute for locking on disconnect); `/Library/LaunchDaemons` and `/Library/LaunchAgents` are root-owned and empty of Farside files; the hand-loaded `io.github.westers.farside.worker.test` is a running `LaunchAgent` in `gui/501`; `/System/Library/PrivateFrameworks/login.framework` exists; the old `CGSession` helper (`Menu Extras/User.menu/.../CGSession`) does not exist on this macOS (so "fast user switching to the login window" is not a candidate); `/opt/homebrew` is owned by `westers` (user-writable); the last boot was 2026-12-08 10:34.

**NOT verified** (nothing was compiled, built, run or loaded; every line of C++, shell and plist below is untested text until its step runs): every code block and every "Expected:" below, which is a prediction until its step runs; that `SACLockScreenImmediate` exists and works on macOS 27.2.1 (Task 22 decides); that `kCGSSessionIDKey` is the session-dictionary key for the login session number (Task 22 prints the dictionary's key names); that a worker's IOPM assertions wake a locked, sleeping display from the signed hardened worker (the spike proved it for an ad hoc probe, Task 23 decides); that a `LaunchDaemon` in `/Library/LaunchDaemons` can read the build tree and Homebrew's Qt at boot with FileVault (Task 24 decides); that `DisplayPolicy` does not flip to inactive while a client stays connected (gate C check C3 watches the log for it); that the broker copes with a worker that stays alive up to 3 seconds after its socket closes (check C8).

## Review Focus

1. **Every way a session can end leaves the Mac locked, and no spurious lock happens.** Ending paths: last viewer gone, broker `Stop`, socket lost, SIGTERM, fatal capture error, kill -9 (lock at the next start). Spurious lock must not happen: a viewer that is back within one second (a blip), a marker from an earlier boot or login (reboot, logout and login), a worker that never had a viewer, a test-pattern worker. (Task 26 `aViewerBackBeforeTheDelayIsABlipNotALock`, `endingWithNoSessionCallsDoneAtOnce`, `recoveryDiscardsAMarkerFromAnotherBootOrLogin`, Task 28 `aWorkerThatNeverHadAViewerDoesNotLockWhenItEnds`; live C2, C6, C7, C8, C9, C11.)
2. **A power assertion never leaks and never doubles.** Released on viewer gone, on wake switched off, on lock failure, on worker end, on destruction; one hold however often the policy repeats; nothing held with no viewer. (Task 26 `anActiveViewerWakesThenHoldsTheDisplay`, `turningWakeOffReleasesTheHold`, `destroyingTheGuardReleasesTheHold`, `aLockThatIsNeverConfirmedIsRetriedThenReported`; live C4 reads `pmset -g assertions` before, during and after.)
3. **Bad input to the new code never wakes, locks or crashes.** A stale or repeated `DisplayPolicy` revision, a policy with `active` false and wake true, a malformed policy record (the worker ends, as Linux does), a marker file that is garbage, oversized, a symlink, world-readable or from another user. (Task 28 `aStaleDisplayPolicyChangesNothing`, `aMalformedDisplayPolicyEndsTheWorker`; Task 25 `garbageIsNotAMarker`, `anOversizedFileIsNotAMarker`, `aSymlinkIsNeverFollowed`, `aFileOthersCanReadIsNotAMarker`.)
4. **A Mac whose display is asleep must not make an idle worker spin or flap, and must not make a connecting client see a black picture.** Today the worker ends and launchd restarts it every second (2b-i G8, G10). After a policy was seen, an idle worker with no screen waits and retries quietly; with a viewer, the display is woken and capture continues. (Task 28 `anIdleWorkerWithoutAScreenKeepsWaitingInsteadOfEnding`, `aViewerWakesTheIdleWorkerAtOnce`, `aFatalSourceWithAViewerStillEndsTheWorker`; live C4, C5.)
5. **A failed lock is loud, bounded and retried once more at the next start, never silent and never a hang.** The lock confirmation is bounded (2.5 s per attempt) so a stuck lock cannot hold the worker past the broker's 5 s drain; the marker stays after a failure so the restarted worker tries once more; the failure is an error line. (Task 26 `aLockThatIsNeverConfirmedIsRetriedThenReported`, `aFailedLockKeepsTheMarkerForTheNextStart`, `endingAfterAFailedLockStillCallsDone`; live C7 with the marker.)

## Linux parity (what the Linux Console does, and what this plan does on the Mac)

| Behaviour | Linux Console | Mac, this plan |
|---|---|---|
| What starts a wake | The broker's `DisplayPolicy` record (`active`, `wakeEnabled`) reaches the worker; `DisplayWakeGuard.acquire()` on the 0 to 1 edge | The same record, handled in `MacWorker` (Ruling R1) |
| Wake | PowerDevil `wakeup`, else ScreenSaver `SimulateUserActivity` | `IOPMAssertionDeclareUserActivity` (R2) |
| Keep awake | ScreenSaver `Inhibit` cookie, released on the 1 to 0 edge | `PreventUserIdleDisplaySleep` and `PreventUserIdleSystemSleep` assertions, released on the same edge (R2) |
| Per-client switch | `wakeDisplayOnConnect` preference folded into `wakeEnabled` | The same field, unchanged |
| Lock on disconnect | **None.** The Linux Console only re-locks a session that was locked before a Replace release (`ConsoleReleaseLockGuard`, `requestRelock`) | **Always** (spec 4.2). Mac only (R7) |
| Stale or malformed policy | `DisplayWakePolicy::accept` ignores a stale revision; a malformed record ends the worker | The same class and the same rule |

## File structure

Created:

- `server/mac/DisplayPower.h`: `DisplayPower`, the seam for wake, hold, release, "is the display asleep".
- `server/mac/ScreenSession.h`: `ScreenSession`, the seam for "is the screen locked", "lock it", "which boot and login is this".
- `server/mac/SessionMarker.h`: `SessionMarker`, the seam for the file that says a session is open.
- `server/mac/FileSessionMarker.h/.cpp`: the real marker (POSIX file, private, `O_NOFOLLOW`). Plain C++, builds on Linux.
- `server/mac/SessionGuard.h/.cpp`: the decisions (wake, hold, re-wake, lock after delay, lock at end, lock at start). Qt Core only, builds on Linux.
- `server/mac/MacSystem.h`, `server/mac/MacDisplayPower.cpp`, `server/mac/MacScreenSession.cpp`: the real macOS calls (new library `KRdpMacSystem`).
- `scripts/mac/console-host.daemon.plist.in`, `scripts/mac/worker.service.agent.plist.in`, `scripts/mac/farside-services.sh`: the services.
- Throwaway probe files (Tasks 22 to 24; removed in Task 33): `server/mac/Step3Probe.h`, `server/mac/Step3Probe.cpp`, `scripts/mac/step3-probe.sh`, `scripts/mac/step3-launchd-probe.sh`.
- Tests: `autotests/MacSessionFakes.h` (shared fakes), `autotests/MacFileSessionMarkerTest.cpp`, `autotests/MacSessionGuardTest.cpp`, `autotests/MacSystemTest.cpp` (Mac only), `autotests/MacWorkerWakeLockTest.cpp` (Mac only, `gpu` label), `autotests/MacServicesScriptTest.sh`.

Modified:

- `server/mac/MacWorker.h/.cpp` (the `DisplayPolicy` record, the guard, the idle retry, lock before `finished`), `server/mac/workermain.cpp` (guard, `--lock-on-disconnect`, probe hook), `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/CMakeLists.txt` (three Linux registrations), `autotests/TestLabels.cmake`.
- Outside the worktree (Task 33): `/home/westers/dev/farside/HANDOFF-CODEX.md`, evidence folder `/home/westers/dev/farside/evidence/2026-12-11-macos-step3/`.

## Rulings (made while writing this plan; Steve may reverse any)

- **R1 The broker's `DisplayPolicy` is the trigger**, not the worker's own connection state. The worker handles the record the way the Linux worker does (`DisplayWakePolicy::accept`, malformed record ends the worker). So the per-client `wakeDisplayOnConnect` switch works on the Mac with no change. The worker keeps running between clients (it is persistent, like Linux), so "a client connects" is the policy's `active` edge. Cost if wrong: none (one record, already on the wire).
- **R2 Wake and hold use IOKit power assertions, no `caffeinate`.** Wake is `IOPMAssertionDeclareUserActivity` (the "someone is at the Mac" signal). Hold is `PreventUserIdleDisplaySleep` plus `PreventUserIdleSystemSleep`. The spike (T2, `unlock.m`) woke a locked black display in about 3 s with exactly these calls; `caffeinate -d -u` is the same assertions. The hold is one per worker, however often the policy repeats. Mouse movement alone does not wake the display (spike), so no pointer nudge. Cost if wrong: Task 23 shows it before any product code relies on it.
- **R3 Lock trigger and debounce.** The lock starts **1000 ms after** the policy goes inactive. A viewer that returns inside that second cancels it (a network blip or a client restarting its graphics channel is not a disconnect). The worker ending locks at once, without the delay. Cost if wrong: one constant (`Options::lockDelayMs`).
- **R4 Only a worker with the real screen wakes or locks** (`--source capture`, the default; same rule as input, 2b-ii R2). A `--source testpattern` worker (the tests, hand checks) never touches the display or the lock. Cost if wrong: none.
- **R5 The "session open" marker.** A file `~/Library/Application Support/Farside/session-open`, mode 0600 in a 0700 folder, written when the first viewer is active, removed when the lock is confirmed (or lock-on-disconnect is off). Its content is `farside-session-v1\n` plus the identity `boot=<seconds> session=<login session number>`. A restarted worker locks at start only when the marker's identity equals the current one (same boot, same login). A marker from another boot or login is discarded without locking: the person who just logged in is authenticated. An unreadable identity (either side empty) counts as "same": the safe answer is to lock. The marker is cleared after the start-up lock attempt whatever its outcome, so a lock that cannot work cannot loop.
- **R6 An idle worker with no screen waits instead of ending, but only after the broker sent a policy.** If capture gives up (`Fatal`) while the last policy says no viewer, the worker logs once and looks again every 2 s. A worker that never received a policy (an old broker, the tests) and a worker with a viewer behave as before: they end, and the client is refused with "the screen of this computer cannot be captured right now". When a viewer becomes active the worker looks for the screen at once. Cost if wrong: one more timer.
- **R7 Lock on disconnect is a Mac-only behaviour** (spec 4.2, stricter than Linux). No Linux change, no new setting in the shared settings pages. Worker option `--lock-on-disconnect on|off` (default on) exists only as a recovery lever for the plist (SSH recovery route, gate C) and for hand tests. Cost if wrong: none.
- **R8 Lock confirmation is bounded.** After a lock request the guard reads the session state every 100 ms for at most 2.5 s per attempt. Three attempts when nobody waits (the delayed lock, the start-up lock), one attempt when the worker is ending (the broker gives a worker 5 s after `Stop` before SIGTERM; the worker also pauses 1 s before it exits). The lock method is the chain decided by Task 22.
- **R9 Labels.** Installed jobs: `io.github.westers.farside.console-host` (daemon) and `io.github.westers.farside.worker` (agent). The test label `io.github.westers.farside.worker.test` is untouched. The install script refuses to run while the test job is loaded.
- **R10 The worker agent lives in `/Library/LaunchAgents`** (root-owned; loads in every user's Aqua session at login, `LimitLoadToSessionType Aqua`), not in `~/Library/LaunchAgents`. Its log is `~/Library/Logs/Farside/worker.log` of the installing user, rendered into the plist (launchd does not expand `~`). The daemon's log is `/var/log/farside/console-host.log`.
- **R11 A failed lock is an error line, not a message to the client** (Decision D7). The spec says "reported to the client when one is still there". After a disconnect there is usually no client; a worker that ends with a client still connected has already sent that client its own refusal. A new report record would be a shared-code change. Cost if wrong: add one tagged `Error` record later.
- **R12 The broker's listen address, certificate and key are plist values** (Decisions D5, D6). The install script takes them from environment variables with the defaults Steve approves.

## Decisions for Steve

Nothing below is decided silently. The plan is written for the recommendation; each decision names the task that carries it out, so a different answer changes only that task.

**D1. Which way to lock.** Options: (a) the private `login` framework call `SACLockScreenImmediate`, with the synthesised Ctrl-Cmd-Q as a fallback; (b) only the synthesised Ctrl-Cmd-Q (public API, needs Accessibility, which the worker already needs). Spec 4.2 names both as candidates and says "not yet tested". **Recommendation:** decide after Task 22 reads the probe. If SAC works from the signed worker, use (a): it posts no key events, so it cannot disturb held keys, and the fallback covers a future macOS that removes the symbol. If SAC fails, (b) is the only way and there is nothing to decide. **Cost:** (a) depends on a private symbol that Apple may remove; (b) types into whatever has focus if the shortcut is remapped. Either is one constant in `MacScreenSession.cpp` (Task 27). **Decide before Task 27.**

**D2. Lock even when Steve sits at the Mac.** The spec says "always lock". If Steve is working at the Mac and the Hal client disconnects, the Mac locks under him. Options: (a) always lock, as the spec says; (b) skip the lock when there was local keyboard or mouse use in the last ten seconds. **Recommendation:** (a). (b) cannot be built reliably: the worker's own posted events count as hardware events in `CGEventSourceSecondsSinceLastEventType`, so "local activity" cannot be told from the client's own input. **Cost of (a):** Steve types his password once if he was at the Mac. Not built: (b).

**D3. Capture while nobody is connected.** Today the worker captures all day, so macOS shows its "screen is being observed" indicator all day, and the encoder runs with no viewer. Options: (a) keep that for step 3; (b) capture only while a viewer is connected (the indicator only then, and no idle encode). **Recommendation:** (a) now. (b) needs a probe that the broker tolerates a connected worker that never sends `Ready` until a client arrives (the Linux controller arms its 15 s ready deadline only when a client waits, which suggests it does, but nobody has run it). It is a good step 4 item. **Cost of (a):** the indicator and about one core of idle encode. R6 only keeps the worker from spinning when the display is asleep.

**D4. Where the services run from.** Options: (a) the build tree (`~/dev/farside-spike/m2/build/bin`), root daemon included; (b) copy the binaries and libraries into a root-owned folder now. **Recommendation:** (a) for step 3, with the test paths printed by the install script, and (b) in step 6 (the installer). Spec 5 forbids the root broker from loading user-writable libraries in the final product; today `farside-console-host` loads Homebrew's Qt, and `/opt/homebrew` belongs to `westers`. Steve already starts the broker by hand with `sudo` from the build tree, so (a) adds boot-time start, not new exposure. **Cost of (a):** until step 6 a user-level process could replace a binary that root runs at boot. Task 24 also proves whether a daemon can read the build tree at boot at all; if it cannot, (b) becomes necessary and Task 29 gets a copy step (stop and report).

**D5. The broker's listen address.** Options: (a) `0.0.0.0` (all interfaces; survives a DHCP change, works over a VPN); (b) the fixed `192.168.48.20`. **Recommendation:** (a). Spec 5: home network or VPN only, port 3391 never forwarded. **Cost:** (a) also listens on Wi-Fi and any other interface; (b) breaks silently when the address changes.

**D6. TLS certificate.** Options: (a) keep using the test certificate in `/private/var/root/farside-test/` (same fingerprint, the Hal client keeps trusting it, no new prompt); (b) a new one in `/Library/Application Support/Farside/`, created by the broker on first start (the client asks to trust it again). **Recommendation:** (a) for step 3; step 6 moves it. **Cost of (a):** the certificate lives in a folder named "test" until step 6.

**D7. Telling the client the lock failed.** Options: (a) error line in the worker log only, and one more try at the next worker start (R11); (b) a new tagged `Error` record (`lock-failed`) from worker to broker to client. **Recommendation:** (a). (b) is a shared-code change (endpoint, controller, `KRDPCTL-V2-CONTRACT.md`, the Sol suite) for a case that almost never has a client to tell. **Cost of (a):** the spec's "reported to the client when one is still there" is only met by the refusal the client already gets when capture fails.

**D8. After gate C: keep the services installed, or uninstall.** The build helper's `reload` and `farside-agent.sh` use the test label. With the services installed, `reload` would not unload the installed worker. Options: (a) uninstall at the end of Task 32 (one command), keep working as before, install again whenever remote access is wanted; (b) keep installed, and use `farside-services.sh uninstall`/`install` around builds until step 6 teaches the helper the new labels. **Recommendation:** (b), because the point of step 3 is a Mac that is reachable after any reboot; the helper change is step 6. **Cost of (b):** a rebuild needs `uninstall` first (or Steve accepts that a rebuild replaces the bundle under a running worker, which the helper rule forbids).

**D9. Merge.** Options: (a) after gate C and the Sol gate pass, fast-forward `macos-step3` into local `master` (no push, no tag; as 2b-ii did); (b) leave the branch for review. **Recommendation:** (a). **Cost:** none until pushed. Task 33 Step 8 runs only if Steve says yes.

**D10. The probe code.** The three probe tasks add throwaway code (`Step3Probe.cpp`, two scripts). Options: (a) remove all of it in Task 33; (b) keep `--step3-probe state` as a diagnostic. **Recommendation:** (a). **Cost:** none.

---
### Task 21: Baseline, starting state and the SSH recovery route

**Built and tested:** Hal (Linux sets), Mac (suite, read-only state). **No product code.** Numbering continues from 2b-ii (Tasks 11 to 20).

**Files:**
- Create (outside the repository): `/home/westers/dev/farside/evidence/2026-12-11-macos-step3/` with `baseline.md`, `mac-state-before.txt`, `live-results.md`.

**Interfaces:** none.

- [ ] **Step 1: Confirm the branch and the tree**

```bash
export W=/home/westers/dev/krdp/.work/macos-step3
git -C $W branch --show-current          # macos-step3
git -C $W log --oneline -1               # c12d16a0 Task 16b: detect revoked Accessibility with a short-lived probe child process
git -C $W status --short                 # nothing (untracked docs/issues files of the main checkout do not appear in a worktree)
mkdir -p /home/westers/dev/farside/evidence/2026-12-11-macos-step3
```

Expected: the three answers above. Anything else: stop and report.

- [ ] **Step 2: Linux baseline.** Run "the Linux sets" (Common commands). Write the two totals (unit, loopback) and the boundary line into `baseline.md`. Expected: unit 173 or more, all passing; loopback 15/15; `platform boundary: clean`.

- [ ] **Step 3: Mac baseline.** Sync and build and test on the Mac (helper `build` then `test`, or the unsigned block). Write the total into `baseline.md`. Expected: all pass (the 2b-ii suite plus `MacWorkerPermissionWatchTest`; the exact count is recorded here because the plan does not know it).

- [ ] **Step 4: Read the Mac's state (read-only) and save it.**

```bash
export MAC=westers@192.168.48.20
ssh -o BatchMode=yes $MAC 'sw_vers -productVersion; echo ---; pmset -g; echo ---; pmset -g assertions; echo ---; sysadminctl -screenLock status 2>&1; echo ---; launchctl print gui/501/io.github.westers.farside.worker.test 2>&1 | head -12; echo ---; ls -l /Library/LaunchDaemons /Library/LaunchAgents; echo ---; ioreg -n Root -d1 | grep -i IOConsoleLocked; sysctl kern.boottime; fdesetup status; echo ---; pgrep -lf "caffeinate|farside" ' \
  > /home/westers/dev/farside/evidence/2026-12-11-macos-step3/mac-state-before.txt 2>&1
```

Expected: macOS 27.2.1; `sleep 0`, `displaysleep 10`; FileVault On; no Farside file in the two Library folders; a `caffeinate` of Steve's may be listed (Task 23 needs it stopped; Task 21 only records it).

- [ ] **Step 5: Confirm the SSH recovery route and write the recovery table.** The agent checks the read-only route works without a prompt:

```bash
ssh -o BatchMode=yes -o ConnectTimeout=8 $MAC 'echo reachable; id -un'
```

Expected: `reachable` and `westers`. Then the agent writes this table into `baseline.md`, and **Steve** reads it and writes "recovery route confirmed" with the date in `live-results.md` before any task that changes the Mac's display, lock or services (Tasks 22 to 24 and 31 to 32):

| If this goes wrong | Recovery (Steve) |
|---|---|
| The Mac is locked and nothing from the client works | Steve types the Mac password at the Mac's own keyboard. |
| The Mac locks again by itself in a loop | `ssh westers@192.168.48.20`, then `launchctl bootout gui/501/io.github.westers.farside.worker` (stops the worker; nothing locks without it). Or reinstall with locking off: `sudo env FARSIDE_LOCK_ON_DISCONNECT=off ~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh install`. |
| The broker daemon misbehaves or holds port 3391 | `ssh -t westers@192.168.48.20 'sudo launchctl bootout system/io.github.westers.farside.console-host'`. |
| Anything about the installed services | `ssh -t westers@192.168.48.20 'sudo ~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh uninstall'` removes both jobs and both plists; the hand-loaded test route (`~/fa load`, broker with `sudo`) works as before. |
| The display stays on or off wrongly | Steve at the Mac. The agent reads who holds power assertions: `ssh -o BatchMode=yes $MAC 'pmset -g assertions'`. Steve stops a leftover hold with `pkill caffeinate` or by booting out the worker. |
| The Mac is rebooted and the desktop does not come up | Steve types the FileVault password at the Mac. Remote Login (ssh) is up as soon as the Mac has booted past that screen. |

- [ ] **Step 6: Clean up and report.** Nothing was created on the Mac. Report the two Linux totals, the Mac total, and any difference from the numbers above.

**Definition of Done:** [ ] baseline totals recorded; [ ] `mac-state-before.txt` saved; [ ] recovery table written and Steve's confirmation present in `live-results.md`; [ ] no background task left running; [ ] nothing committed (no code).

---

### Task 22: Probe A, the lock method

**Why a probe first.** Spec 4.2 says "the lock method is not yet tested" and names two candidates. This task runs both from the real signed worker, started the way launchd starts it (a one-shot `LaunchAgent` in the Aqua session), because a probe started from a Terminal gets other permissions and another parent (spec 7: "behaviour from a launchd agent differs from the probe app"). The probe code is throwaway (removed in Task 33).

**Built and tested:** Mac (build); the probes run live, **Steve** starts each. **Candidates and what is already known:**

| Candidate | Known so far |
|---|---|
| C1 `SACLockScreenImmediate` from `login.framework` (private, loaded with `dlopen`) | The framework folder exists on this Mac. The symbol is untested. Posts no key events. |
| C2 synthesised Ctrl-Cmd-Q with `CGEventPost` | Synthetic keys work (typing at the lock screen passed, 2b-ii gate B). Needs Accessibility (already granted). Types into whatever has focus. |
| C3 `pmset displaysleepnow` and let "require password" lock | Rejected: `sysadminctl -screenLock status` says the delay is 300 s, so the Mac stays unlocked for 5 minutes. |
| C4 `CGSession -suspend` (switch to the login window) | Rejected: the helper does not exist on this macOS, and the login window is stage 2. |
| C5 start the screen saver | Not probed: it locks only after the "require password" delay (as C3). |

**Files:**
- Create: `server/mac/Step3Probe.h`, `server/mac/Step3Probe.cpp`, `scripts/mac/step3-probe.sh`
- Modify: `server/mac/workermain.cpp` (one include, one line in `main`), `server/mac/CMakeLists.txt` (two lines)

**Interfaces:**
- Produces: `farside-worker --step3-probe <state|lock-sac|lock-keys|wake>` prints `probe: ...` lines to stdout and ends with `probe: done rc=<n>`. `scripts/mac/step3-probe.sh run <name>` runs it as a one-shot LaunchAgent and prints the log.

- [ ] **Step 1: Write the probe header**

Create `server/mac/Step3Probe.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway (plan 3, Tasks 22 and 23): removed in Task 33.
#pragma once

#include <cstring>

namespace KRdp
{
/** True when the command line is "--step3-probe <name>". The probe branch of main() runs before anything else starts. */
inline bool wantsStep3Probe(int argc, char **argv)
{
    return argc >= 3 && std::strcmp(argv[1], "--step3-probe") == 0;
}

/** Runs one probe and prints "probe: ..." lines. Returns the exit code. */
int runStep3Probe(const char *name);
}
```

- [ ] **Step 2: Write the probe**

Create `server/mac/Step3Probe.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway (plan 3, Tasks 22 and 23): removed in Task 33. Prints state and timings, never input or secrets.
#include "Step3Probe.h"

#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/pwr_mgt/IOPMLib.h>

#include <dlfcn.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#define SAY(...) \
    do { \
        std::printf("probe: " __VA_ARGS__); \
        std::printf("\n"); \
        std::fflush(stdout); \
    } while (0)

namespace KRdp
{
namespace
{
using Clock = std::chrono::steady_clock;

long long elapsedMs(Clock::time_point since)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
}

/** 1 locked, 0 not locked, -1 there is no session dictionary. A dictionary without the key is the unlocked case. */
int lockedState()
{
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (!session) return -1;
    int result = 0;
    const void *value = CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked"));
    if (value && CFGetTypeID(value) == CFBooleanGetTypeID() && CFBooleanGetValue(static_cast<CFBooleanRef>(value))) result = 1;
    CFRelease(session);
    return result;
}

int onlineDisplays()
{
    CGDirectDisplayID ids[16];
    uint32_t count = 0;
    if (CGGetOnlineDisplayList(16, ids, &count) != kCGErrorSuccess) return -1;
    return int(count);
}

bool mainDisplayAsleep()
{
    return CGDisplayIsAsleep(CGMainDisplayID());
}

void printState()
{
    SAY("locked=%d", lockedState());
    SAY("display-asleep=%d online-displays=%d", mainDisplayAsleep() ? 1 : 0, onlineDisplays());
    SAY("accessibility-trusted=%d", AXIsProcessTrusted() ? 1 : 0);
    timeval boot{};
    size_t size = sizeof(boot);
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (::sysctl(mib, 2, &boot, &size, nullptr, 0) == 0) SAY("boot-seconds=%lld", static_cast<long long>(boot.tv_sec));
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (!session) {
        SAY("session=none");
        return;
    }
    // Key names only (they say whether the login session number is there); the values are not printed.
    std::vector<const void *> keys(size_t(CFDictionaryGetCount(session)));
    CFDictionaryGetKeysAndValues(session, keys.data(), nullptr);
    for (const void *key : keys) {
        char name[160];
        if (CFGetTypeID(key) == CFStringGetTypeID() && CFStringGetCString(static_cast<CFStringRef>(key), name, sizeof(name), kCFStringEncodingUTF8)) {
            SAY("session-key=%s", name);
        }
    }
    CFRelease(session);
}

int waitForLock(int limitMs)
{
    const auto start = Clock::now();
    while (elapsedMs(start) < limitMs) {
        if (lockedState() == 1) {
            SAY("locked-after-ms=%lld", elapsedMs(start));
            return 0;
        }
        ::usleep(50 * 1000);
    }
    SAY("not-locked-after-ms=%lld", elapsedMs(start));
    return 5;
}

int lockWithSac()
{
    SAY("locked-before=%d", lockedState());
    void *library = ::dlopen("/System/Library/PrivateFrameworks/login.framework/login", RTLD_LAZY | RTLD_LOCAL);
    SAY("login-framework=%s", library ? "loaded" : "missing");
    using Function = void (*)();
    Function lock = library ? reinterpret_cast<Function>(::dlsym(library, "SACLockScreenImmediate")) : nullptr;
    SAY("SACLockScreenImmediate=%s", lock ? "found" : "missing");
    if (!lock) return 3;
    lock();
    return waitForLock(5000);
}

int lockWithKeys()
{
    if (lockedState() != 0) {
        SAY("refused: the Mac is locked or its state is unknown; not typing into it");
        return 4;
    }
    CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!source) {
        SAY("no event source");
        return 3;
    }
    struct Step {
        CGKeyCode code;
        bool down;
        CGEventFlags flags;
    };
    const CGEventFlags control = kCGEventFlagMaskControl;
    const CGEventFlags both = kCGEventFlagMaskControl | kCGEventFlagMaskCommand;
    // Control down, Command down, Q down and up, Command up, Control up (virtual key codes 0x3B, 0x37, 0x0C).
    const Step steps[] = {{0x3B, true, control}, {0x37, true, both}, {0x0C, true, both}, {0x0C, false, both}, {0x37, false, control}, {0x3B, false, 0}};
    CGEventRef events[6] = {};
    bool ok = true;
    for (int i = 0; i < 6; ++i) {
        events[i] = CGEventCreateKeyboardEvent(source, steps[i].code, steps[i].down);
        if (events[i]) CGEventSetFlags(events[i], steps[i].flags);
        else ok = false;
    }
    if (ok) {
        for (CGEventRef event : events) {
            CGEventPost(kCGHIDEventTap, event);
            ::usleep(10 * 1000);
        }
    }
    for (CGEventRef event : events) {
        if (event) CFRelease(event);
    }
    CFRelease(source);
    if (!ok) {
        SAY("could not create the key events");
        return 3;
    }
    return waitForLock(5000);
}

int wake()
{
    SAY("asleep-before=%d online-before=%d", mainDisplayAsleep() ? 1 : 0, onlineDisplays());
    IOPMAssertionID activity = kIOPMNullAssertionID;
    IOPMAssertionID display = kIOPMNullAssertionID;
    IOPMAssertionID system = kIOPMNullAssertionID;
    const IOReturn a = IOPMAssertionDeclareUserActivity(CFSTR("Farside step3 probe"), kIOPMUserActiveLocal, &activity);
    const IOReturn b = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn, CFSTR("Farside step3 probe"), &display);
    const IOReturn c = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn, CFSTR("Farside step3 probe"), &system);
    SAY("declare-activity=0x%x prevent-display-sleep=0x%x prevent-system-sleep=0x%x", unsigned(a), unsigned(b), unsigned(c));
    const auto start = Clock::now();
    bool awake = false;
    while (!awake && elapsedMs(start) < 10000) {
        const bool asleep = mainDisplayAsleep();
        const int online = onlineDisplays();
        SAY("t=%lld asleep=%d online=%d locked=%d", elapsedMs(start), asleep ? 1 : 0, online, lockedState());
        if (!asleep && online > 0) {
            awake = true;
            SAY("awake-after-ms=%lld", elapsedMs(start));
        } else {
            ::usleep(500 * 1000);
        }
    }
    if (!awake) SAY("never-awake-in-ms=%lld", elapsedMs(start));
    ::sleep(3);
    SAY("still-awake-3s-later=%d", (!mainDisplayAsleep() && onlineDisplays() > 0) ? 1 : 0);
    SAY("holding-15s: read pmset -g assertions now");
    ::sleep(15);
    if (b == kIOReturnSuccess) IOPMAssertionRelease(display);
    if (c == kIOReturnSuccess) IOPMAssertionRelease(system);
    if (a == kIOReturnSuccess) IOPMAssertionRelease(activity);
    SAY("released");
    return awake ? 0 : 5;
}
}

int runStep3Probe(const char *name)
{
    int result = 2;
    if (std::strcmp(name, "state") == 0) {
        printState();
        result = 0;
    } else if (std::strcmp(name, "lock-sac") == 0) {
        printState();
        result = lockWithSac();
    } else if (std::strcmp(name, "lock-keys") == 0) {
        printState();
        result = lockWithKeys();
    } else if (std::strcmp(name, "wake") == 0) {
        result = wake();
    } else {
        SAY("unknown probe %s", name);
    }
    SAY("done rc=%d", result);
    return result;
}
}
```

- [ ] **Step 3: Hook the probe into the worker and the build**

In `server/mac/workermain.cpp`: replace `#include "PlannedInputSink.h"` (once) with `#include "PlannedInputSink.h"\n#include "Step3Probe.h"` and replace the line `    if (KRdp::wantsAccessibilityProbe(argc, argv)) return KRdp::runAccessibilityProbe();` (once) with:

```cpp
    if (KRdp::wantsAccessibilityProbe(argc, argv)) return KRdp::runAccessibilityProbe();
    if (KRdp::wantsStep3Probe(argc, argv)) return KRdp::runStep3Probe(argv[2]); // throwaway, Task 33 removes it
```

In `server/mac/CMakeLists.txt` replace `add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)` (once) with:

```cmake
add_executable(farside-worker MACOSX_BUNDLE workermain.cpp Step3Probe.cpp)
target_link_libraries(farside-worker PRIVATE "-framework IOKit" "-framework ApplicationServices") # step 3 probe, Task 33 removes both lines' probe parts
```

- [ ] **Step 4: Write the one-shot runner**

Create `scripts/mac/step3-probe.sh` (mode 0755):

```bash
#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (plan 3, Tasks 22 and 23): removed in Task 33.
# STEVE runs this: it loads and unloads a one-shot LaunchAgent in his own session (launchctl is Steve-only).
#   step3-probe.sh run <state|lock-sac|lock-keys|wake>
# The worker bundle is started by launchd in the Aqua session, as the real worker will be, and prints "probe:" lines to the log.
set -euo pipefail

BASE="$HOME/dev/farside-spike/m2"
WORKER="${FARSIDE_WORKER:-$BASE/build/bin/farside-worker.app}"
LABEL="io.github.westers.farside.step3probe"
DOMAIN="gui/$(id -u)"
LOG="$BASE/logs/step3probe.log"
PLIST="$BASE/agent/$LABEL.plist"

usage() { echo "usage: $0 run <state|lock-sac|lock-keys|wake>" >&2; exit 2; }
[ "${1:-}" = run ] || usage
case "${2:-}" in state|lock-sac|lock-keys|wake) ;; *) usage ;; esac
NAME=$2
[ -d "$WORKER" ] || { echo "no worker bundle at $WORKER" >&2; exit 1; }

mkdir -p "$BASE/agent" "$BASE/logs"
chmod 700 "$BASE/logs"
: >"$LOG"
cat >"$PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$LABEL</string>
    <key>ProgramArguments</key>
    <array>
        <string>$WORKER/Contents/MacOS/farside-worker</string>
        <string>--step3-probe</string>
        <string>$NAME</string>
    </array>
    <key>LimitLoadToSessionType</key><string>Aqua</string>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><false/>
    <key>ProcessType</key><string>Interactive</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>$LOG</string>
    <key>StandardErrorPath</key><string>$LOG</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
</dict>
</plist>
EOF
plutil -lint "$PLIST"
launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null || true
launchctl bootstrap "$DOMAIN" "$PLIST"
for _ in $(seq 1 100); do
    grep -q '^probe: done' "$LOG" && break
    sleep 1
done
cat "$LOG"
launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null || true
grep -q '^probe: done' "$LOG" || { echo "the probe did not finish in 100 s" >&2; exit 1; }
```

- [ ] **Step 5: Build (agent, through the helper) and check the bundle**

```bash
export W=/home/westers/dev/krdp/.work/macos-step3 MAC=westers@192.168.48.20
export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX
chmod +x $W/scripts/mac/step3-probe.sh
rsync -a --exclude '/.git' --exclude '/build' --exclude '/.deps' --exclude '/.work' -e 'ssh -o BatchMode=yes' $W/ $MAC:dev/farside-spike/m2/src/
$W/scripts/mac/farside-build-request.sh build
ssh -o BatchMode=yes $MAC 'codesign --verify --strict ~/dev/farside-spike/m2/build/bin/farside-worker.app && echo signed-ok; ~/dev/farside-spike/m2/build/bin/farside-worker.app/Contents/MacOS/farside-worker --step3-probe state'
```

Expected: the build is clean and `signed-ok` prints. The last command runs the read-only `state` probe from the ssh session: it prints `probe: session=none` or a locked value and `probe: done rc=0` (an ssh session has no window server, so the values are not the real ones; it only shows the binary runs). If the helper is not running, stop: "Steve starts `~/farside-build-helper.sh`".

- [ ] **Step 6: Steve runs `state`, then the three lock probes.** **Steve**, on the Mac (Terminal at the Mac, or `ssh westers@192.168.48.20` from Hal), with the Mac unlocked and its display on, one command at a time. After each, he tells the agent "done", and the agent reads the log (`ssh -o BatchMode=yes $MAC 'cat ~/dev/farside-spike/m2/logs/step3probe.log'`) and records it in `live-results.md` before the next command:

```bash
S=~/dev/farside-spike/m2/src/scripts/mac/step3-probe.sh
$S run state          # P-A1: read only. Records the session key names.
$S run lock-sac       # P-A2: the Mac must lock. Steve unlocks it at the keyboard afterwards.
$S run lock-keys      # P-A3: only when the Mac is unlocked again; the Mac must lock. Steve unlocks it.
$S run lock-sac       # P-A4: run this while the Mac is ALREADY locked (over ssh from Hal). Calling lock on a locked screen must be harmless.
```

For P-A4 the Mac is locked by Steve first (Control-Command-Q at the keyboard), the command is run over ssh, and Steve unlocks at the keyboard afterwards. The agent also reads `ioreg -n Root -d1 | grep -i IOConsoleLocked` (read-only) right after each run and records it.

- [ ] **Step 7: Verdict (agent writes it, Steve reads it).** Fill this table from the four logs. `locked-after-ms` is the number the probe printed.

| Observation | Verdict | What happens next |
|---|---|---|
| P-A2: `SACLockScreenImmediate=found`, `locked-after-ms` at most 3000, and P-A4 left the Mac locked with no error | **SAC works** | Task 27 uses the chain [SAC, keys] (Decision D1 option a). Steve confirms D1. |
| P-A2: symbol missing or not locked in 5 s, and P-A3 locked within 3000 ms | **Keys only** | Task 27 uses [keys]. D1 is moot. Record that the shortcut must stay at its default. |
| Both lock within 3000 ms | **Both work** | Chain [SAC, keys]; Steve decides D1 (a) or (b) now. |
| Neither locks, or either needs more than 3000 ms | **STOP** | Do not build Tasks 25 to 29's lock part. Report to the controller with the four logs and `state` output. Candidates C3 to C5 are rejected by the facts above; a new candidate needs Steve. |
| `session-key=` lines do not include `kCGSSessionIDKey` | **Note** | Task 27's `identity()` uses the key it finds (the log lists the names). If no key carries the login session number, R5's identity is the boot time alone (a worker restarted after a logout and login would then lock; record it as a known limit). |

If P-A3 shows keys typed into another window (the Mac did not lock and something received `q`), say so: that is a "keys" failure.

**Definition of Done:** [ ] code builds signed; [ ] four probe logs and the verdict table in `live-results.md`; [ ] Steve confirmed D1 (or it is moot); [ ] the Mac is unlocked and Steve's screen is as before; [ ] no background task left by the agent (the helper is Steve's); [ ] committed (probe code is committed on the branch so Task 23 builds from it; Task 33 removes it):

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add server/mac/Step3Probe.h server/mac/Step3Probe.cpp scripts/mac/step3-probe.sh server/mac/workermain.cpp server/mac/CMakeLists.txt
git commit -m "mac step 3: throwaway probe for the lock method (removed before merge)" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 23: Probe B, wake and keep-awake from the worker's own identity

**Why.** The spike woke a locked, black display in about 3 s, but with an ad hoc probe app. The product worker is signed with the self-made identity and hardened. This probe makes sure the same calls work from it, in the two cases that matter (display asleep and unlocked, display asleep and locked), and that the assertions are really released afterwards. It uses code already built in Task 22 (`wake`). No new code.

**Built and tested:** Mac, live; **Steve** runs every command that changes display or power state.

**Files:** none. **Interfaces:** none.

- [ ] **Step 1: Steve stops the `caffeinate` of 2b-ii.** A running `caffeinate` holds the display awake and would hide every result.

```bash
pkill -x caffeinate
```

The agent then reads `ssh -o BatchMode=yes $MAC 'pmset -g assertions | grep -i caffeinate; echo rc=$?'`. Expected: no caffeinate line (`rc=1`). Steve's note: the display now sleeps after 10 minutes of no input, as usual.

- [ ] **Step 2: W1, display asleep, screen unlocked.** **Steve:** at the Mac, `pmset displaysleepnow` (the monitor goes dark), wait 3 seconds, then from Hal over ssh:

```bash
~/dev/farside-spike/m2/src/scripts/mac/step3-probe.sh run wake
```

During the 15-second hold the agent samples twice, 5 seconds apart (read-only):

```bash
ssh -o BatchMode=yes $MAC 'pmset -g assertions | grep -i "Farside step3"'
```

Expected in the log: `awake-after-ms` at most 5000, `still-awake-3s-later=1`, `declare-activity=0x0 prevent-display-sleep=0x0 prevent-system-sleep=0x0`, the monitor lit (Steve says so). The two samples show `PreventUserIdleDisplaySleep` and `PreventUserIdleSystemSleep` named "Farside step3 probe". After the run, one more sample shows none.

- [ ] **Step 3: W2, display asleep and the screen locked (the case the product contract names).** **Steve:** lock the Mac (Control-Command-Q at the keyboard), then `pmset displaysleepnow`, wait 3 seconds, then run the same `wake` probe over ssh. Same samples. Steve unlocks at the keyboard afterwards. Expected: the same numbers; the log's `t=...` lines show `locked=1` throughout.

- [ ] **Step 4: Read what the signals did.** From the `t=` lines the agent notes which signal flipped first: `asleep` (the main display's flag) or `online` (the count of online displays), and whether the two agree with what Steve saw on the monitor. This decides how Task 27 reads "is the display asleep".

- [ ] **Step 5: Verdict.**

| Observation | Verdict | What happens next |
|---|---|---|
| W1 and W2: `awake-after-ms` at most 5000, no assertion left after the run | **PASS** | Continue. |
| `awake-after-ms` between 5000 and 10000 | **SLOW, accepted** | Record the number. The capture supervisor's retry budget is about 17 s (0.5+1+2+4+5+5 s), which still covers it; Task 28's test `aViewerWakesTheIdleWorkerAtOnce` keeps that budget in mind. |
| `never-awake-in-ms=10000` in W1 or W2 | **STOP** | Do not build the wake part. Report the log. Compare with the spike's `unlock.m` calls; the difference is the hardened worker or the LaunchAgent session. Steve decides the next step. |
| An assertion named "Farside step3 probe" is still listed after the probe ended | **STOP** | A leak in the model of how the worker will release. Report. |
| The `asleep` flag stays 1 while the monitor is lit (or the reverse) | **Note** | Task 27 then defines `displayAsleep()` as "no online display, or the flag says asleep", and Task 27's smoke test records both numbers. If both signals disagree with the monitor, STOP and report. |

**Definition of Done:** [ ] W1 and W2 logs and the three assertion samples in `live-results.md`; [ ] the verdict; [ ] no assertion left (`pmset -g assertions` read after, recorded); [ ] the Mac is unlocked, its display awake; [ ] the agent changed no power setting; [ ] no background task left running.

---

### Task 24: Probe C, launchd at boot and at login

**Why.** Two facts decide the whole services design and cannot be read from files: (1) can a `LaunchDaemon` start at boot on this FileVault Mac and run the broker binary from the build tree with Homebrew's Qt (spec 5 forbids this for the final product; Decision D4 accepts it for step 3 only if it works), and when does the Mac's LAN address and the console user exist relative to that start; (2) does a `LaunchAgent` in `/Library/LaunchAgents` with `LimitLoadToSessionType Aqua` start by itself after every login. This probe uses no Farside daemon logic: two throwaway plists run a shell script that only writes facts to a log.

**Files:**
- Create: `scripts/mac/step3-launchd-probe.sh`

**Interfaces:**
- Produces: `step3-launchd-probe.sh install|remove` (**Steve**, `sudo`) and `report` (read-only, the agent). Daemon log: `/var/log/farside-probe/boot.log` (root writes, everyone reads). Agent log: `~/dev/farside-spike/m2/logs/login-probe.log`.

- [ ] **Step 1: Write the probe script**

Create `scripts/mac/step3-launchd-probe.sh` (mode 0755):

```bash
#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Throwaway (plan 3, Task 24): removed in Task 33. Writes facts about launchd start-up to logs; starts no Farside program
# except `farside-console-host --help` (it prints the option list and exits).
#   sudo step3-launchd-probe.sh install     STEVE: installs a probe LaunchDaemon and a probe LaunchAgent
#   sudo step3-launchd-probe.sh remove      STEVE: removes both
#   step3-launchd-probe.sh report           safe for an agent: prints both logs
#   step3-launchd-probe.sh boot|login       what the two jobs run (not for hand use)
set -uo pipefail

SELF="$(cd "$(dirname "$0")" && pwd)/$(basename "$0")"
BUILD="/Users/westers/dev/farside-spike/m2/build/bin"
HOST="$BUILD/farside-console-host"
WORKER_BIN="$BUILD/farside-worker.app/Contents/MacOS/farside-worker"
DLABEL="io.github.westers.farside.probe-boot"
ALABEL="io.github.westers.farside.probe-login"
DPLIST="/Library/LaunchDaemons/$DLABEL.plist"
APLIST="/Library/LaunchAgents/$ALABEL.plist"
DLOG="/var/log/farside-probe/boot.log"
ALOG="/Users/westers/dev/farside-spike/m2/logs/login-probe.log"

boot() {
    # Six samples, 20 s apart: when do the LAN address and the console user appear?
    for i in 1 2 3 4 5 6; do
        {
            echo "== $(date -u +%FT%TZ) boot-probe sample $i uid=$(id -u) boottime=$(sysctl -n kern.boottime | tr -d '{},')"
            echo "console-user=$(scutil <<<'show State:/Users/ConsoleUser' | awk '/Name :/{print $3}')"
            echo "lan-address=$(ipconfig getifaddr en0 2>/dev/null || echo none)"
            echo "host-binary-readable=$([ -r "$HOST" ] && echo yes || echo no)"
            echo "worker-binary-readable=$([ -r "$WORKER_BIN" ] && echo yes || echo no)"
            if [ "$i" = 1 ]; then
                "$HOST" --help >/dev/null 2>&1
                echo "host-help-exit=$?"
                echo "test-cert-dir=$(ls -ld /private/var/root/farside-test 2>&1 | awk '{print $1, $3}')"
            fi
        } >>"$DLOG" 2>&1
        [ "$i" = 6 ] || sleep 20
    done
}

login() {
    {
        echo "== $(date -u +%FT%TZ) login-probe uid=$(id -u) manager=$(launchctl managername 2>&1)"
        "$WORKER_BIN" --step3-probe state 2>&1
    } >>"$ALOG" 2>&1
}

plist() { # <label> <type: daemon|agent>
    cat <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>$1</string>
    <key>ProgramArguments</key>
    <array><string>/bin/bash</string><string>$SELF</string><string>$([ "$2" = daemon ] && echo boot || echo login)</string></array>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><false/>
$([ "$2" = agent ] && echo '    <key>LimitLoadToSessionType</key><string>Aqua</string>')
</dict>
</plist>
EOF
}

case "${1:-}" in
    boot) boot ;;
    login) login ;;
    install)
        [ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
        mkdir -p /var/log/farside-probe && chmod 755 /var/log/farside-probe
        mkdir -p "$(dirname "$ALOG")"
        plist "$DLABEL" daemon >"$DPLIST"; plist "$ALABEL" agent >"$APLIST"
        chown root:wheel "$DPLIST" "$APLIST"; chmod 644 "$DPLIST" "$APLIST"
        plutil -lint "$DPLIST" "$APLIST"
        echo "installed. Log out and in once, then restart the Mac once; the jobs load by themselves."
        ;;
    remove)
        [ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
        launchctl bootout "system/$DLABEL" 2>/dev/null || true
        launchctl bootout "gui/501/$ALABEL" 2>/dev/null || true
        rm -f -- "$DPLIST" "$APLIST"
        echo "removed. Logs stay: /var/log/farside-probe and $ALOG"
        ;;
    report)
        echo "--- daemon log $DLOG"; cat "$DLOG" 2>&1
        echo "--- agent log $ALOG"; cat "$ALOG" 2>&1
        ;;
    *) echo "usage: $0 install|remove|report" >&2; exit 2 ;;
esac
```

- [ ] **Step 2: Sync and check the script (agent).**

```bash
export W=/home/westers/dev/krdp/.work/macos-step3 MAC=westers@192.168.48.20
chmod +x $W/scripts/mac/step3-launchd-probe.sh
bash -n $W/scripts/mac/step3-launchd-probe.sh && echo syntax-ok
rsync -a --exclude '/.git' --exclude '/build' --exclude '/.deps' --exclude '/.work' -e 'ssh -o BatchMode=yes' $W/ $MAC:dev/farside-spike/m2/src/
ssh -o BatchMode=yes $MAC 'bash -n ~/dev/farside-spike/m2/src/scripts/mac/step3-launchd-probe.sh && echo mac-syntax-ok'
```

Expected: `syntax-ok`, `mac-syntax-ok`. The script's `BUILD` path is the Mac's build tree (fixed for this one user, as `farside-agent.sh` is).

- [ ] **Step 3: Install, logout and login (Steve).** **Steve**, at the Mac:

```bash
sudo ~/dev/farside-spike/m2/src/scripts/mac/step3-launchd-probe.sh install
```

Then log out (Apple menu) and log in again. The agent waits for Steve's "logged in again", then reads (read-only): `ssh -o BatchMode=yes $MAC '~/dev/farside-spike/m2/src/scripts/mac/step3-launchd-probe.sh report'`. Expected after the first login: the agent log has one new block with `manager=Aqua` and the `probe: state` lines. The daemon log is empty (a daemon loaded from `/Library/LaunchDaemons` starts only at boot; the install did not bootstrap it).

- [ ] **Step 4: Reboot (Steve).** **Steve** restarts the Mac from the Apple menu, types the FileVault password at the Mac, and waits for the desktop. Then the agent reports again (same command). Wait 2 minutes first: the daemon takes six samples 20 s apart.

- [ ] **Step 5: Verdict.**

| Observation | Verdict | What happens next |
|---|---|---|
| `boot.log`: samples exist for this boot (its `boottime` is the new one), `host-help-exit=0`, `host-binary-readable=yes`, `worker-binary-readable=yes` | **Daemon from the build tree works at boot** | Decision D4 (a) is possible. Continue. |
| `host-help-exit` not 0 (for example 134 or a `dyld` message), or `host-binary-readable=no` | **STOP** | The daemon cannot start the broker from the build tree at boot (Homebrew path, library search, or the user volume is not readable that early). Task 29 would need a copy of the binaries and libraries into a root-owned folder: that is D4 (b) and a bigger task. Report with `boot.log`. |
| First sample `console-user` is empty or `loginwindow` and a later sample shows `westers` | **Normal** | The daemon starts before login, as designed; the broker must tolerate "nobody logged in" (it does: `MacConsoleSeat::sessionsFor` returns no session). |
| `lan-address=none` in the first samples and a real address later | **Note** | A broker bound to the fixed address (D5 option b) would fail to start at boot and be restarted by `KeepAlive`; `0.0.0.0` (D5 option a) is unaffected. Strengthens D5 (a). Record the seconds after boot when the address appeared. |
| `login-probe.log` has one block per login with `manager=Aqua`, including the one after the reboot, and `locked=0` | **Agent loads by itself** | Continue. |
| `login-probe.log` lacks the block after a login | **STOP** | A `/Library/LaunchAgents` plist did not load. Check the plist ownership (`ls -l`) and `launchctl print gui/501/io.github.westers.farside.probe-login`; report. |
| `session-key=` list differs between the two logins | **Note** | The identity uses boot time and the session number; they must differ between logins and stay equal inside one login. Record. |

- [ ] **Step 6: Remove the probe jobs (Steve).** `sudo ~/dev/farside-spike/m2/src/scripts/mac/step3-launchd-probe.sh remove`. The agent then confirms `ls -l /Library/LaunchDaemons /Library/LaunchAgents` shows no probe file (read-only). The two logs stay as evidence; the agent copies them into the evidence folder (`scp`, then does not delete the Mac copies: they are small and in the spike folder).

**Definition of Done:** [ ] boot and login logs and the verdict in `live-results.md`; [ ] probe jobs removed and confirmed; [ ] Steve's Mac is at the desktop, unlocked; [ ] no background task left by the agent; [ ] committed:

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add scripts/mac/step3-launchd-probe.sh
git commit -m "mac step 3: throwaway probe for launchd at boot and login (removed before merge)" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---
### Task 25: The three seams and the session marker file

**Built and tested:** Hal (pure unit test, compiled from source) and Mac (same test). **Untested after it:** every real macOS call (Task 27) and every use by the worker (Task 28).

**Files:**
- Create: `server/mac/DisplayPower.h`, `server/mac/ScreenSession.h`, `server/mac/SessionMarker.h`, `server/mac/FileSessionMarker.h`, `server/mac/FileSessionMarker.cpp`
- Create: `autotests/MacFileSessionMarkerTest.cpp`
- Modify: `autotests/CMakeLists.txt` (one block, Linux registration), `autotests/MacTests.cmake` (one line), `autotests/TestLabels.cmake` (one word)

**Interfaces:**
- Produces (all in `namespace KRdp`):
  - `class DisplayPower { virtual bool wake() = 0; virtual bool holdAwake() = 0; virtual void releaseAwake() = 0; virtual std::optional<bool> displayAsleep() const = 0; }`
  - `class ScreenSession { virtual std::optional<bool> isLocked() const = 0; virtual bool requestLock() = 0; virtual QByteArray identity() const = 0; }`
  - `class SessionMarker { virtual std::optional<QByteArray> read() const = 0; virtual bool write(const QByteArray &identity) = 0; virtual void clear() = 0; }`
  - `class FileSessionMarker final : public SessionMarker { explicit FileSessionMarker(QString path); }`

- [ ] **Step 1: Write the three interface headers**

Create `server/mac/DisplayPower.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <optional>

namespace KRdp
{
/**
 * What the worker asks of the Mac's power management (Ruling R2 of plan 3). One hold at a time; every call is safe to
 * repeat. The real one is MacDisplayPower (IOKit assertions); tests use a fake.
 */
class DisplayPower
{
public:
    virtual ~DisplayPower() = default;
    /** Wakes a sleeping display: the "someone is at the Mac" signal. False when macOS refused. */
    virtual bool wake() = 0;
    /** Keeps the display and the system awake until releaseAwake(). Asking again while held does nothing. False when refused. */
    virtual bool holdAwake() = 0;
    /** Drops the hold. Safe when nothing is held. */
    virtual void releaseAwake() = 0;
    /** Whether the main display is asleep now; none when that cannot be told. */
    virtual std::optional<bool> displayAsleep() const = 0;
};
}
```

Create `server/mac/ScreenSession.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>

#include <optional>

namespace KRdp
{
/** What the worker needs to know and do about the Mac's screen lock. The real one is MacScreenSession; tests use a fake. */
class ScreenSession
{
public:
    virtual ~ScreenSession() = default;
    /** Whether the screen is locked now; none when the session state cannot be read. */
    virtual std::optional<bool> isLocked() const = 0;
    /**
     * Asks macOS to lock the screen. True when a method accepted the request; that says nothing about the lock itself
     * (the caller reads isLocked() to confirm). Two calls in a row may use different methods.
     */
    virtual bool requestLock() = 0;
    /** Which boot and which login this is (Ruling R5): different after a reboot and after a logout and login. Empty when unknown. */
    virtual QByteArray identity() const = 0;
};
}
```

Create `server/mac/SessionMarker.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>

#include <optional>

namespace KRdp
{
/** The note that says "a session is open": written when the first viewer is active, removed when the lock is confirmed (Ruling R5). */
class SessionMarker
{
public:
    virtual ~SessionMarker() = default;
    /** The identity the marker holds (possibly empty); none when there is no valid marker. */
    virtual std::optional<QByteArray> read() const = 0;
    /** Replaces the marker. False when it cannot be written. */
    virtual bool write(const QByteArray &identity) = 0;
    /** Removes the marker. Safe when there is none. */
    virtual void clear() = 0;
};
}
```

- [ ] **Step 2: Write the failing test**

Create `autotests/MacFileSessionMarkerTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

#include "FileSessionMarker.h"

using namespace KRdp;

namespace
{
mode_t modeOf(const QString &path)
{
    struct stat info{};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? mode_t(info.st_mode & 0777) : mode_t(-1);
}

/** A file written by hand, with the permissions given: the marker's own writer is not used, so the test controls every byte. */
void writeRaw(const QString &path, const QByteArray &bytes, QFileDevice::Permissions permissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(bytes);
    file.close();
    QVERIFY(file.setPermissions(permissions));
}

const QByteArray Magic = QByteArrayLiteral("farside-session-v1\n");
}

class MacFileSessionMarkerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void noFileIsNoMarker()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(!marker.read().has_value());
    }

    void writeThenReadReturnsTheIdentity()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(marker.write(QByteArrayLiteral("boot=5 session=7")));
        QCOMPARE(marker.read().value_or(QByteArray("none")), QByteArrayLiteral("boot=5 session=7"));
    }

    void anEmptyIdentityIsStillAMarker()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(marker.write(QByteArray()));
        const auto read = marker.read();
        QVERIFY(read.has_value());
        QVERIFY(read->isEmpty());
    }

    void writeReplacesTheOldMarker()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(marker.write(QByteArrayLiteral("first")));
        QVERIFY(marker.write(QByteArrayLiteral("second")));
        QCOMPARE(marker.read().value_or(QByteArray("none")), QByteArrayLiteral("second"));
        QVERIFY(!QFileInfo::exists(directory.filePath(QStringLiteral("Farside/session-open.tmp")))); // no temporary file is left
    }

    void clearRemovesTheMarkerAndIsQuietWhenThereIsNone()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        marker.clear(); // nothing there yet
        QVERIFY(marker.write(QByteArrayLiteral("x")));
        marker.clear();
        QVERIFY(!marker.read().has_value());
        marker.clear();
    }

    void theFileAndItsFolderArePrivate()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        FileSessionMarker marker(path);
        QVERIFY(marker.write(QByteArrayLiteral("x")));
        QCOMPARE(modeOf(path), mode_t(0600));
        QCOMPARE(modeOf(directory.filePath(QStringLiteral("Farside"))), mode_t(0700));
    }

    void garbageIsNotAMarker()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        writeRaw(path, QByteArrayLiteral("hello"));
        QVERIFY(!FileSessionMarker(path).read().has_value());
    }

    void anOversizedFileIsNotAMarker()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        writeRaw(path, Magic + QByteArray(600, 'x'));
        QVERIFY(!FileSessionMarker(path).read().has_value());
    }

    void aFileOthersCanReadIsNotAMarker()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        writeRaw(path, Magic + QByteArrayLiteral("boot=5 session=7"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        QVERIFY(!FileSessionMarker(path).read().has_value()); // a marker somebody else could have written or altered
    }

    void aSymlinkIsNeverFollowed()
    {
        QTemporaryDir directory;
        const QString target = directory.filePath(QStringLiteral("elsewhere"));
        writeRaw(target, Magic + QByteArrayLiteral("boot=1 session=1"));
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        QDir().mkpath(directory.filePath(QStringLiteral("Farside")));
        QVERIFY(QFile::link(target, path));
        FileSessionMarker marker(path);
        QVERIFY(!marker.read().has_value()); // not followed on read
        QVERIFY(marker.write(QByteArrayLiteral("boot=9 session=9")));
        QVERIFY(!QFileInfo(path).isSymLink()); // the link itself was replaced
        QFile untouched(target);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), Magic + QByteArrayLiteral("boot=1 session=1")); // and what it pointed to was not written
    }

    void anOverlongIdentityIsRefused()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        FileSessionMarker marker(path);
        QVERIFY(!marker.write(QByteArray(300, 'x')));
        QVERIFY(!QFileInfo::exists(path));
    }
};

QTEST_GUILESS_MAIN(MacFileSessionMarkerTest)
#include "MacFileSessionMarkerTest.moc"
```

- [ ] **Step 3: Register the test (Linux and Mac) and see it fail**

In `autotests/CMakeLists.txt` replace the line `set_tests_properties(MacPlannedInputSinkTest PROPERTIES TIMEOUT 60)` (once) with:

```cmake
set_tests_properties(MacPlannedInputSinkTest PROPERTIES TIMEOUT 60)

# macOS wake and lock (plan 3): the marker file and the guard are plain C++ with fakes, so their tests also run here.
add_executable(MacFileSessionMarkerTest MacFileSessionMarkerTest.cpp ${CMAKE_SOURCE_DIR}/server/mac/FileSessionMarker.cpp)
target_include_directories(MacFileSessionMarkerTest PRIVATE ${CMAKE_SOURCE_DIR}/server/mac)
target_link_libraries(MacFileSessionMarkerTest PRIVATE Qt6::Test Qt6::Core)
add_test(NAME MacFileSessionMarkerTest COMMAND MacFileSessionMarkerTest)
set_tests_properties(MacFileSessionMarkerTest PROPERTIES TIMEOUT 60)
```

In `autotests/MacTests.cmake` replace the line `krdp_mac_test(MacWorkerInputTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)` (once) with:

```cmake
krdp_mac_test(MacWorkerInputTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
# macOS wake and lock (plan 3).
krdp_mac_test(MacFileSessionMarkerTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/FileSessionMarker.cpp)
```

In `autotests/TestLabels.cmake` replace `MacInputSourceChoiceTest MacPermissionsLogicTest` (once) with `MacInputSourceChoiceTest MacPermissionsLogicTest MacFileSessionMarkerTest`.

Build on Hal (configure once more, then the single target). Expected: **FAIL to build**, "FileSessionMarker.h: No such file".

```bash
export W=/home/westers/dev/krdp/.work/macos-step3 P=/home/westers/dev/krdp/.work/macos-server/.deps/kpipewire
cmake -S $W -B $W/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON -DBUILD_PLASMA_SESSION=ON -DCMAKE_PREFIX_PATH=$P -DKPipeWire_DIR=$P/lib/x86_64-linux-gnu/cmake/KPipeWire
TMPDIR=/var/tmp nice -n 19 cmake --build $W/build --target MacFileSessionMarkerTest 2>&1 | tail -n 5
```

- [ ] **Step 4: Write the marker**

Create `server/mac/FileSessionMarker.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include "SessionMarker.h"

namespace KRdp
{
/**
 * The marker as a file (Ruling R5): `farside-session-v1\n` followed by the identity. Written through a temporary file and a
 * rename, mode 0600 in a folder it creates with mode 0700. Read with O_NOFOLLOW; a file that is not a regular file of this user
 * with no group or other permission bits, larger than 512 bytes, or without the first line is not a marker.
 */
class FileSessionMarker final : public SessionMarker
{
public:
    explicit FileSessionMarker(QString path);
    std::optional<QByteArray> read() const override;
    bool write(const QByteArray &identity) override;
    void clear() override;

private:
    QString m_path;
};
}
```

Create `server/mac/FileSessionMarker.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "FileSessionMarker.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace KRdp
{
namespace
{
constexpr qint64 MaxFileBytes = 512;
constexpr qsizetype MaxIdentityBytes = 256;

const QByteArray &magic()
{
    static const QByteArray line = QByteArrayLiteral("farside-session-v1\n");
    return line;
}

bool writeAll(int descriptor, const QByteArray &bytes)
{
    qsizetype done = 0;
    while (done < bytes.size()) {
        const ssize_t wrote = ::write(descriptor, bytes.constData() + done, size_t(bytes.size() - done));
        if (wrote <= 0) return false;
        done += qsizetype(wrote);
    }
    return true;
}
}

FileSessionMarker::FileSessionMarker(QString path)
    : m_path(std::move(path))
{
}

std::optional<QByteArray> FileSessionMarker::read() const
{
    const QByteArray path = QFile::encodeName(m_path);
    const int descriptor = ::open(path.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC); // a symlink fails here (ELOOP)
    if (descriptor < 0) return std::nullopt;
    struct stat info{};
    QByteArray content;
    bool ok = ::fstat(descriptor, &info) == 0 && S_ISREG(info.st_mode) && info.st_uid == ::geteuid() && (info.st_mode & 077) == 0
        && info.st_size <= MaxFileBytes;
    if (ok) {
        content.resize(qsizetype(info.st_size));
        qsizetype done = 0;
        while (ok && done < content.size()) {
            const ssize_t got = ::read(descriptor, content.data() + done, size_t(content.size() - done));
            if (got <= 0) ok = false;
            else done += qsizetype(got);
        }
    }
    ::close(descriptor);
    if (!ok || !content.startsWith(magic())) return std::nullopt;
    return content.mid(magic().size());
}

bool FileSessionMarker::write(const QByteArray &identity)
{
    if (identity.size() > MaxIdentityBytes) return false;
    const QString folder = QFileInfo(m_path).absolutePath();
    if (!QFileInfo::exists(folder)) {
        if (!QDir().mkpath(folder)) return false;
        ::chmod(QFile::encodeName(folder).constData(), 0700);
    }
    const QByteArray target = QFile::encodeName(m_path);
    const QByteArray temporary = target + ".tmp";
    ::unlink(temporary.constData());
    const int descriptor = ::open(temporary.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (descriptor < 0) return false;
    bool ok = writeAll(descriptor, magic() + identity) && ::fsync(descriptor) == 0;
    ok = (::close(descriptor) == 0) && ok;
    if (ok) ok = ::rename(temporary.constData(), target.constData()) == 0; // replaces a symlink at the target, never follows it
    if (!ok) ::unlink(temporary.constData());
    return ok;
}

void FileSessionMarker::clear()
{
    ::unlink(QFile::encodeName(m_path).constData());
}
}
```

- [ ] **Step 5: Run the test on Hal.**

```bash
TMPDIR=/var/tmp nice -n 19 cmake --build $W/build --target MacFileSessionMarkerTest 2>&1 | tail -n 3
TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen ctest --test-dir $W/build -R '^MacFileSessionMarkerTest$' --output-on-failure
```

Expected: PASS, 11 test functions. The run takes under a second.

- [ ] **Step 6: Run it on the Mac** (sync, then the one test: unsigned block with `-R '^MacFileSessionMarkerTest$'`). Expected: PASS, same count.

- [ ] **Step 7: Commit.**

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add server/mac/DisplayPower.h server/mac/ScreenSession.h server/mac/SessionMarker.h server/mac/FileSessionMarker.h server/mac/FileSessionMarker.cpp autotests/MacFileSessionMarkerTest.cpp autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac step 3: the power, screen-session and marker seams, and the private session marker file" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacFileSessionMarkerTest` 11/11 on Hal and on the Mac; [ ] Linux unit set 174 (one more than the baseline), loopback unchanged; [ ] committed; [ ] no background task left running.

---

### Task 26: SessionGuard, the wake and lock decisions

**Built and tested:** Hal and Mac (pure unit test with fakes). **Untested after it:** the worker using it (Task 28), the real macOS calls (Task 27), the live behaviour (gate C).

**Files:**
- Create: `server/mac/SessionGuard.h`, `server/mac/SessionGuard.cpp`
- Create: `autotests/MacSessionFakes.h`, `autotests/MacSessionGuardTest.cpp`
- Modify: `autotests/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 25 `DisplayPower`, `ScreenSession`, `SessionMarker`.
- Produces (namespace `KRdp`):
  - `struct SessionGuardOptions { bool lockOnDisconnect = true; int lockDelayMs = 1000; int confirmPollMs = 100; int confirmTimeoutMs = 2500; int attempts = 3; int rewakeMs = 2000; };`
  - `class SessionGuard : public QObject` with `using Options = SessionGuardOptions;`, constructor `SessionGuard(std::shared_ptr<DisplayPower>, std::shared_ptr<ScreenSession>, std::unique_ptr<SessionMarker>, const Options & = Options(), QObject *parent = nullptr)`; `void setViewerPolicy(bool active, bool wakeEnabled)`; `void recoverFromCrash()`; `void ending(std::function<void()> done)`; `bool viewerActive() const`; `bool holdingAwake() const`; `bool sessionOpen() const`; signals `void locked()` and `void lockFailed(const QString &reason)`.
  - Test helpers in namespace `KRdpFakes`: `FakePower`, `FakeSession`, `FakeMarker`, `MarkerState`.

- [ ] **Step 1: Write the shared fakes**

Create `autotests/MacSessionFakes.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <memory>
#include <optional>

#include "DisplayPower.h"
#include "ScreenSession.h"
#include "SessionMarker.h"

namespace KRdpFakes
{
/** Records what the guard asked of the power management; nothing here touches a real display. */
class FakePower final : public KRdp::DisplayPower
{
public:
    QStringList calls; ///< "wake", "hold", "release" in order
    bool asleep = false;
    bool refuseWake = false;
    bool refuseHold = false;
    bool held = false;
    bool wake() override
    {
        calls << QStringLiteral("wake");
        return !refuseWake;
    }
    bool holdAwake() override
    {
        calls << QStringLiteral("hold");
        if (refuseHold) return false;
        held = true;
        return true;
    }
    void releaseAwake() override
    {
        if (held) calls << QStringLiteral("release");
        held = false;
    }
    std::optional<bool> displayAsleep() const override { return asleep; }
};

/** A screen that shows "locked" a little after it was asked to, or never. */
class FakeSession final : public KRdp::ScreenSession
{
public:
    bool locked = false;
    bool neverLocks = false;
    bool accept = true; ///< what requestLock() answers
    int showsLockedAfterMs = 20;
    int requests = 0;
    QByteArray id = QByteArrayLiteral("boot=1 session=7");
    std::optional<bool> isLocked() const override { return locked; }
    bool requestLock() override
    {
        ++requests;
        if (!neverLocks) QTimer::singleShot(showsLockedAfterMs, &m_context, [this] { locked = true; });
        return accept;
    }
    QByteArray identity() const override { return id; }

private:
    QObject m_context; ///< a pending "shows locked" dies with the session
};

struct MarkerState {
    std::optional<QByteArray> content;
    int writes = 0;
    int clears = 0;
    bool refuseWrite = false;
};

class FakeMarker final : public KRdp::SessionMarker
{
public:
    explicit FakeMarker(std::shared_ptr<MarkerState> state)
        : m_state(std::move(state))
    {
    }
    std::optional<QByteArray> read() const override { return m_state->content; }
    bool write(const QByteArray &identity) override
    {
        ++m_state->writes;
        if (m_state->refuseWrite) return false;
        m_state->content = identity;
        return true;
    }
    void clear() override
    {
        ++m_state->clears;
        m_state->content.reset();
    }

private:
    std::shared_ptr<MarkerState> m_state;
};
}
```

- [ ] **Step 2: Write the failing test**

Create `autotests/MacSessionGuardTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSignalSpy>
#include <QTest>

#include "MacSessionFakes.h"
#include "SessionGuard.h"

using namespace KRdp;
using namespace KRdpFakes;
using namespace Qt::StringLiterals;

namespace
{
/** Short waits so the whole file runs in about two seconds; every negative wait below covers several intervals. */
SessionGuard::Options fast()
{
    SessionGuard::Options options;
    options.lockDelayMs = 60;
    options.confirmPollMs = 10;
    options.confirmTimeoutMs = 150;
    options.attempts = 3;
    options.rewakeMs = 40;
    return options;
}

struct Rig {
    std::shared_ptr<FakePower> power = std::make_shared<FakePower>();
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>();
    std::shared_ptr<MarkerState> marker = std::make_shared<MarkerState>();
    std::unique_ptr<SessionGuard> guard;
    explicit Rig(SessionGuard::Options options = fast())
        : guard(std::make_unique<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), options))
    {
    }
};
}

class MacSessionGuardTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // ---- wake and hold -------------------------------------------------------------------------------------------------------

    void anActiveViewerWakesThenHoldsTheDisplay()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        QCOMPARE(rig.power->calls, (QStringList{u"wake"_s, u"hold"_s}));
        QVERIFY(rig.guard->holdingAwake());
        rig.guard->setViewerPolicy(true, true); // the same policy again changes nothing
        QCOMPARE(rig.power->calls.size(), 2);
    }

    void aViewerWithWakeDisabledIsNotWokenButIsStillASession()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, false);
        QVERIFY(rig.power->calls.isEmpty());
        QVERIFY(!rig.guard->holdingAwake());
        QVERIFY(rig.guard->sessionOpen());
        QVERIFY(rig.marker->content.has_value());
    }

    void turningWakeOffReleasesTheHold()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(true, false);
        QVERIFY(!rig.guard->holdingAwake());
        QCOMPARE(rig.power->calls.last(), u"release"_s);
    }

    void aRefusedHoldIsRetriedByTheNextPolicy()
    {
        Rig rig;
        rig.power->refuseHold = true;
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(!rig.guard->holdingAwake());
        rig.power->refuseHold = false;
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(rig.guard->holdingAwake());
    }

    void aSleepingDisplayIsWokenAgainWhileAViewerWatches()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        QCOMPARE(rig.power->calls.count(u"wake"_s), 1);
        rig.power->asleep = true;
        QTRY_VERIFY_WITH_TIMEOUT(rig.power->calls.count(u"wake"_s) >= 2, 2000);
        rig.power->asleep = false;
        const int wakes = rig.power->calls.count(u"wake"_s);
        QTest::qWait(150);
        QCOMPARE(rig.power->calls.count(u"wake"_s), wakes); // an awake display is left alone
    }

    void noWakeCallsAfterTheViewerLeft()
    {
        Rig rig;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        rig.power->asleep = true;
        QTest::qWait(150);
        QCOMPARE(rig.power->calls.count(u"wake"_s), 1);
    }

    void destroyingTheGuardReleasesTheHold()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(rig.power->held);
        rig.guard.reset();
        QVERIFY(!rig.power->held);
    }

    // ---- lock after the last viewer ------------------------------------------------------------------------------------------

    void aGoneViewerLocksAfterTheDelayAndReleasesTheHold()
    {
        Rig rig;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QCOMPARE(rig.session->requests, 0); // not before the delay
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 1);
        QVERIFY(!rig.guard->holdingAwake());
        QCOMPARE(rig.power->calls.last(), u"release"_s);
        QVERIFY(!rig.marker->content.has_value());
        QVERIFY(!rig.guard->sessionOpen());
    }

    void aViewerBackBeforeTheDelayIsABlipNotALock()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTest::qWait(20);
        rig.guard->setViewerPolicy(true, true);
        QTest::qWait(200);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(rig.guard->holdingAwake());
        QVERIFY(rig.marker->content.has_value());
    }

    void aViewerBackWhileTheLockIsConfirmedKeepsItsSession()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000);
        rig.guard->setViewerPolicy(true, true); // back while the lock is being confirmed
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QVERIFY(rig.guard->sessionOpen());
        QVERIFY(rig.guard->holdingAwake());
        QVERIFY(rig.marker->content.has_value()); // the new viewer's marker was not wiped by the old lock
    }

    void anAlreadyLockedScreenIsNotLockedAgain()
    {
        Rig rig;
        rig.session->locked = true;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(!rig.marker->content.has_value());
    }

    void aRefusedRequestStillWaitsForTheLockToShow()
    {
        Rig rig;
        rig.session->accept = false; // the call said no, the screen locks anyway
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 1);
    }

    void aLockThatIsNeverConfirmedIsRetriedThenReported()
    {
        Rig rig;
        rig.session->neverLocks = true;
        QSignalSpy failed(rig.guard.get(), &SessionGuard::lockFailed);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 3000);
        QCOMPARE(rig.session->requests, 3); // the three attempts of the delayed lock
        QVERIFY(!rig.guard->holdingAwake()); // a failed lock does not keep the display held
    }

    void aFailedLockKeepsTheMarkerForTheNextStart()
    {
        Rig rig;
        rig.session->neverLocks = true;
        QSignalSpy failed(rig.guard.get(), &SessionGuard::lockFailed);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 3000);
        QVERIFY(rig.marker->content.has_value());
    }

    void lockingOffReleasesWithoutLocking()
    {
        SessionGuard::Options options = fast();
        options.lockOnDisconnect = false;
        Rig rig(options);
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QCOMPARE(rig.power->calls.last(), u"release"_s); // at once: no delay without a lock
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 0);
        QCOMPARE(locked.size(), 0);
        QVERIFY(!rig.marker->content.has_value());
        QVERIFY(!rig.guard->sessionOpen());
    }

    void aFailedMarkerWriteDoesNotStopTheSession()
    {
        Rig rig;
        rig.marker->refuseWrite = true;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(rig.guard->holdingAwake());
        QVERIFY(rig.guard->sessionOpen());
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000); // the lock itself still works
    }

    // ---- the worker ends -----------------------------------------------------------------------------------------------------

    void endingLocksOnceAndOnlyThenCallsDone()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        rig.guard->setViewerPolicy(true, true);
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QVERIFY(!done); // not before the lock shows
        QCOMPARE(rig.session->requests, 1); // at once, no delay
        QTRY_VERIFY_WITH_TIMEOUT(done, 2000);
        QVERIFY(rig.session->locked);
        QVERIFY(!rig.guard->holdingAwake());
        QVERIFY(!rig.marker->content.has_value());
    }

    void endingWithNoSessionCallsDoneAtOnce()
    {
        Rig rig;
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QVERIFY(done);
        QCOMPARE(rig.session->requests, 0); // a worker that never had a viewer locks nothing
    }

    void endingWhileTheDelayedLockIsPendingTakesOverTheLock()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false); // the delay is running
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QCOMPARE(rig.session->requests, 1); // now, not after the delay
        QTRY_VERIFY_WITH_TIMEOUT(done, 2000);
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 1); // the cancelled delay did not lock a second time
    }

    void endingAfterAFailedLockStillCallsDone()
    {
        Rig rig;
        rig.session->neverLocks = true;
        rig.guard->setViewerPolicy(true, true);
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 1500); // bounded: one attempt of confirmTimeoutMs
        QCOMPARE(rig.session->requests, 1);
        QVERIFY(rig.marker->content.has_value()); // kept for the next start
    }

    void endingTwiceCallsBothAndLocksOnce()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 80;
        rig.guard->setViewerPolicy(true, true);
        int done = 0;
        rig.guard->ending([&] { ++done; });
        rig.guard->ending([&] { ++done; });
        QTRY_COMPARE_WITH_TIMEOUT(done, 2, 2000);
        QCOMPARE(rig.session->requests, 1);
    }

    // ---- a worker that died during a session ---------------------------------------------------------------------------------

    void recoveryLocksWhenTheMarkerIsFromThisSession()
    {
        Rig rig;
        rig.marker->content = QByteArrayLiteral("boot=1 session=7");
        rig.guard->recoverFromCrash();
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!rig.marker->content.has_value(), 2000);
        QVERIFY(rig.session->locked);
    }

    void recoveryDiscardsAMarkerFromAnotherBootOrLogin()
    {
        Rig rig;
        rig.marker->content = QByteArrayLiteral("boot=0 session=7");
        rig.guard->recoverFromCrash();
        QTest::qWait(200);
        QCOMPARE(rig.session->requests, 0); // someone who just logged in is not locked out
        QVERIFY(!rig.marker->content.has_value());
        rig.marker->content = QByteArrayLiteral("boot=1 session=8");
        rig.guard->recoverFromCrash();
        QTest::qWait(200);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(!rig.marker->content.has_value());
    }

    void recoveryWithNoMarkerDoesNothing()
    {
        Rig rig;
        rig.guard->recoverFromCrash();
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 0);
        QCOMPARE(rig.marker->clears, 0);
    }

    void recoveryWithAnUnknownIdentityLocks()
    {
        Rig rig;
        rig.session->id = QByteArray();
        rig.marker->content = QByteArray();
        rig.guard->recoverFromCrash();
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000); // the safe answer when the identity cannot be told
    }

    void recoveryClearsTheMarkerWhateverTheOutcome()
    {
        Rig rig;
        rig.session->neverLocks = true;
        QSignalSpy failed(rig.guard.get(), &SessionGuard::lockFailed);
        rig.marker->content = QByteArrayLiteral("boot=1 session=7");
        rig.guard->recoverFromCrash();
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 3000);
        QVERIFY(!rig.marker->content.has_value()); // a lock that cannot work must not loop across restarts
    }
};

QTEST_GUILESS_MAIN(MacSessionGuardTest)
#include "MacSessionGuardTest.moc"
```

- [ ] **Step 3: Register the test and see it fail**

In `autotests/CMakeLists.txt` replace `set_tests_properties(MacFileSessionMarkerTest PROPERTIES TIMEOUT 60)` (once, added by Task 25) with:

```cmake
set_tests_properties(MacFileSessionMarkerTest PROPERTIES TIMEOUT 60)

add_executable(MacSessionGuardTest MacSessionGuardTest.cpp ${CMAKE_SOURCE_DIR}/server/mac/SessionGuard.cpp)
target_include_directories(MacSessionGuardTest PRIVATE ${CMAKE_SOURCE_DIR}/server/mac ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(MacSessionGuardTest PRIVATE Qt6::Test Qt6::Core)
add_test(NAME MacSessionGuardTest COMMAND MacSessionGuardTest)
set_tests_properties(MacSessionGuardTest PROPERTIES TIMEOUT 120)
```

In `autotests/MacTests.cmake` replace `krdp_mac_test(MacFileSessionMarkerTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/FileSessionMarker.cpp)` (once) with that line followed by `krdp_mac_test(MacSessionGuardTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/SessionGuard.cpp)`. (`krdp_mac_test` already adds `server/mac` to the includes; the test directory is the source directory of the test file, so `MacSessionFakes.h` is found.) In `autotests/TestLabels.cmake` replace `MacFileSessionMarkerTest` (once) with `MacFileSessionMarkerTest MacSessionGuardTest`.

Build the target on Hal. Expected: **FAIL to build**, "SessionGuard.h: No such file".

- [ ] **Step 4: Write the guard**

Create `server/mac/SessionGuard.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

#include "DisplayPower.h"
#include "ScreenSession.h"
#include "SessionMarker.h"

namespace KRdp
{
struct SessionGuardOptions {
    bool lockOnDisconnect = true; ///< off: nothing is locked (the recovery lever, Ruling R7)
    int lockDelayMs = 1000; ///< a viewer gone this long is a disconnect; a shorter gap is a blip (Ruling R3)
    int confirmPollMs = 100; ///< how often the lock state is read while a lock is confirmed
    int confirmTimeoutMs = 2500; ///< per attempt (Ruling R8)
    int attempts = 3; ///< lock requests when nobody waits for the answer
    int rewakeMs = 2000; ///< while a viewer watches, a sleeping display is woken this often
};

/**
 * All the wake and lock decisions of the Mac worker (plan 3, rulings R1 to R8). The worker tells it what the broker's
 * DisplayPolicy says and when the worker ends; the guard talks to the Mac only through the three seams.
 *
 *  - A viewer becomes active: the session marker is written, the display is woken and held awake (unless wake is switched off).
 *  - A sleeping display is woken again every rewakeMs while a viewer watches.
 *  - The last viewer goes: after lockDelayMs the screen is locked (confirmed by reading it), the hold is released, the marker removed.
 *  - The worker ends: the screen is locked at once, with one bounded attempt, and only then done() runs.
 *  - A worker that starts and finds a marker of this boot and login locks the screen (the last worker died during a session).
 * Everything runs on the thread of the object. Nothing here logs a key or a character; the identity is a boot time and a login number.
 */
class SessionGuard : public QObject
{
    Q_OBJECT
public:
    using Options = SessionGuardOptions;

    SessionGuard(std::shared_ptr<DisplayPower> power, std::shared_ptr<ScreenSession> session, std::unique_ptr<SessionMarker> marker,
                 const Options &options = Options(), QObject *parent = nullptr);
    ~SessionGuard() override;

    /** What the broker's DisplayPolicy says. Calling it again with the same values changes nothing. */
    void setViewerPolicy(bool active, bool wakeEnabled);
    /** Call once when the worker starts: locks the screen when the previous worker died during a session. */
    void recoverFromCrash();
    /** The worker is ending for any reason. Locks if a session was open, then calls \a done (always, within about confirmTimeoutMs). */
    void ending(std::function<void()> done);

    bool viewerActive() const { return m_viewerActive; }
    bool holdingAwake() const { return m_hold; }
    bool sessionOpen() const { return m_sessionOpen; }

Q_SIGNALS:
    /** A lock was confirmed (or the screen was already locked). */
    void locked();
    /** Every attempt of a lock ended without the screen showing locked. Also logged as an error. */
    void lockFailed(const QString &reason);

private:
    void applyWake(bool enabled);
    void rewake();
    void openSession();
    void finishSession();
    void releaseHold();
    void startLock(int attempts, bool clearMarkerAlways, std::function<void()> done);
    void requestOnce();
    void pollLock();
    void settle(bool ok, const QString &note);
    void runWaiters();

    std::shared_ptr<DisplayPower> m_power;
    std::shared_ptr<ScreenSession> m_session;
    std::unique_ptr<SessionMarker> m_marker;
    Options m_options;
    QTimer m_delay;
    QTimer m_poll;
    QTimer m_rewake;
    QElapsedTimer m_waited;
    std::vector<std::function<void()>> m_waiters;
    int m_attemptsLeft = 0;
    bool m_viewerActive = false;
    bool m_wakeEnabled = false;
    bool m_hold = false;
    bool m_sessionOpen = false;
    bool m_locking = false;
    bool m_clearMarkerAlways = false;
    bool m_rewakeLogged = false;
};
}
```

Create `server/mac/SessionGuard.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "SessionGuard.h"

#include <QDebug>

#include <utility>

namespace KRdp
{
SessionGuard::SessionGuard(std::shared_ptr<DisplayPower> power, std::shared_ptr<ScreenSession> session, std::unique_ptr<SessionMarker> marker,
                           const Options &options, QObject *parent)
    : QObject(parent)
    , m_power(std::move(power))
    , m_session(std::move(session))
    , m_marker(std::move(marker))
    , m_options(options)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(m_options.lockDelayMs);
    connect(&m_delay, &QTimer::timeout, this, [this] { startLock(m_options.attempts, false, {}); });
    m_poll.setInterval(m_options.confirmPollMs);
    connect(&m_poll, &QTimer::timeout, this, &SessionGuard::pollLock);
    m_rewake.setInterval(m_options.rewakeMs);
    connect(&m_rewake, &QTimer::timeout, this, &SessionGuard::rewake);
}

SessionGuard::~SessionGuard()
{
    releaseHold(); // a hold never outlives the guard
}

void SessionGuard::setViewerPolicy(bool active, bool wakeEnabled)
{
    if (active) {
        m_delay.stop(); // back before the lock fell due: a blip, not a disconnect
        if (!m_viewerActive) {
            m_viewerActive = true;
            openSession();
        }
        applyWake(wakeEnabled);
        return;
    }
    if (!m_viewerActive) return;
    m_viewerActive = false;
    m_rewake.stop();
    if (!m_options.lockOnDisconnect) {
        finishSession();
        return;
    }
    m_delay.start(); // the hold stays until the lock is confirmed
}

void SessionGuard::applyWake(bool enabled)
{
    m_wakeEnabled = enabled;
    if (!enabled) {
        releaseHold();
        m_rewake.stop();
        return;
    }
    if (!m_hold) {
        if (!m_power->wake()) qWarning() << "Display wake: macOS refused to wake the display";
        m_hold = m_power->holdAwake();
        if (m_hold) qInfo() << "Display wake: a viewer is connected, the display is woken and held awake";
        else qWarning() << "Display wake: macOS refused to keep the display awake";
    }
    m_rewakeLogged = false;
    m_rewake.start();
}

void SessionGuard::rewake()
{
    if (!m_viewerActive || !m_wakeEnabled) return;
    if (!m_hold) m_hold = m_power->holdAwake(); // a refused hold is tried again
    if (m_power->displayAsleep().value_or(false)) {
        if (!std::exchange(m_rewakeLogged, true)) qInfo() << "Display wake: the display went to sleep during a session; waking it";
        m_power->wake();
    } else {
        m_rewakeLogged = false;
    }
}

void SessionGuard::openSession()
{
    if (m_sessionOpen) return;
    m_sessionOpen = true;
    if (!m_marker->write(m_session->identity())) {
        qWarning() << "Session marker: cannot record the open session; a worker that dies during it will not lock the Mac when it restarts";
    }
}

void SessionGuard::finishSession()
{
    releaseHold();
    m_rewake.stop();
    m_marker->clear();
    m_sessionOpen = false;
}

void SessionGuard::releaseHold()
{
    if (!std::exchange(m_hold, false)) return;
    m_power->releaseAwake();
    qInfo() << "Display wake: the hold is released";
}

void SessionGuard::ending(std::function<void()> done)
{
    m_delay.stop();
    m_rewake.stop();
    m_viewerActive = false;
    if (!m_sessionOpen && !m_locking) {
        releaseHold();
        if (done) done();
        return;
    }
    startLock(1, false, std::move(done)); // one bounded attempt: the broker waits 5 s for a worker that was told to stop
}

void SessionGuard::recoverFromCrash()
{
    const std::optional<QByteArray> marker = m_marker->read();
    if (!marker) return;
    const QByteArray now = m_session->identity();
    if (!marker->isEmpty() && !now.isEmpty() && *marker != now) {
        qInfo() << "Session marker: it is from an earlier boot or login; discarded";
        m_marker->clear();
        return;
    }
    qWarning() << "Session marker: the previous worker ended during a session; locking this Mac";
    m_sessionOpen = true;
    startLock(m_options.attempts, true, {});
}

void SessionGuard::startLock(int attempts, bool clearMarkerAlways, std::function<void()> done)
{
    if (done) m_waiters.push_back(std::move(done));
    m_clearMarkerAlways = m_clearMarkerAlways || clearMarkerAlways;
    m_delay.stop();
    if (m_locking) return; // one lock at a time; its answer reaches every waiter
    if (!m_options.lockOnDisconnect) {
        finishSession();
        runWaiters();
        return;
    }
    if (m_session->isLocked().value_or(false)) {
        qInfo() << "Lock: the Mac is already locked";
        settle(true, {});
        return;
    }
    m_locking = true;
    m_attemptsLeft = attempts;
    requestOnce();
}

void SessionGuard::requestOnce()
{
    --m_attemptsLeft;
    if (!m_session->requestLock()) qWarning() << "Lock: macOS refused the lock request";
    m_waited.restart();
    m_poll.start();
}

void SessionGuard::pollLock()
{
    if (m_session->isLocked().value_or(false)) {
        qInfo() << "Lock: the Mac is locked";
        settle(true, {});
        return;
    }
    if (m_waited.elapsed() < m_options.confirmTimeoutMs) return;
    if (m_attemptsLeft > 0) {
        requestOnce();
        return;
    }
    settle(false, QStringLiteral("the screen did not show locked"));
}

void SessionGuard::settle(bool ok, const QString &note)
{
    m_poll.stop();
    m_locking = false;
    if (!m_viewerActive) { // a viewer that came back during the lock keeps its hold and its marker
        releaseHold();
        m_rewake.stop();
        if (ok || m_clearMarkerAlways) m_marker->clear();
        m_sessionOpen = false;
    }
    m_clearMarkerAlways = false;
    if (ok) {
        Q_EMIT locked();
    } else {
        qCritical().noquote() << "Lock: locking the Mac failed:" << note;
        Q_EMIT lockFailed(note);
    }
    runWaiters();
}

void SessionGuard::runWaiters()
{
    auto waiters = std::exchange(m_waiters, {});
    for (const auto &waiter : waiters) waiter();
}
}
```

- [ ] **Step 5: Run the test on Hal.**

```bash
TMPDIR=/var/tmp nice -n 19 cmake --build $W/build --target MacSessionGuardTest 2>&1 | tail -n 3
TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen ctest --test-dir $W/build -R '^MacSessionGuardTest$' --output-on-failure
```

Expected: PASS, 26 test functions. If `aViewerBackWhileTheLockIsConfirmedKeepsItsSession` fails on the marker line, the cause is `settle` clearing a new viewer's marker: the `if (!m_viewerActive)` guard in `settle` is what prevents it.

- [ ] **Step 6: Run on the Mac** (sync, then `-R '^MacSessionGuardTest$'`). Expected: PASS, same count.

- [ ] **Step 7: Commit.**

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add server/mac/SessionGuard.h server/mac/SessionGuard.cpp autotests/MacSessionFakes.h autotests/MacSessionGuardTest.cpp autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac step 3: session guard for wake, hold, lock after the last viewer, lock at worker end and at restart" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacSessionGuardTest` 26/26 on Hal and Mac; [ ] Linux unit set 175, loopback unchanged, boundary clean; [ ] committed; [ ] no background task left running.

---

### Task 27: The real macOS calls

**Built and tested:** Mac (build, read-only smoke test). **Untested after it:** that `wake`, `holdAwake` and `requestLock` do anything on the real Mac (live, gate C; Tasks 22 and 23 already measured the same calls from probe code). **Decision D1 and Task 22's verdict are needed first**: the lock method list below is the one the verdict table names.

**Files:**
- Create: `server/mac/MacSystem.h`, `server/mac/MacDisplayPower.cpp`, `server/mac/MacScreenSession.cpp`
- Create: `autotests/MacSystemTest.cpp`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 25 `DisplayPower`, `ScreenSession`.
- Produces: `std::shared_ptr<KRdp::DisplayPower> KRdp::makeMacDisplayPower();` and `std::shared_ptr<KRdp::ScreenSession> KRdp::makeMacScreenSession();` in `MacSystem.h`; library target `KRdpMacSystem`.

- [ ] **Step 1: Write the smoke test (it reads state and changes nothing)**

Create `autotests/MacSystemTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QDebug>
#include <QTest>

#include "MacSystem.h"

using namespace KRdp;

class MacSystemTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // Reads only. wake(), holdAwake() and requestLock() are never called here: they change the Mac's display, power and lock,
    // which only Steve's live steps do. What the answers are depends on the Mac and on the session this runs in (an ssh session
    // has no window server), so the test pins that reading twice agrees and nothing crashes.
    void readingTheDisplayAndTheSessionIsStable()
    {
        const auto power = makeMacDisplayPower();
        const auto session = makeMacScreenSession();
        QVERIFY(power);
        QVERIFY(session);
        const std::optional<bool> asleep = power->displayAsleep();
        const std::optional<bool> locked = session->isLocked();
        const QByteArray identity = session->identity();
        QCOMPARE(session->isLocked().has_value(), locked.has_value());
        QCOMPARE(session->isLocked().value_or(false), locked.value_or(false));
        QCOMPARE(session->identity(), identity);
        QCOMPARE(power->displayAsleep().value_or(false), asleep.value_or(false));
        qInfo() << "asleep" << (asleep ? int(*asleep) : -1) << "locked" << (locked ? int(*locked) : -1) << "identity bytes" << identity.size();
    }

    void releasingWhenNothingIsHeldIsHarmless()
    {
        const auto power = makeMacDisplayPower();
        power->releaseAwake();
        power->releaseAwake();
    }
};

QTEST_GUILESS_MAIN(MacSystemTest)
#include "MacSystemTest.moc"
```

Register: in `autotests/MacTests.cmake` replace `krdp_mac_test(MacSessionGuardTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/SessionGuard.cpp)` (once) with that line followed by `krdp_mac_test(MacSystemTest LINK KRdpMacSystem)`; in `autotests/TestLabels.cmake` replace `MacFileSessionMarkerTest MacSessionGuardTest` (once) with `MacFileSessionMarkerTest MacSessionGuardTest MacSystemTest`.

- [ ] **Step 2: Write the header and the display power**

Create `server/mac/MacSystem.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "DisplayPower.h"
#include "ScreenSession.h"

namespace KRdp
{
/** The real power management of this Mac (IOKit assertions). */
std::shared_ptr<DisplayPower> makeMacDisplayPower();
/** The real screen lock and session identity of this Mac. */
std::shared_ptr<ScreenSession> makeMacScreenSession();
}
```

Create `server/mac/MacDisplayPower.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacSystem.h"

#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/pwr_mgt/IOPMLib.h>

#include <QDebug>

namespace KRdp
{
namespace
{
/** The calls of the spike (`unlock.m`) and of Task 23's probe: the same assertions `caffeinate -d -u` takes, owned by the worker. */
class MacDisplayPower final : public DisplayPower
{
public:
    ~MacDisplayPower() override
    {
        releaseAwake();
        if (m_activity != kIOPMNullAssertionID) IOPMAssertionRelease(m_activity);
    }

    bool wake() override
    {
        // The same id is passed again: macOS keeps one "user is active" assertion per id and refreshes it.
        return IOPMAssertionDeclareUserActivity(CFSTR("Farside remote session"), kIOPMUserActiveLocal, &m_activity) == kIOReturnSuccess;
    }

    bool holdAwake() override
    {
        if (m_display != kIOPMNullAssertionID) return true;
        if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn, CFSTR("Farside remote session"), &m_display)
            != kIOReturnSuccess) {
            m_display = kIOPMNullAssertionID;
            return false;
        }
        // The system stays awake as well. Best effort: the display hold is what the picture needs.
        if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn, CFSTR("Farside remote session"), &m_system)
            != kIOReturnSuccess) {
            m_system = kIOPMNullAssertionID;
            qWarning() << "Display wake: macOS refused the system-sleep hold; the display hold stands";
        }
        return true;
    }

    void releaseAwake() override
    {
        release(m_display);
        release(m_system);
    }

    std::optional<bool> displayAsleep() const override
    {
        // Task 23 shows which signal follows the monitor; both are read: no online display, or the main display's flag.
        CGDirectDisplayID ids[16];
        uint32_t count = 0;
        if (CGGetOnlineDisplayList(16, ids, &count) != kCGErrorSuccess) return std::nullopt;
        if (count == 0) return true;
        return CGDisplayIsAsleep(CGMainDisplayID()) != 0;
    }

private:
    static void release(IOPMAssertionID &id)
    {
        if (id == kIOPMNullAssertionID) return;
        IOPMAssertionRelease(id);
        id = kIOPMNullAssertionID;
    }

    IOPMAssertionID m_activity = kIOPMNullAssertionID;
    IOPMAssertionID m_display = kIOPMNullAssertionID;
    IOPMAssertionID m_system = kIOPMNullAssertionID;
};
}

std::shared_ptr<DisplayPower> makeMacDisplayPower()
{
    return std::make_shared<MacDisplayPower>();
}
}
```

- [ ] **Step 3: Write the screen session.** The method list is the one Task 22's verdict set: `{Sac, Keys}` when SAC works (default below), `{Keys}` when it does not. If the verdict removed SAC, delete `Method::Sac` from the list and keep `lockWithKeys`; `lockWithSac` then goes too.

Create `server/mac/MacScreenSession.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacSystem.h"

#include <ApplicationServices/ApplicationServices.h>

#include <QDebug>

#include <dlfcn.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>

#include <iterator>

namespace KRdp
{
namespace
{
enum class Method { Sac, Keys };
// Task 22's verdict (Decision D1). Two calls in a row start with different methods, so a method that is accepted but does not lock
// is followed by the other one.
constexpr Method kMethods[] = {Method::Sac, Method::Keys};

/** The private login-framework call. False when the framework or the symbol is not there. */
bool lockWithSac()
{
    static const auto function = []() -> void (*)() {
        void *library = ::dlopen("/System/Library/PrivateFrameworks/login.framework/login", RTLD_LAZY | RTLD_LOCAL);
        return library ? reinterpret_cast<void (*)()>(::dlsym(library, "SACLockScreenImmediate")) : nullptr;
    }();
    if (!function) return false;
    function();
    return true;
}

/** Control-Command-Q as six key events built first and posted together, so a failure never leaves a modifier down. */
bool lockWithKeys()
{
    CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!source) return false;
    struct Step {
        CGKeyCode code;
        bool down;
        CGEventFlags flags;
    };
    const CGEventFlags control = kCGEventFlagMaskControl;
    const CGEventFlags both = kCGEventFlagMaskControl | kCGEventFlagMaskCommand;
    // Virtual key codes: Control 0x3B, Command 0x37, Q 0x0C.
    const Step steps[] = {{0x3B, true, control}, {0x37, true, both}, {0x0C, true, both}, {0x0C, false, both}, {0x37, false, control}, {0x3B, false, 0}};
    CGEventRef events[6] = {};
    bool ok = true;
    for (int i = 0; i < 6; ++i) {
        events[i] = CGEventCreateKeyboardEvent(source, steps[i].code, steps[i].down);
        if (events[i]) CGEventSetFlags(events[i], steps[i].flags);
        else ok = false;
    }
    if (ok) {
        for (CGEventRef event : events) {
            CGEventPost(kCGHIDEventTap, event);
            ::usleep(10 * 1000);
        }
    }
    for (CGEventRef event : events) {
        if (event) CFRelease(event);
    }
    CFRelease(source);
    return ok;
}

class MacScreenSession final : public ScreenSession
{
public:
    std::optional<bool> isLocked() const override
    {
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (!session) return std::nullopt;
        bool locked = false; // a dictionary without the key is the unlocked case (the key exists only while locked)
        const void *value = CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked"));
        if (value && CFGetTypeID(value) == CFBooleanGetTypeID()) locked = CFBooleanGetValue(static_cast<CFBooleanRef>(value));
        CFRelease(session);
        if (locked) m_next = 0; // the next lock starts with the first method again
        return locked;
    }

    bool requestLock() override
    {
        // Keys typed into a locked screen would land in the password field: never.
        const bool lockedNow = isLocked().value_or(false);
        const size_t count = std::size(kMethods);
        for (size_t i = 0; i < count; ++i) {
            const Method method = kMethods[(m_next + i) % count];
            if (method == Method::Keys && lockedNow) continue;
            const bool accepted = method == Method::Sac ? lockWithSac() : lockWithKeys();
            if (!accepted) continue;
            qInfo() << "Lock: asked macOS to lock the screen through" << (method == Method::Sac ? "the login framework" : "Control-Command-Q");
            m_next = (m_next + i + 1) % count;
            return true;
        }
        return false;
    }

    QByteArray identity() const override
    {
        timeval boot{};
        size_t size = sizeof(boot);
        int mib[2] = {CTL_KERN, KERN_BOOTTIME};
        if (::sysctl(mib, 2, &boot, &size, nullptr, 0) != 0) return {};
        long long number = -1;
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (session) {
            const void *value = CFDictionaryGetValue(session, CFSTR("kCGSSessionIDKey")); // Task 22 lists the real key names
            if (value && CFGetTypeID(value) == CFNumberGetTypeID()) CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberLongLongType, &number);
            CFRelease(session);
        }
        if (number < 0) return {}; // unknown: recovery then locks (the safe answer, Ruling R5)
        return "boot=" + QByteArray::number(qlonglong(boot.tv_sec)) + " session=" + QByteArray::number(qlonglong(number));
    }

private:
    mutable size_t m_next = 0;
};
}

std::shared_ptr<ScreenSession> makeMacScreenSession()
{
    return std::make_shared<MacScreenSession>();
}
}
```

- [ ] **Step 4: Add the library and link it**

In `server/mac/CMakeLists.txt` replace the line `add_executable(farside-worker MACOSX_BUNDLE workermain.cpp Step3Probe.cpp)` (once, written by Task 22) with:

```cmake
krdp_server_library(KRdpMacSystem MacDisplayPower.cpp MacScreenSession.cpp)
target_link_libraries(KRdpMacSystem PUBLIC Qt6::Core
    "-framework IOKit" "-framework ApplicationServices" "-framework CoreFoundation")

add_executable(farside-worker MACOSX_BUNDLE workermain.cpp Step3Probe.cpp)
```

and replace `target_link_libraries(farside-worker PRIVATE KRdpMacCapture KRdpMacInput KRdpMacWorker KRdp Qt6::Core)` (once) with `target_link_libraries(farside-worker PRIVATE KRdpMacCapture KRdpMacInput KRdpMacSystem KRdpMacWorker KRdp Qt6::Core)`.

- [ ] **Step 5: Build and run the Mac suite** (sync; helper `build` then `test`, or the unsigned block). Expected: builds clean; `MacSystemTest` passes (2 functions) and prints one `asleep ... locked ... identity bytes ...` line (from the ssh session the identity may be 0 bytes: no window server); every earlier test unchanged. The agent does **not** call `wake`, `holdAwake` or `requestLock`.

- [ ] **Step 6: Linux sets** (nothing shared changed): unit 175 (Task 26's count; `MacSystemTest` is Mac only), loopback 15/15, boundary clean.

- [ ] **Step 7: Commit.**

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add server/mac/MacSystem.h server/mac/MacDisplayPower.cpp server/mac/MacScreenSession.cpp autotests/MacSystemTest.cpp server/mac/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac step 3: real display power assertions, screen lock and session identity" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] Mac suite all green including `MacSystemTest`; [ ] Linux sets unchanged and green; [ ] the lock method list matches Task 22's verdict (state which); [ ] no agent called a state-changing function; [ ] committed; [ ] no background task left running.

---
### Task 28: Wire the guard into the worker and the worker command line

**Built and tested:** Hal does not build the Mac worker; this task is built and tested on the Mac (unsigned block is enough). **Untested after it:** the real signed worker with real calls (gate C).

**Files:**
- Modify: `server/mac/MacWorker.h`, `server/mac/MacWorker.cpp`, `server/mac/workermain.cpp`, `server/mac/CMakeLists.txt`
- Create: `autotests/MacWorkerWakeLockTest.cpp`
- Modify: `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 26 `SessionGuard`, Task 27 `makeMacDisplayPower`, `makeMacScreenSession`, Task 25 `FileSessionMarker`; the existing `ConsoleWorkerWire::DisplayPolicy`, `ConsoleWorkerWire::displayPolicy(record)`, `DisplayWakePolicy::accept`.
- Produces: `MacWorker::setSessionGuard(std::shared_ptr<SessionGuard>)`, `MacWorker::setIdleRetryInterval(int ms)`, `MacWorker::IdleRetryMs = 2000`; command line `farside-worker --lock-on-disconnect on|off` (default `on`; any other value: exit 2 before anything starts).

- [ ] **Step 1: Write the failing test**

Create `autotests/MacWorkerWakeLockTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include "ConsoleWorkerWire.h"
#include "LocalPair.h"
#include "MacSessionFakes.h"
#include "MacWorker.h"
#include "SessionGuard.h"

using namespace KRdp;
using namespace KRdpFakes;
namespace Wire = KRdp::ConsoleWorkerWire;

namespace
{
/** A source the test drives: it never delivers a picture, it only fails when told to, and counts its starts. */
class FailingSource : public FrameSource
{
public:
    int starts = 0;
    Failed failed;
    void start(int, Frame, Failed newFailed) override
    {
        ++starts;
        failed = std::move(newFailed);
    }
    void stop() override {}
    void fail(FrameSource::Failure::Kind kind) { failed({kind, QStringLiteral("test")}); }
};

class NoInput : public InputSink
{
public:
    void inject(const Wire::Input &, const QPointF &) override {}
    void releaseAll() override {}
};

SessionGuard::Options fast()
{
    SessionGuard::Options options;
    options.lockDelayMs = 60;
    options.confirmPollMs = 10;
    options.confirmTimeoutMs = 150;
    options.attempts = 3;
    options.rewakeMs = 40;
    return options;
}

struct Rig {
    QTemporaryDir directory;
    QLocalSocket broker;
    std::shared_ptr<FakePower> power = std::make_shared<FakePower>();
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>();
    std::shared_ptr<MarkerState> marker = std::make_shared<MarkerState>();
    std::shared_ptr<SessionGuard> guard;
    FailingSource *source = nullptr;
    std::unique_ptr<MacWorker> worker;
    quint64 revision = 0;

    explicit Rig(bool withGuard = true)
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        auto owned = std::make_unique<FailingSource>();
        source = owned.get();
        worker = std::make_unique<MacWorker>(std::move(owned), std::make_unique<NoInput>(), Wire::EncoderCaps{});
        worker->setIdleRetryInterval(50);
        if (withGuard) {
            guard = std::make_shared<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), fast());
            worker->setSessionGuard(guard);
        }
        worker->start(pair.client, 501);
    }
    void policy(bool active, bool wake) { broker.write(Wire::frame(Wire::DisplayPolicy{++revision, active, wake})); }
};
}

class MacWorkerWakeLockTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theBrokersPolicyReachesTheGuard()
    {
        Rig rig;
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        QVERIFY(rig.guard->holdingAwake());
        rig.policy(false, false);
        QTRY_VERIFY(!rig.guard->viewerActive());
    }

    void aStaleDisplayPolicyChangesNothing()
    {
        Rig rig;
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{5, true, true}));
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{3, false, false})); // older revision
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{5, false, false})); // same revision again
        QTest::qWait(200);
        QVERIFY(rig.guard->viewerActive());
        QCOMPARE(rig.session->requests, 0);
    }

    void aMalformedDisplayPolicyEndsTheWorker()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::DisplayPolicy, QByteArray(3, 'x')));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void anIdleWorkerWithoutAScreenKeepsWaitingInsteadOfEnding()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(false, false); // the broker has spoken: nobody watches
        QTRY_VERIFY(rig.guard && rig.source->starts >= 1);
        const int starts = rig.source->starts;
        rig.source->fail(FrameSource::Failure::Kind::Fatal); // the display is asleep and capture gave up
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > starts, 2000); // tried again by itself
        const int retried = rig.source->starts;
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > retried, 2000);
        QCOMPARE(finished.size(), 0); // never ended: launchd has nothing to flap
    }

    void aViewerWakesTheIdleWorkerAtOnce()
    {
        Rig rig;
        rig.policy(false, false);
        QTRY_VERIFY(rig.source->starts >= 1);
        rig.worker->setIdleRetryInterval(60000); // the timer would not fire in this test
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTest::qWait(100);
        const int starts = rig.source->starts;
        rig.policy(true, true);
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > starts, 1000);
        QVERIFY(rig.power->calls.contains(QStringLiteral("wake")));
    }

    void aFatalSourceWithAViewerStillEndsTheWorker()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 4000);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void aFatalSourceBeforeAnyPolicyStillEndsTheWorker()
    {
        Rig rig; // no DisplayPolicy seen: the old rule stands
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
    }

    void aWorkerThatHadAViewerLocksBeforeItReportsFinished()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        QTest::qWait(30);
        QCOMPARE(finished.size(), 0); // the lock is not confirmed yet
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QVERIFY(rig.session->locked);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void aWorkerThatNeverHadAViewerDoesNotLockWhenItEnds()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(rig.session->requests, 0);
    }

    void aWorkerWithoutAGuardEndsAsBefore()
    {
        Rig rig(false);
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true); // ignored, as before
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void aMarkerFromTheLastSessionLocksAtStart()
    {
        QTemporaryDir directory;
        auto power = std::make_shared<FakePower>();
        auto session = std::make_shared<FakeSession>();
        auto marker = std::make_shared<MarkerState>();
        marker->content = session->id; // the previous worker died with a session open
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QLocalSocket broker;
        broker.setSocketDescriptor(pair.server);
        MacWorker worker(std::make_unique<FailingSource>(), std::make_unique<NoInput>(), Wire::EncoderCaps{});
        worker.setSessionGuard(std::make_shared<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), fast()));
        worker.start(pair.client, 501);
        QTRY_COMPARE_WITH_TIMEOUT(session->requests, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!marker->content.has_value(), 2000);
    }
};

QTEST_MAIN(MacWorkerWakeLockTest)
#include "MacWorkerWakeLockTest.moc"
```

Register in `autotests/MacTests.cmake`: replace `krdp_mac_test(MacWorkerInputTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)` (once) with that line followed by `krdp_mac_test(MacWorkerWakeLockTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)`. In `autotests/TestLabels.cmake` replace `MacSessionGuardTest MacSystemTest` (once) with `MacSessionGuardTest MacSystemTest MacWorkerWakeLockTest`. (The other Mac worker tests use `QTEST_MAIN` and `LocalPair.h` from the autotests folder the same way; copy `MacWorkerPermissionWatchTest`'s includes if the build asks for a header.) Build on the Mac. Expected: **FAIL to build**: `MacWorker` has no `setSessionGuard`.

- [ ] **Step 2: Put the guard sources into the worker library.** In `server/mac/CMakeLists.txt` replace `krdp_server_library(KRdpMacWorker BrokerLink.cpp)` (once) with `krdp_server_library(KRdpMacWorker BrokerLink.cpp SessionGuard.cpp FileSessionMarker.cpp)`.

- [ ] **Step 3: Change the worker header.** In `server/mac/MacWorker.h`:

Replace `#include "FrameSource.h"` (once) with:

```cpp
#include "DisplayWakePolicy.h"
#include "FrameSource.h"
```

and replace `#include "Permissions.h"` (once) with:

```cpp
#include "Permissions.h"
#include "SessionGuard.h"
```

Replace `    /** Takes over \a socketDescriptor and greets the broker as \a uid's desktop. False when it cannot be used. */` (once) with:

```cpp
    /**
     * The wake and lock decisions (plan 3). Without one the worker ignores the broker's DisplayPolicy, locks nothing and ends on a
     * fatal capture error, as before. Before start().
     */
    void setSessionGuard(std::shared_ptr<SessionGuard> guard) { m_guard = std::move(guard); }

    /** After a DisplayPolicy was seen and nobody watches, a capture that gave up is tried again this often instead of ending the worker (Ruling R6). */
    static constexpr int IdleRetryMs = 2000;
    /** Tests only: a shorter or longer retry interval. */
    void setIdleRetryInterval(int milliseconds) { m_idleRetry.setInterval(milliseconds); }

    /** Takes over \a socketDescriptor and greets the broker as \a uid's desktop. False when it cannot be used. */
```

Replace `    bool m_probeRunning = false; // one Accessibility probe at a time` (once) with:

```cpp
    bool m_probeRunning = false; // one Accessibility probe at a time
    std::shared_ptr<SessionGuard> m_guard;
    DisplayWakePolicy m_displayPolicy; // the newest accepted policy of this broker connection
    bool m_policySeen = false; // a policy arrived: the broker is paired and tells us who watches
    QTimer m_idleRetry; // capture gave up while nobody watches: try again quietly
    bool m_idleLogged = false;
```

and replace `    void recheckPermissions();` (once) with:

```cpp
    void recheckPermissions();
    void applyDisplayPolicy(const ConsoleWorkerWire::DisplayPolicy &policy);
```

- [ ] **Step 4: Change the worker code.** In `server/mac/MacWorker.cpp`:

(a) Replace `    connect(&m_permissionTimer, &QTimer::timeout, this, [this] { recheckPermissions(); });` (once) with:

```cpp
    connect(&m_permissionTimer, &QTimer::timeout, this, [this] { recheckPermissions(); });
    m_idleRetry.setInterval(IdleRetryMs);
    connect(&m_idleRetry, &QTimer::timeout, this, [this] {
        if (!m_finished) startSource();
    });
```

(b) In `start()`, replace the comment line `    // The Mac's own pointer is part of the picture (the capture draws it): the client shows none of its own.` (once) with:

```cpp
    if (m_guard) m_guard->recoverFromCrash(); // the last worker died during a session: lock the Mac now
    // The Mac's own pointer is part of the picture (the capture draws it): the client shows none of its own.
```

(c) In `sourceFailed`, replace
```cpp
    } else if (failure.kind == FrameSource::Failure::Kind::Fatal) {
        finish(1);
    }
```
with
```cpp
    } else if (failure.kind == FrameSource::Failure::Kind::Fatal) {
        if (m_guard && m_policySeen && !m_displayPolicy.current().active) {
            // Nobody watches and the screen cannot be captured now (a sleeping display). Ending would make launchd restart us every
            // second (2b-i, G8 and G10): wait quietly, and capture again when a viewer arrives or the timer fires (Ruling R6).
            if (!std::exchange(m_idleLogged, true)) qInfo() << "Screen capture: unavailable while nobody is connected; waiting for a viewer or the screen";
            m_idleRetry.start();
            return;
        }
        finish(1);
    }
```

(d) In `capture()`, at the top after `if (m_finished) return;`, add one line so a delivered picture ends the waiting:

```cpp
    if (m_finished) return;
    m_idleLogged = false;
    m_idleRetry.stop();
```

(e) In `handle()`, replace `    if (record.kind == Kind::Stop) {\n        finish(0);\n    } else if (record.kind == Kind::RequestKeyFrame) {` with:

```cpp
    if (record.kind == Kind::Stop) {
        finish(0);
    } else if (record.kind == Kind::DisplayPolicy) {
        const auto policy = ConsoleWorkerWire::displayPolicy(record);
        if (!policy) {
            qWarning() << "Malformed display policy from the broker (is it the paired version?)";
            finish(1);
            return;
        }
        applyDisplayPolicy(*policy);
    } else if (record.kind == Kind::RequestKeyFrame) {
```

(f) Add the new function just before `void MacWorker::finish(int exitCode)`:

```cpp
void MacWorker::applyDisplayPolicy(const ConsoleWorkerWire::DisplayPolicy &policy)
{
    if (!m_displayPolicy.accept(policy)) return; // stale, repeated or contradictory: changes nothing
    m_policySeen = true;
    if (m_guard) m_guard->setViewerPolicy(policy.active, policy.wakeEnabled);
    if (policy.active && m_idleRetry.isActive()) {
        m_idleRetry.stop(); // a viewer is waiting: capture again now, the display was just woken
        startSource();
    }
}
```

(g) Replace the whole `finish` function with:

```cpp
void MacWorker::finish(int exitCode)
{
    if (m_finished) return;
    m_finished = true;
    m_heartbeat.stop();
    m_permissionTimer.stop();
    m_idleRetry.stop();
    m_source->stop();
    m_encoder->close();
    m_input->releaseAll();
    m_socket.disconnectFromServer();
    if (!m_guard) {
        Q_EMIT finished(exitCode);
        return;
    }
    // Every way a session ends leaves the Mac locked (Ruling R1): the guard locks first, then the worker reports that it is done.
    m_guard->ending([self = QPointer<MacWorker>(this), exitCode] {
        if (self) Q_EMIT self->finished(exitCode);
    });
}
```

- [ ] **Step 5: Change `workermain.cpp`.** Anchors (each occurs once):

(a) Replace `#include "Step3Probe.h"` (added by Task 22) with:

```cpp
#include "FileSessionMarker.h"
#include "MacSystem.h"
#include "SessionGuard.h"
#include "Step3Probe.h"
```
and add `#include <QDir>` above `#include <QSocketNotifier>` (replace `#include <QSocketNotifier>` with `#include <QDir>\n#include <QSocketNotifier>`).

(b) Replace `    parser.addOption(sourceOption);` with:

```cpp
    parser.addOption(sourceOption);
    const QCommandLineOption lockOption(QStringLiteral("lock-on-disconnect"),
                                        QStringLiteral("Lock this Mac when the last client has gone: on or off."), QStringLiteral("on|off"),
                                        QStringLiteral("on"));
    parser.addOption(lockOption);
```

(c) Replace `    const bool useCapture = sourceName == QLatin1String("capture");` with:

```cpp
    const QString lockValue = parser.value(lockOption);
    if (lockValue != QLatin1String("on") && lockValue != QLatin1String("off")) {
        qCritical().noquote() << "Unknown --lock-on-disconnect" << lockValue << "(on or off)";
        return 2;
    }
    const bool useCapture = sourceName == QLatin1String("capture");
```

(d) Replace `        worker->setPermissions(std::shared_ptr<KRdp::Permissions>(KRdp::Permissions::system().release()));` with:

```cpp
        worker->setPermissions(std::shared_ptr<KRdp::Permissions>(KRdp::Permissions::system().release()));
        if (realInput) { // only the real worker wakes or locks this Mac; the test-pattern worker never does
            KRdp::SessionGuard::Options options;
            options.lockOnDisconnect = lockValue == QLatin1String("on");
            worker->setSessionGuard(std::make_shared<KRdp::SessionGuard>(
                KRdp::makeMacDisplayPower(), KRdp::makeMacScreenSession(),
                std::make_unique<KRdp::FileSessionMarker>(QDir::homePath() + QStringLiteral("/Library/Application Support/Farside/session-open")),
                options));
            qInfo().noquote() << "Wake and lock: lock on disconnect is" << lockValue;
        }
```

(e) In `server/mac/CMakeLists.txt` the worker already links `KRdpMacSystem` (Task 27) and `KRdpMacWorker` (now holding the guard). No change.

- [ ] **Step 6: Build and run on the Mac** (sync; unsigned block or helper `build` and `test`). Expected: builds clean; `MacWorkerWakeLockTest` 11/11; every earlier Mac test unchanged (especially `MacWorkerTest` incl. `aFatalSourceEndsTheWorkerAndATransientOneDoesNot`, `MacWorkerPermissionWatchTest`, `MacWorkerSeamTest`). If an old test now waits 1 s longer, that is the `ending` call with no session: it calls `done` at once, so a delay means the guard was given where it should not be.

- [ ] **Step 7: Check the command line (agent, no side effects).**

```bash
ssh -o BatchMode=yes $MAC 'B=~/dev/farside-spike/m2/build/bin/farside-worker.app/Contents/MacOS/farside-worker; $B --lock-on-disconnect maybe; echo rc=$?; $B --help | grep -A1 lock-on-disconnect'
```

Expected: the error line `Unknown --lock-on-disconnect maybe (on or off)`, `rc=2`, and the help line. Nothing else runs before the check.

- [ ] **Step 8: Linux sets** (nothing shared changed): unit 175, loopback 15/15, boundary clean.

- [ ] **Step 9: Commit.**

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add server/mac/MacWorker.h server/mac/MacWorker.cpp server/mac/workermain.cpp server/mac/CMakeLists.txt autotests/MacWorkerWakeLockTest.cpp autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac step 3: the worker follows the broker's display policy, waits quietly while the screen is gone, and locks when it ends" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacWorkerWakeLockTest` 11/11 and the full Mac suite green; [ ] Linux sets unchanged and green; [ ] the bad `--lock-on-disconnect` value exits 2; [ ] committed; [ ] no background task left running.

---

### Task 29: The services script and the two plist templates

**Built and tested:** Hal and Mac (a bash test with a fake `launchctl` and a fake root folder). **Untested after it:** every real `launchctl bootstrap`, the real reboot and login (gate C).

**Files:**
- Create: `scripts/mac/console-host.daemon.plist.in`, `scripts/mac/worker.service.agent.plist.in`, `scripts/mac/farside-services.sh`
- Create: `autotests/MacServicesScriptTest.sh`
- Modify: `autotests/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Produces: `farside-services.sh render|check|status` (an agent may run these) and `install|uninstall` (Steve, `sudo`). Environment: `FARSIDE_BUILD` (the folder with `farside-console-host` and `farside-worker.app`; default: `<owner home>/dev/farside-spike/m2/build/bin`), `FARSIDE_ADDRESS` (default `0.0.0.0`, Decision D5), `FARSIDE_CERT` and `FARSIDE_KEY` (default `/private/var/root/farside-test/server.crt` and `.key`, Decision D6), `FARSIDE_LOCK_ON_DISCONNECT` (`on` default, or `off`), `FARSIDE_OWNER` (default `$SUDO_USER`, else the current user). Test hooks: `FARSIDE_ROOT` (prefix for every system path), `FARSIDE_LAUNCHCTL` (the command used instead of `launchctl`), `FARSIDE_SERVICES_SOURCE_ONLY=1`.
- Labels: `io.github.westers.farside.console-host` (daemon), `io.github.westers.farside.worker` (agent). The agent's label differs from the hand-loaded `.test` one, so the two never collide by name; the script still refuses to install while the `.test` job is loaded (two workers would fight over the broker socket).

- [ ] **Step 1: Write the plist templates**

Create `scripts/mac/console-host.daemon.plist.in`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>io.github.westers.farside.console-host</string>
    <key>ProgramArguments</key>
    <array>
        <string>@BIN@/farside-console-host</string>
        <string>--worker</string>
        <string>@BIN@/farside-worker.app</string>
        <string>--certificate</string>
        <string>@CERT@</string>
        <string>--certificate-key</string>
        <string>@KEY@</string>
        <string>--address</string>
        <string>@ADDRESS@</string>
    </array>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><true/>
    <key>ThrottleInterval</key><integer>5</integer>
    <key>ProcessType</key><string>Background</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>@LOGDIR@/console-host.log</string>
    <key>StandardErrorPath</key><string>@LOGDIR@/console-host.log</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
</dict>
</plist>
```

Create `scripts/mac/worker.service.agent.plist.in`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>io.github.westers.farside.worker</string>
    <key>ProgramArguments</key>
    <array>
        <string>@WORKER@/Contents/MacOS/farside-worker</string>
        <string>--lock-on-disconnect</string>
        <string>@LOCK@</string>
    </array>
    <key>LimitLoadToSessionType</key><string>Aqua</string>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><true/>
    <key>ThrottleInterval</key><integer>1</integer>
    <key>ProcessType</key><string>Interactive</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>@LOGDIR@/worker.log</string>
    <key>StandardErrorPath</key><string>@LOGDIR@/worker.log</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
</dict>
</plist>
```

- [ ] **Step 2: Write the failing test**

Create `autotests/MacServicesScriptTest.sh`:

```bash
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
```

Make it executable. Register: in `autotests/CMakeLists.txt` replace `find_program(KREADCONFIG6_EXECUTABLE kreadconfig6)` (once) with:

```cmake
if(BASH_EXECUTABLE)
    add_test(NAME MacServicesScriptTest COMMAND ${BASH_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/MacServicesScriptTest.sh ${CMAKE_SOURCE_DIR}/scripts/mac/farside-services.sh)
    set_tests_properties(MacServicesScriptTest PROPERTIES TIMEOUT 60)
endif()

find_program(KREADCONFIG6_EXECUTABLE kreadconfig6)
```

In `autotests/MacTests.cmake` replace `krdp_mac_test(MacWorkerWakeLockTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)` (once) with that line followed by:

```cmake
add_test(NAME MacServicesScriptTest COMMAND /bin/bash ${CMAKE_CURRENT_SOURCE_DIR}/MacServicesScriptTest.sh ${CMAKE_SOURCE_DIR}/scripts/mac/farside-services.sh)
set_tests_properties(MacServicesScriptTest PROPERTIES TIMEOUT 60)
```

and in `autotests/TestLabels.cmake` replace `MacSystemTest MacWorkerWakeLockTest` (once) with `MacSystemTest MacWorkerWakeLockTest MacServicesScriptTest`. Run it on Hal: `bash $W/autotests/MacServicesScriptTest.sh $W/scripts/mac/farside-services.sh`. Expected: **FAIL** ("No such file").

- [ ] **Step 3: Write the script**

Create `scripts/mac/farside-services.sh` (mode 0755):

```bash
#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Farside's two launchd services on this Mac (plan 3):
#   console-host  LaunchDaemon  /Library/LaunchDaemons   root, starts at boot, listens on port 3391
#   worker        LaunchAgent   /Library/LaunchAgents    the console user, starts at every login (Aqua session only)
#   render     writes the two plists to a scratch folder and checks them          (safe for an agent)
#   check      checks the build folder, the certificate and the settings           (safe for an agent)
#   status     shows what launchd knows and the log tails; changes nothing        (safe for an agent)
#   install    STEVE, sudo: writes both plists and loads both jobs
#   uninstall  STEVE, sudo: unloads both jobs and removes both plists (logs stay)
# The login window is NOT served here: no worker can run before somebody logs in (stage 2 of the spec).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${FARSIDE_ROOT:-}"                       # test hook: prefix for every system path
LAUNCHCTL="${FARSIDE_LAUNCHCTL:-launchctl}"    # test hook
DLABEL="io.github.westers.farside.console-host"
ALABEL="io.github.westers.farside.worker"
TEST_LABEL="io.github.westers.farside.worker.test"
DPLIST="$ROOT/Library/LaunchDaemons/$DLABEL.plist"
APLIST="$ROOT/Library/LaunchAgents/$ALABEL.plist"
DLOGDIR="$ROOT/var/log/farside"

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
    case "$ADDRESS" in
        *[!0-9.]*) die "FARSIDE_ADDRESS must be an IPv4 address, not '$ADDRESS'" ;;
        "") die "FARSIDE_ADDRESS is empty" ;;
    esac
    [ -n "$OWNER_HOME" ] || die "cannot find the home folder of $OWNER"
}

lint() { if command -v plutil >/dev/null 2>&1; then plutil -lint "$@" >/dev/null; fi; }

# render <daemon plist path> <agent plist path>
render_to() {
    validate
    sed -e "s|@BIN@|$(sub "$BUILD")|g" -e "s|@CERT@|$(sub "$CERT")|g" -e "s|@KEY@|$(sub "$KEY")|g" \
        -e "s|@ADDRESS@|$(sub "$ADDRESS")|g" -e "s|@LOGDIR@|$(sub "$DLOGDIR")|g" \
        "$HERE/console-host.daemon.plist.in" >"$1"
    sed -e "s|@WORKER@|$(sub "$BUILD/farside-worker.app")|g" -e "s|@LOCK@|$LOCK|g" -e "s|@LOGDIR@|$(sub "$ALOGDIR")|g" \
        "$HERE/worker.service.agent.plist.in" >"$2"
    lint "$1" "$2"
}

check() {
    validate
    [ -x "$BUILD/farside-console-host" ] || [ -f "$BUILD/farside-console-host" ] || die "no broker at $BUILD/farside-console-host"
    [ -d "$BUILD/farside-worker.app" ] || die "no worker bundle at $BUILD/farside-worker.app"
    if [ -z "$ROOT" ]; then
        codesign --verify --strict "$BUILD/farside-worker.app" 2>/dev/null || die "the worker bundle is not validly signed"
        codesign --verify --strict "$BUILD/farside-console-host" 2>/dev/null || die "the broker is not validly signed"
    fi
    # The certificate may be in a root-only folder: a normal user cannot look, so only a root run (or a test) checks it.
    if [ "$(id -u)" = 0 ] || [ -n "$ROOT" ]; then
        [ -f "$CERT" ] || die "no certificate at $CERT"
        [ -f "$KEY" ] || die "no certificate key at $KEY"
    fi
    echo "check: ok (build $BUILD, address $ADDRESS, lock on disconnect $LOCK)"
}

is_loaded() { "$LAUNCHCTL" print "$1" >/dev/null 2>&1; }

install_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "install needs sudo"
    check
    is_loaded "gui/$OWNER_UID/$TEST_LABEL" && die "the hand-loaded test worker ($TEST_LABEL) is loaded; run 'farside-agent.sh unload' first (two workers would fight over the broker socket)"
    if [ -z "$ROOT" ] && command -v lsof >/dev/null 2>&1; then
        if lsof -nP -iTCP:3391 -sTCP:LISTEN >/dev/null 2>&1 && ! is_loaded "system/$DLABEL"; then
            die "something already listens on port 3391 (a broker started by hand?); stop it first"
        fi
    fi
    mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents" "$DLOGDIR" "$ALOGDIR"
    chmod 755 "$DLOGDIR"
    if [ -z "$ROOT" ]; then chown "$OWNER" "$ALOGDIR"; chmod 700 "$ALOGDIR"; fi
    local scratch
    scratch="$(mktemp -d)"
    trap 'rm -rf -- "${scratch:?}"' EXIT
    render_to "$scratch/d.plist" "$scratch/a.plist"
    # A job that is already loaded is booted out first, so the new plist takes effect.
    "$LAUNCHCTL" bootout "system/$DLABEL" 2>/dev/null || true
    "$LAUNCHCTL" bootout "gui/$OWNER_UID/$ALABEL" 2>/dev/null || true
    install -m 644 "$scratch/d.plist" "$DPLIST"
    install -m 644 "$scratch/a.plist" "$APLIST"
    if [ -z "$ROOT" ]; then chown root:wheel "$DPLIST" "$APLIST"; fi
    "$LAUNCHCTL" bootstrap system "$DPLIST"
    # The agent loads into the owner's login session. Without one (nobody logged in) it loads by itself at the next login.
    if "$LAUNCHCTL" print "gui/$OWNER_UID" >/dev/null 2>&1 || [ -n "$ROOT" ]; then
        "$LAUNCHCTL" bootstrap "gui/$OWNER_UID" "$APLIST"
    else
        echo "install: $OWNER is not logged in; the worker loads at the next login"
    fi
    echo "install: done. Logs: $DLOGDIR/console-host.log and $ALOGDIR/worker.log"
}

uninstall_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "uninstall needs sudo"
    "$LAUNCHCTL" bootout "gui/$OWNER_UID/$ALABEL" 2>/dev/null || true
    "$LAUNCHCTL" bootout "system/$DLABEL" 2>/dev/null || true
    rm -f -- "$DPLIST" "$APLIST"
    echo "uninstall: done. The logs stay in $DLOGDIR and $ALOGDIR"
}

status() {
    local label domain
    for domain in "system/$DLABEL" "gui/$OWNER_UID/$ALABEL"; do
        echo "== $domain"
        "$LAUNCHCTL" print "$domain" 2>&1 | grep -E 'state|pid|last exit code|runs|path' | head -n 8 || echo "not loaded"
    done
    echo "== plists"
    ls -l "$DPLIST" "$APLIST" 2>&1 || true
    for label in "$DLOGDIR/console-host.log" "$ALOGDIR/worker.log"; do
        [ -f "$label" ] && { echo "--- $label (last 15 lines)"; tail -n 15 "$label"; }
    done
    return 0
}

[ "${FARSIDE_SERVICES_SOURCE_ONLY:-}" = 1 ] && return 0 2>/dev/null
case "${1:-}" in
    render) scratch="$(mktemp -d)"; render_to "$scratch/console-host.plist" "$scratch/worker.plist"; echo "render: ok ($scratch)"
            if [ -n "$ROOT" ]; then mkdir -p "$ROOT/Library/LaunchDaemons" "$ROOT/Library/LaunchAgents"
                cp "$scratch/console-host.plist" "$DPLIST"; cp "$scratch/worker.plist" "$APLIST"; fi
            rm -rf -- "${scratch:?}" ;;
    check) check ;;
    status) status ;;
    install) install_services ;;
    uninstall) uninstall_services ;;
    *) echo "usage: $0 render|check|status|install|uninstall" >&2; exit 2 ;;
esac
```

Notes on the script (not code): `render` writes into the real system folders only when `FARSIDE_ROOT` is set (the test); normally it prints the scratch folder and removes it, so an agent's `render` never writes under `/Library`. Step 6 of the test deliberately uses `check` with the certificate missing: under a normal user `check` skips the certificate (a non-root user cannot look into `/private/var/root`), under `install` (root) it is enforced.

- [ ] **Step 4: Run the test on Hal and the Mac.**

```bash
chmod +x $W/scripts/mac/farside-services.sh $W/autotests/MacServicesScriptTest.sh
bash $W/autotests/MacServicesScriptTest.sh $W/scripts/mac/farside-services.sh
```

Expected: `MacServicesScriptTest: all checks passed`. Then on the Mac (sync first): the same command with the Mac paths. Fix the script, not the test, if a check fails; the one portability point is `install -m 644 src dst` (both BSD and GNU have it) and `ls -l | cut -c1-10`.

- [ ] **Step 5: The real plist lint and a dry look (agent, Mac, read-only).**

```bash
ssh -o BatchMode=yes $MAC 'S=~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh; $S render && $S check; $S status | head -n 12'
```

Expected: `render: ok` (plutil lints both), `check: ok (build ... address 0.0.0.0, lock on disconnect on)`, status shows both jobs `not loaded`. The agent does not run `install`.

- [ ] **Step 6: Linux sets** (one more unit test: the script test): unit 176, loopback 15/15, boundary clean.

- [ ] **Step 7: Commit.**

```bash
cd /home/westers/dev/krdp/.work/macos-step3
git add scripts/mac/console-host.daemon.plist.in scripts/mac/worker.service.agent.plist.in scripts/mac/farside-services.sh autotests/MacServicesScriptTest.sh autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac step 3: launchd services (boot daemon for the broker, login agent for the worker) with an install script" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacServicesScriptTest` passes on Hal and on the Mac; [ ] `render` and `check` pass on the Mac with plutil; [ ] the agent ran no `install`; [ ] committed; [ ] no background task left running.

---

### Task 30: Checkpoint before anything goes live

**Built and tested:** Hal and Mac, no new code. This is the stop between "all unit tests pass" and "Steve installs services on his daily Mac".

**Files:** none (evidence only).

- [ ] **Step 1: Full Mac suite, signed build.** Helper `build`, then `test`. Expected: all pass; write the total into `baseline.md` next to the Task 21 total (difference = this plan's new tests: 11 + 26 + 2 + 11 + 1 = 51 test functions, 5 new ctest entries on the Mac, 3 on Hal).

- [ ] **Step 2: Review the diff for the Review Focus list.** The agent reads `git -C $W diff c12d16a0..HEAD --stat` and the new files once, answering the five Review Focus questions with a file and line for each (evidence gathering for the next step). In particular it checks: no log line prints a key, a character or a password; no call to `requestLock`, `wake` or `holdAwake` happens in a test other than through the fakes; `finish()` always ends in exactly one `finished` signal.

- [ ] **Step 3: [Jev] classify each new log line.** For every `qInfo`, `qWarning` and `qCritical` line the diff adds (collected by `git diff c12d16a0..HEAD -- server/mac | grep '^+.*q\(Info\|Warning\|Critical\)'`), the question is "does this line print a secret, a typed character, a key code, a password or the lock-screen content: yes or no". Offload one line per question to the `jev-offload` skill. Expected: all "no". Any "yes" or a probability under 0.9 is read by the agent and fixed in the code, with a test where a test fits.

- [ ] **Step 4: Dry-run the install script against the real Mac without installing.** `FARSIDE_ROOT=/var/tmp/farside-dry` is not used on the Mac; the agent only runs `render`, `check`, `status` (Task 29 Step 5). Record again.

- [ ] **Step 5: Report to Steve, and wait.** The agent writes a short note ("unit tests green on Hal and the Mac; probes' verdicts: ...; gate C is next and needs you at the Mac for about 40 minutes plus one reboot") into `live-results.md` and stops until Steve says go.

**Definition of Done:** [ ] totals recorded; [ ] the Review Focus answers with file and line; [ ] the [Jev] pass done and any "yes" fixed; [ ] Steve's "go" for gate C; [ ] no background task left running.

---
### Task 31: Prepare live gate C

**Built and tested:** Mac (signed build), read-only checks. No new code.

**Files:** `evidence/2026-12-11-macos-step3/live-results.md` (the gate table, filled in during Task 32).

- [ ] **Step 1: Signed build of the final tree.** Sync, then the helper `build` and `test` (Steve's helper must run). Expected: all Mac tests pass; `codesign --verify --strict` passes for `farside-worker.app` and `farside-console-host`; the signature authority is "Farside Local Signing" (so the Screen Recording and Accessibility grants still hold). Record `shasum -a 256` of both binaries in `live-results.md`.

- [ ] **Step 2: Check the install would work.** `ssh -o BatchMode=yes $MAC '~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh check'`. Expected `check: ok`. If Decision D4 became (b) (Task 24 STOP), the copy step is built and tested before this task; do not go on.

- [ ] **Step 3: Write the gate table into `live-results.md`** (copy the table of Task 32, one row per check, columns "Check", "Who", "Pass criterion", "Result", "Evidence"). Result stays empty until the check runs.

- [ ] **Step 4: Confirm the SSH recovery route again and the Mac's starting state.** Steve's "recovery route confirmed" from Task 21 is dated today. The agent reads `pmset -g assertions`, `launchctl print gui/501/io.github.westers.farside.worker.test` and `ls -l /Library/LaunchDaemons /Library/LaunchAgents` (read-only) and writes them down. Expected: no Farside plist in either folder; if the hand-loaded test worker or a hand-started broker is running, Steve stops them in Task 32 C0.

- [ ] **Step 5: Tell Steve what the gate costs.** About 60 minutes in total: 40 minutes at the Mac or at Hal with the client, one logout and login, one reboot with the FileVault password, and one 12-minute wait. The Mac will lock itself several times; he needs the Mac's password at the keyboard.

**Definition of Done:** [ ] signed build verified and hashes recorded; [ ] `check: ok`; [ ] gate table written; [ ] starting state recorded; [ ] Steve said "go"; [ ] no background task left running.

---

### Task 32: Live gate C (Steve at the Mac, the agent reads the logs)

**Rules for the whole gate.** Steve runs every command that installs, loads, unloads, kills, locks, wakes, sleeps or reboots, and he runs the client on Hal. The agent reads logs and `pmset`/`launchctl print` output over `ssh -o BatchMode=yes` and fills in the table; it posts no input, locks nothing and changes no power setting. Every secret stays out of the evidence: the logs hold no keys and no passwords by design (Task 30 Step 3 checked it); the agent still reads each excerpt before saving it.

**Log commands (agent, read-only).**

```bash
export MAC=westers@192.168.48.20
ssh -o BatchMode=yes $MAC 'tail -n 60 ~/Library/Logs/Farside/worker.log'
ssh -o BatchMode=yes $MAC 'tail -n 60 /var/log/farside/console-host.log'
ssh -o BatchMode=yes $MAC 'pmset -g assertions | grep -iE "Farside|PreventUserIdle|caffeinate"'
ssh -o BatchMode=yes $MAC 'ioreg -n Root -d1 | grep -i IOConsoleLocked'
ssh -o BatchMode=yes $MAC 'launchctl print system/io.github.westers.farside.console-host | grep -E "state|pid|runs|last exit"; launchctl print gui/501/io.github.westers.farside.worker | grep -E "state|pid|runs|last exit"'
ssh -o BatchMode=yes $MAC 'ls -t ~/Library/Logs/DiagnosticReports /Library/Logs/DiagnosticReports 2>/dev/null | head -n 5'
```

**The checks.** Times are from the log's own timestamps. "Locked" means `IOConsoleLocked` is true and the Mac shows its lock screen.

| # | Who | Check | Pass criterion |
|---|---|---|---|
| C0 | Steve | Before anything: stop the hand-started broker (Ctrl-C in its terminal), run `farside-agent.sh unload`, run `pkill -x caffeinate`. Agent reads `pmset -g assertions`. | No `caffeinate`, no Farside assertion; port 3391 has no listener (`ssh $MAC 'lsof -nP -iTCP:3391 -sTCP:LISTEN'` prints nothing). |
| C1 | Steve, then agent | `sudo ~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh install`, then the agent runs `farside-services.sh status`. | Both jobs `state = running` with a pid; both plists exist, `root:wheel 644`; `worker.log` shows "Wake and lock: lock on disconnect is on" and the worker connected to the broker. |
| C2 | Steve | The Mac is unlocked, awake. From Hal, connect the Farside client to the Mac (Console, port 3391), see the Mac's desktop, then disconnect with the client's own Disconnect. Do not touch the Mac. | The Mac's own screen shows the lock screen within 3 s of the disconnect; the log shows "Lock: asked macOS ... through ..." then "Lock: the Mac is locked", then "Display wake: the hold is released"; `pmset -g assertions` after the lock shows no Farside assertion. |
| C3 | Steve | Connect again (the Mac is locked). Unlock it from the client by typing the Mac's password (2b-ii input). Work for a minute. | The client shows the lock screen, then the desktop after the password; the log shows at most one "Display wake" start line for the session and no repeated "policy" flaps or "waiting for a viewer" lines while connected (the open question of the DisplayPolicy flapping is answered here: record the log lines). |
| C4 | Steve | Lock the Mac at its keyboard (Control-Command-Q), then `pmset displaysleepnow`, wait 10 s (the monitor is dark). From Hal connect the client. | The client shows the lock screen within 8 s of connecting; the monitor at the Mac lights up; the log shows "Display wake: a viewer is connected, the display is woken and held awake"; `pmset -g assertions` during the session lists `PreventUserIdleDisplaySleep` named "Farside remote session". After a disconnect it locks again and the assertion is gone. |
| C5 | Steve | Stay connected for 12 minutes without touching the Mac or the client (the Mac's own display-sleep setting is 10 minutes). | The picture is still live at 12 minutes (the client shows the clock or a changing window); the monitor never went dark (Steve looks at 11 minutes); the worker did not restart (`runs` unchanged in `launchctl print`). |
| C6 | Steve | While connected, at the Mac: `pmset displaysleepnow`. | The monitor lights again within 4 s on its own and the client picture continues; the log shows "the display went to sleep during a session; waking it" once. |
| C7 | Steve | Connect, then kill the client hard on Hal (`kill -9` of the client process, or unplug Hal's network for 20 s). | The Mac locks within 12 s of the broker noticing the loss (the broker's own timeout applies; record the seconds); no worker restart; a new connection afterwards works. |
| C8 | Steve | Connect, then `launchctl kill SIGKILL gui/501/io.github.westers.farside.worker` at the Mac (or over ssh). | launchd restarts the worker within 10 s; the new worker's log shows "Session marker: the previous worker ended during a session; locking this Mac" and the Mac locks; the marker file is gone afterwards (`ls ~/Library/Application\ Support/Farside` shows no `session-open`). The client reconnects by itself or Steve reconnects. |
| C9 | Steve | Connect, then (a) `launchctl kill SIGTERM gui/501/io.github.westers.farside.worker`, wait for the lock and the restart; reconnect; (b) `sudo launchctl kickstart -k system/io.github.westers.farside.console-host`. | (a) the Mac locks before the worker exits (log order: "Lock: the Mac is locked" then exit), launchd restarts it. (b) the worker reconnects to the new broker within 15 s, the client can connect again, nothing is left locked wrongly. |
| C10 | Steve | Log out at the Mac (Apple menu). Wait 20 s. From Hal try to connect. Then log in again at the Mac and, without touching anything else, from Hal connect. | While logged out: the client is refused with the clear message that nobody is logged in (the message the broker already sends for "no session"; the login window is deferred, Ruling R9) and nothing crashes; after login: `launchctl print gui/501/io.github.westers.farside.worker` shows the worker running with no manual command, and the client connects with no permission prompt on the Mac. |
| C11 | Steve | Connect a client, then restart the Mac from the Apple menu while it is connected. Type the FileVault password at the Mac, log in, and connect again from Hal. | The broker is running **before** login (`/var/log/farside/console-host.log` has a start time earlier than the login time; record both and the seconds from boot to "listening"); after login the worker runs with no manual command; the Mac does not lock itself right after login; the client connects and shows the desktop. (A marker left by a killed worker and discarded after a reboot is covered by the unit test `recoveryDiscardsAMarkerFromAnotherBootOrLogin` only; the log line "It is from an earlier boot or login; discarded" is recorded if it appears.) |
| C12 | Agent, from the log, and Steve | Record every macOS permission or security prompt seen in C1 to C11 (Screen Recording, Accessibility, "allow Farside to find devices on the local network", a firewall prompt for `farside-console-host`). | No prompt blocks a check. Any prompt is written down with when it appeared; a firewall prompt answered "Allow" by Steve is recorded (the daemon's first start after install may raise one). |
| C13 | Steve | Switch locking off: `sudo env FARSIDE_LOCK_ON_DISCONNECT=off ~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh install`, connect, disconnect. Then switch it on again with `install` without the variable. | With off: the Mac stays unlocked after the disconnect, the log says "lock on disconnect is off", the hold is released at once. With on again: C2 behaviour returns. |
| C14 | Steve | Decision D8: either `sudo farside-services.sh uninstall` (hand-loaded test route works again), or leave the services installed. | After uninstall: both jobs gone from `launchctl print`, no Farside plist in either folder, the hand-loaded route works as in 2b-ii. After "leave": status shows both running. |

- [ ] **Step 1: Run C0 and C1.** Steve runs; the agent reads and records. Stop if C1 does not pass: report the two logs and `status` output. Likely causes already known: the broker could not read the certificate (the log says so), a firewall prompt waiting at the Mac, or the worker's grant (run `farside-agent.sh grant` as in 2a if the log says a permission is missing).

- [ ] **Step 2: Run C2 to C9, one at a time.** After each, the agent reads the log excerpts (commands above), and records "pass" or "fail" with the excerpt in `live-results.md`. A failed check stops the sequence: the agent reports which row, with the excerpt, and Steve decides to go on or to stop. If the Mac keeps locking again in a loop, Steve uses the recovery table of Task 21.

- [ ] **Step 3: [Jev] check each pass criterion against its evidence.** For each row C1 to C11 and C13, the agent builds a small state: the criterion text (quoted from the table) and the log excerpt (quoted, secrets removed). The question to Jev is "does the quoted evidence show that the criterion holds: yes or no". Run with `jev-offload`, one row per question. The agent compares with its own reading. A disagreement, or any answer under 0.9, is read by the agent again and noted in the table; Jev never turns a "fail" into a "pass" by itself.

- [ ] **Step 4: Run C10 and C11 (logout and reboot).** These end the SSH session in the middle. The agent waits for Steve's "back at the desktop" and then reads the logs from the start of the check.

- [ ] **Step 5: Run C12 to C14.**

- [ ] **Step 6: Cores and crash reports.** The agent reads `ls -t ~/Library/Logs/DiagnosticReports /Library/Logs/DiagnosticReports | head` (read-only) and compares with the starting list of Task 21. Expected: no new `farside` report. A new one is listed in the report, not opened here; Steve decides.

**Definition of Done:** [ ] every row has Result and Evidence in `live-results.md`; [ ] the three open facts are answered in the file: the DisplayPolicy flap count (C3), the broker's behaviour towards a worker that lingers (C7 and C9), and the seconds from boot to the broker listening (C11); [ ] no new crash report or core, or listed; [ ] Steve decided D8 and the Mac is in that state; [ ] the Mac is unlocked and awake at the end; [ ] no background task left running (no `ssh` tail in the background).

---

### Task 33: Final review, Sol gate, evidence, cleanup, merge

**Built and tested:** Hal and Sol (Linux sets), Mac (final suite).

**Files:**
- Delete: `server/mac/Step3Probe.h`, `server/mac/Step3Probe.cpp`, `scripts/mac/step3-probe.sh`, `scripts/mac/step3-launchd-probe.sh`
- Modify: `server/mac/workermain.cpp`, `server/mac/CMakeLists.txt` (remove the probe lines)
- Create: `/home/westers/dev/farside/evidence/2026-12-11-macos-step3/SUMMARY.md`; modify `/home/westers/dev/farside/HANDOFF-CODEX.md` (new top entry in section 8)

- [ ] **Step 1: Remove the probe code (Decision D10 option a).** Delete the four files with `git rm`. In `server/mac/workermain.cpp` remove the line `#include "Step3Probe.h"` and the line `    if (KRdp::wantsStep3Probe(argc, argv)) return KRdp::runStep3Probe(argv[2]); // throwaway, Task 33 removes it`. In `server/mac/CMakeLists.txt` replace `add_executable(farside-worker MACOSX_BUNDLE workermain.cpp Step3Probe.cpp)` with `add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)` and remove the line that begins `target_link_libraries(farside-worker PRIVATE "-framework IOKit"` (`KRdpMacSystem` already carries both frameworks). Check: `grep -rn "Step3Probe\|step3-probe\|step3-launchd" $W --include='*' -l | grep -v '^.*\.git/'` prints only the plan file. On the Mac sync, rebuild, run the full suite again. Expected: green, same total as Task 30. If Steve chose D10 (b), keep `state` only (the plan then lists what stays).

- [ ] **Step 2: Whole-branch review.** The agent starts a fresh `pr-review-toolkit:code-reviewer` (Sonnet, high) with only this brief: "Review `git diff c12d16a0..HEAD` in `/home/westers/dev/krdp/.work/macos-step3` against the five Review Focus items of the plan file; report bugs with file and line; do not edit." The agent reads the report, fixes real findings with a test each, and records what it did not act on and why. Re-run Step 1's suite after any fix.

- [ ] **Step 3: Linux sets on Hal** (unit and loopback only, no daemon tests on Hal):

```bash
export W=/home/westers/dev/krdp/.work/macos-step3
TMPDIR=/var/tmp nice -n 19 cmake --build $W/build -j8 2>&1 | tail -n 3
TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen ctest --test-dir $W/build -L unit -j2 2>&1 | tail -n 6
TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen ctest --test-dir $W/build -L loopback 2>&1 | tail -n 4
```

Expected: unit 176/176, loopback 15/15, `platform boundary: clean` (the boundary check as in Task 21 Step 2).

- [ ] **Step 4: Sol gate (full suite).** The Linux CMake registrations changed (three new tests), so the full suite runs on Sol, never on Hal. The agent syncs the branch to Sol with a git bundle (as in 2b-ii's closing task: `git -C $W bundle create /var/tmp/step3.bundle c12d16a0..macos-step3`, copy, `git fetch` into a scratch clone on Sol under `/var/tmp`), builds Release, runs `ctest -j1` with `TMPDIR=/tmp/s3` (short path: the 107-byte socket limit), and records the totals. Expected: the 2b-ii Sol total plus the three new tests (the exact number is read from the 2b-ii evidence), 0 failures; known flakes are named in HANDOFF section 8. The agent removes the scratch clone and the bundle afterwards (own folders only, `${var:?}`).

- [ ] **Step 5: [Jev] classify the Sol and Mac failures, if any.** For each failing or skipped test name: first the agent collects the test's last 20 log lines (evidence), then asks "is this failure listed as known in HANDOFF section 8: yes or no", one per question. Anything "no" is investigated by the agent, not by Jev.

- [ ] **Step 6: Evidence and HANDOFF.** Write `SUMMARY.md` (what was built, the probe verdicts, the gate table, test totals on Hal, Mac and Sol, what was NOT exercised: a Mac that is never logged in after reboot (login window), several users, a non-default shortcut for Control-Command-Q, a client connected across a Mac suspend, Wake on LAN) and add the top entry to HANDOFF section 8. Copy the two probe logs and `live-results.md` there. No secrets.

- [ ] **Step 7: Cleanup pass (housekeeping rule).** List, then remove only our own: the Sol scratch clone and bundle; `/var/tmp/step3.bundle` on Hal; the Hal build folder `$W/build` stays until the merge, then goes with the worktree; the Mac's `~/dev/farside-spike/m2/agent/io.github.westers.farside.step3probe.plist` and the probe logs (copied to evidence first); `/var/log/farside-probe` (Steve: `sudo rm -r /var/log/farside-probe`, named and checked first). Check for new cores on Sol and for new `DiagnosticReports` on the Mac. Report what was found and removed.

- [ ] **Step 8: Merge, only if Steve says yes (Decision D9).** From `/home/westers/dev/krdp`: `git merge-base --is-ancestor master macos-step3 && git merge --ff-only macos-step3`; run the same Hal unit set on the merged `master`; then `git worktree remove .work/macos-step3` (copy untracked notes to `.moved-aside/worktree-leftovers/` first) and `git branch -d macos-step3`. Never push, never tag. If Steve says no, leave the branch and the worktree and say so in the report.

**Definition of Done:** [ ] probe code removed and the suite green on the Mac; [ ] review findings handled or listed; [ ] Hal unit 176/176, loopback 15/15; [ ] Sol full suite recorded, 0 failures or the known ones named; [ ] evidence and HANDOFF entry written; [ ] cleanup pass reported; [ ] merge done only with Steve's yes; [ ] no background task left running.

---

## What Steve does and what agents never do

Steve only (the plan names each step): start the build helper; `sudo ... farside-services.sh install` and `uninstall`; the two probe installs of Task 24; every lock, unlock, display-sleep, logout, reboot and FileVault password; the client on Hal and every connection to the Mac; `launchctl kill` and `kickstart`; stopping `caffeinate`; the answers to the macOS permission prompts; the decisions D1 to D10.

Agents never: connect a client to the Mac; post input on the Mac; lock, unlock or sleep it; run `sudo`; load or unload a launchd job; change a power setting; type or read the Mac's password; install anything on Hal; run daemon tests on Hal; push or tag.

## Spec coverage (step 3 of the spec)

| Spec item | Where it is covered |
|---|---|
| 4.2 wake on connect, keep awake while connected, release on disconnect, not the shared `caffeinate` | Tasks 23, 26, 27, 28; checks C4, C5, C6 |
| 4.2 a locked and asleep Mac must show the lock screen (Console contract) | Task 23 W2; check C4 |
| 4.2 lock on disconnect, method chosen by a probe, "lock failed" reported | Tasks 22, 26, 27; Ruling R11 and Decision D7; checks C2, C7, C8, C9 |
| 5 broker as `LaunchDaemon`, worker as `LaunchAgent`, installed by a script | Tasks 24, 29; check C1 |
| 5 survives logout and login, and reboot | Task 24 probe; checks C10, C11 |
| 5 login window deferred to stage 2 (no worker before login) | Scope, Ruling R9; check C10 |
| 5 no user-writable code run by root in the final product | Decision D4 (step 3 accepts the build tree, step 6 fixes it) |
| 7 tests with fakes for platform seams; behaviour from launchd differs from a probe app | Tasks 25 to 29 (fakes); Tasks 22 to 24 (probes run as launchd jobs) |
| Done when: works after logout/login and a reboot (with login at the Mac) | Task 32, C10 and C11 |

## Gaps and risks (what this plan cannot promise)

- Every code block is unverified text written without a compiler. Expect small fixes (a missing include, a Qt overload) at each "Expected: builds" step.
- The lock method list in Task 27 depends on Task 22. If macOS 27.2.1 has removed `SACLockScreenImmediate`, the keys method needs Accessibility and a Mac whose shortcut is still Control-Command-Q.
- `CGSessionCopyCurrentDictionary` may not carry a login-session number on this macOS; then the marker identity is the boot time only and a worker restarted after a logout and login could lock a fresh login once (the marker says "open"; Task 22's table records it).
- The broker's own timeout when a client vanishes (C7) decides how long the Mac stays unlocked after a network loss; this plan does not change it.
- Capture stays on all day (Decision D3), so the Mac's screen-recording indicator stays on and the encoder idles.
- The daemon runs the build tree as root at boot (Decision D4): fine for this one Mac, wrong for a product; step 6 replaces it.
- Wake on LAN and a Mac in system sleep are out of scope: a sleeping Mac cannot be reached at all; only the display sleeping is handled.
