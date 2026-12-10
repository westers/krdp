# Farside macOS Server, Plan 2b: Real Screen, Real Input, Signing, Live Unlock

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (the method Steve chose). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the Mac worker's test pattern and logging input with the real screen (ScreenCaptureKit) and real input (CGEvent), make the worker survive and report what real life does (permissions missing, display changes, silent streams, SIGTERM), sign the broker and worker with a self-made certificate so macOS permissions survive a rebuild, and run the live gate in which Steve unlocks the locked Mac from Hal.

**Architecture:** Plan 2a built the broker (root LaunchDaemon, PAM, TLS) and a worker (`farside-worker.app`, a LaunchAgent in the user's Aqua session) joined by the wire-24 socket, with `FrameSource`/`InputSink` seams and a test pattern behind them. 2b fills the seams. Capture is a small supervisor (plain C++, tested with a fake stream) around one ObjC++ file that is the only code talking to ScreenCaptureKit. Input is a keymap plus a planner (plain C++, tested without posting) around one ObjC++ file that is the only code calling CGEvent. Shared code changes are limited to reasons that reach the client and three small Console fixes, all with Linux sets as the gate.

**Tech Stack:** C++20, Qt 6.12 (Core, Gui, Network, Test), ObjC++ with ARC for ScreenCaptureKit/CoreGraphics/Carbon, VideoToolbox (2a), CMake/Ninja, `codesign`/`security` (system tools), Bash. Client side (Task 8 only): Qt/KF6 in `~/dev/krdp-client`.

**Spec:** `docs/superpowers/specs/2026-12-08-farside-macos-server-design.md` (sections 3, 4.3 to 4.5, 5, 6, "Notes from planning"). Plan 2a: `docs/superpowers/plans/2026-12-08-farside-macos-2-broker-and-login.md` (its "Plan 2b outline" at the end is the scope of this plan). Live results of 2a: `/home/westers/dev/farside/evidence/2026-12-08-macos-2a/live-results.md`. Spike code to read, never to copy blindly: `/home/westers/dev/farside/evidence/2026-12-08-macos-spike/server-probe/` and `SERVER-FINDINGS.md` next to it.

## Global Constraints

(Copied from plan 2a, unchanged.)

- Linux behaviour does not change (log lines, user-visible strings, timing). Every task that touches shared code ends with the Linux unit and loopback sets passing. Where 2b deliberately changes a Linux line or timing, the change is listed in Decision D8 and needs Steve's OK before its task starts.
- `server/consoleworker.cpp` gets no `#ifdef`s (spec 3.1). The Mac worker is separate code in `server/mac/`.
- `InputHandler` emits evdev codes; platforms translate from them.
- Broker and worker ship together. The wire stays `ConsoleWorkerWire::ProtocolVersion` 24 in this plan. If a task finds it must change a record, stop and report: a wire change bumps the version for both platforms and updates `previousWireVersionIsRefused`. (Task 3 adds a payload convention to the existing `Error` record, not a record or a field; see D9.)
- The Console port on macOS is **3391**. Never 3389. (The shared option table's default is "3389", so the Mac broker overrides it.)
- Sign-in is PAM; TLS only; NLA off; `ExtSecurity=false` (spec 4.1). Already true in `src/`; do not change it.
- Only the user whose desktop is on the console may connect. Anyone else, or nobody signed in, gets a refusal with a reason, never a black screen (spec 4.1).
- Unsupported features are not advertised (spec 4.7).
- Passwords, key codes and typed text are never logged. The broker writes no core files.
- The branch `macos-server` is not released, pushed or merged without Steve's OK. `pkg-kwin-6.6.7` (`da2280b2`) is not in this branch; merge it before any packaging.
- Hal (this workstation): build and `ctest -L unit` / `-L loopback` only. Never the daemon, gpu or full sets. Never touch `~/dev/krdp/build`, `~/dev/krdp/.deps`, installed services or `~/.config`.
- Full suite on Sol only (`ssh -o BatchMode=yes sol`). Never touch Sol's apt packages or holds.
- Mac (`westers@192.168.48.20`): no agent uses sudo, starts GUI apps, loads launchd jobs, captures the screen, posts input events, changes permissions, trust or keychains. Work only under `~/dev/farside-spike/`. Steps that need any of those are marked **Steve**. Unit tests never capture the screen or post input: they use fakes. (`Permissions::system().check()` only reads state and never prompts.)
- Every new test is added to `autotests/TestLabels.cmake`: tests that need no hardware (including the Mac ones that only read state or use fakes) in the `unit` list, tests that need the hardware encoder (like `MacWorkerTest`) in the `gpu` list.
- Every commit message ends with:

```
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM
```

2b adds these constraints:

- The signing identity's private key never leaves the Mac, is never in a repository, an argument list, a log or this plan. Passwords for keychains are typed by Steve at a prompt, never passed on a command line.
- Nothing logs key codes, characters typed, or clipboard text. A test (Task 14, 2b-ii) pins this for the input path.
- The hand-loaded LaunchAgent for testing lives in `~/dev/farside-spike/m2/agent/`, not in `~/Library/LaunchAgents`. An installed service is plan 3.
- **Build helper exception (Steve, 2026-12-09, "can you automate the builds from now on"):** while Steve runs `~/farside-build-helper.sh` in his Terminal, agents may request exactly the allow-listed actions `build|test|g1|reload|status` via `scripts/mac/farside-build-request.sh`. Agents still never type or see the keychain password, never run sudo, change trust settings, or run `launchctl`/`codesign`/`unlock-keychain` themselves. The helper bridges the gap that an ssh session cannot use the GUI-unlocked keychain (see its TRUST MODEL header).
- **Steve-only steps.** A step marked **Steve** is run by Steve himself with the exact command given in the step. An agent never runs it and never substitutes another command. This covers everything that uses `sudo`; changes a trust setting or a keychain; unlocks a keychain; loads, unloads, kicks or kills a launchd job (`launchctl bootstrap|bootout|kickstart|kill`); starts the broker, or the worker in capture mode; answers a macOS permission prompt; captures the screen; posts input; locks the Mac; or installs a client build on any host. An agent may read state (`launchctl print`, `codesign -d`, `codesign --verify`, `security find-identity`, `security show-keychain-info`, `plutil -lint`) and may render files under `~/dev/farside-spike/m2/`. When the next step is a Steve step, the agent stops, names it, and waits. The list per task is under "Steve-needed steps" below.
- **Patch scripts check before they write.** Every `patch_*.py` in this plan checks that each anchor text occurs exactly once before it changes anything, writes the files only after every check passed, and otherwise exits with `anchor found N times (need exactly 1) in <file>: <start of anchor>`, leaving the tree untouched. When a script stops, read the file and make the same edit by hand; never run a script a second time on a half-edited tree.
- **A task that patches lines an earlier task edited is anchored on the earlier task's result** (Task 4's `patch_worker.py` anchors on the text Task 2 step 4 leaves behind).

## Common commands

**Linux (Hal)**, "the Linux sets" (identical to 2a):

```bash
export W=/home/westers/dev/krdp/.work/macos-server
export P=$W/.deps/kpipewire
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

Expected: every test passes (a skip is acceptable only where it also skips on `master`) and the boundary check prints `platform boundary: clean`.

**Mac**, "sync, build and test on the Mac" (identical to 2a). If key authentication needs the agent: `export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX`.

```bash
export W=/home/westers/dev/krdp/.work/macos-server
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

To run one Mac test, append `-R '^MacWorkerTest$'` to the `ctest` line. The short `TMPDIR` matters (104-byte socket paths). After 2b's CMake changes, the Mac build also needs `-DFARSIDE_CODESIGN_IDENTITY=...` only for the signed build of Task 1 onward (see there); unit tests build and pass ad hoc signed.

**Client repo (Task 8):** `/home/westers/dev/krdp-client`, its own build as in its CLAUDE/README; run `ctest -R ErrorTextTest` offscreen (`QT_QPA_PLATFORM=offscreen`). On Hal this is a unit test with no daemon, which is allowed.

## What was and was not verified while writing this plan

Verified on the Mac (compile-only, in a scratch folder, removed afterwards): every new `server/mac/` source and test in this plan passes `clang -fsyntax-only` with the project's real compile flags (taken from `ninja -t commands`), including the MacWorker/VtEncoder patches applied to copies of the 2a files; and every Apple API named here exists in the macOS SDK headers with the signature used (ScreenCaptureKit `SCStreamConfiguration` properties, `SCScreenshotManager captureSampleBufferWithFilter:`, `SCStreamErrorUserDeclined`, `CGRequestScreenCaptureAccess`, `CGPreflightScreenCaptureAccess`, `CGRequestPostEventAccess`, `CGPreflightPostEventAccess`, `AXIsProcessTrustedWithOptions`, `CGEventCreateScrollWheelEvent2`, `CGEventKeyboardSetUnicodeString`, `CGDisplayRegisterReconfigurationCallback`, `IsSecureEventInputEnabled`; `NSCursor.currentSystemCursor` is deprecated and is not used).

Amendment after the pre-flight scan (2026-12-09): the parts rewritten to resolve it were NOT compiled or syntax-checked: `OwnerGate.h` and `MacOwnerGateTest`, the proxy-gate version of `ScreenCaptureKitStream.mm`, the `PermissionKind` grant interface of `Permissions`, the `PeerCodeCheck` helpers, the `Rig` before-start hook, and the new Task 3 and Task 8 tests. What was checked, on copies of the 2a files on Hal with no build: every embedded `patch_*.py` parses, and its anchors each match exactly once in the real 2a files (with Task 2 step 4 applied for `patch_worker.py`).

NOT verified (nothing was run, linked or executed): any behaviour of ScreenCaptureKit, TCC, codesign with a self-signed certificate, CGEvent, or the new tests' pass/fail. Every "Expected:" below is a prediction until its step runs. The risks that need the real Mac are listed per task and again in "Gaps and risks".

## Review Focus

1. **A static screen is not a stalled screen.** A login or lock screen that does not change must not make the capture restart in a loop. (Task 2 test `aQuietButLivingStreamIsLeftAlone`; live G5. The Idle-sample heartbeat assumption was disproved by gate A: real ScreenCaptureKit sends one sample after open and then nothing on a static screen, so liveness is proven by successful snapshots.)
2. **A client that connects to an unchanging screen still gets a picture.** Initial snapshot, and `resend()` on keyframe request, encoder reopen and codec change. (Task 2 `withoutAPictureASnapshotIsTaken`, `resendDeliversTheNewestPictureAgain`; Task 4 `aKeyframeRequestAsksTheSourceForAPictureAgain`.)
3. **A refused or missing permission says what to do, not "cannot be captured".** Reason text reaches the client's screen. (Task 3 broker tests, Task 8 client test, live G7.)
4. **Nonsense coordinates never reach the Mac.** NaN, infinity, huge or negative pixels are clamped or dropped; a key needs no screen. (Task 4 `pointerInputIsClampedToTheScreenAndNonsenseIsDropped`.)
5. **SIGTERM, a dropped connection and a crash release every held key and button.** A stuck Command key on the console Mac is the worst failure of this plan. (Task 4 `requestStopReleasesEverythingHeldAndEndsWithZero`; 2b-ii `PressedInputTracker` tests; live G8.)

## File structure

Created (2b-i):

- `server/mac/ScreenStream.h`: interface of one capture stream, `makeGeometry`.
- `server/mac/CaptureSupervisor.h/.cpp`: restart, watchdog, snapshot, resend, display-change debounce. No macOS API.
- `server/mac/ScreenCaptureKitStream.h/.mm`: the ScreenCaptureKit stream (ObjC++, ARC).
- `server/mac/ScreenCaptureKitSource.h/.cpp`: `FrameSource` = supervisor + display-reconfiguration callback.
- `server/mac/OwnerGate.h`: header-only gate through which ScreenCaptureKit's threads post work to the stream object and can never reach it once it is torn down.
- `server/mac/Permissions.h/.cpp`: `PermissionState`, `Permissions` (system implementation, never prompts except `request(kind)`).
- `scripts/mac/make-signing-identity.sh`, `scripts/mac/farside-agent.sh`, `scripts/mac/worker.agent.plist.in`, `scripts/mac/grant.agent.plist.in`.
- Tests: `autotests/MacCaptureSupervisorTest.cpp`, `autotests/MacPermissionsTest.cpp`, `autotests/MacPeerCodeCheckIdentityTest.cpp`, `autotests/MacOwnerGateTest.cpp`.

Modified (2b-i):

- `server/mac/FrameSource.h` (`Failure`, `resend`), `TestPatternSource.cpp/.h`, `MacWorker.h/.cpp`, `workermain.cpp`, `VtEncoder.h/.cpp`, `PeerCodeCheck.h/.cpp`, `consolehost.cpp`, `CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`, `autotests/MacWorkerTest.cpp`, `autotests/MacVtEncoderTest.cpp`, `autotests/MacPeerCodeCheckTest.cpp`.
- Shared: `server/ConsoleWorkerWire.h` (one constant), `server/ConsoleWorkerEndpoint.h/.cpp`, `server/ConsoleHostController.h/.cpp`, `autotests/ConsoleWorkerEndpointTest.cpp`, `autotests/ConsoleHostLifecycleTest.cpp`.
- Client repo: `src/ui/ErrorText.cpp`, `src/ui/App.cpp`, `src/ui/SessionModel.h`, `src/ui/SessionModelControl.cpp`, `autotests/ErrorTextTest.cpp`.
- Contract text: `/home/westers/dev/farside/KRDPCTL-V2-CONTRACT.md` (outside the worktree; Task 3 step 8 edits it, as a note for Steve to commit in `~/dev/farside` since that folder is not a git repository this agent can commit to).

2b-ii (outlined at the end): `server/mac/MacKeymap.h/.cpp`, `server/mac/InputPlanner.h/.cpp`, `server/mac/CGEventInputSink.h/.mm`, `src/PressedInputTracker` use in the worker, `server/mac/KeyboardLayout.h/.mm` (TIS), and their tests.

## Decisions for Steve

**Decisions 1 to 9 approved by Steve 2026-12-09** (D10 to D12 were not asked separately; D12 follows the amended D1). Each has a recommendation; the plan is written for the recommendation, amended where noted.

**D1. The signing certificate (a).** No signing identity exists on the Mac. Recommendation: a self-signed code-signing certificate "Farside Local Signing" (RSA 2048, 10 years, EKU codeSigning), created by `scripts/mac/make-signing-identity.sh` which **Steve runs once at the Mac** (or over ssh with a terminal), because it needs two passwords typed at prompts. It makes a dedicated keychain `~/Library/Keychains/farside-signing.keychain-db` (not the login keychain, so the key is not unlocked all day), imports the key with `codesign` allowed to use it, and prints the certificate's SHA-1. Builds then sign with `-DFARSIDE_CODESIGN_IDENTITY="Farside Local Signing" -DFARSIDE_CODESIGN_KEYCHAIN=$HOME/Library/Keychains/farside-signing.keychain-db`. No paid Apple Developer ID is needed for any of this; a Developer ID would only remove `disable-library-validation` (below) and give notarization, neither needed for a machine Steve owns.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09, amended: the keychain has no auto-lock ("I don't want an auto-lock. sounds painful."); trade-off recorded below.
 - Trust: macOS usually lets `codesign` sign with an untrusted self-signed certificate and TCC records the code requirement, not the trust. If `codesign` or TCC refuses, the fallback is `security add-trusted-cert -p codeSign` into the signing keychain's own trust (a **Steve** step that changes trust settings; the script prints the exact command but never runs it).
 - Designated requirement: with a certificate, macOS derives `identifier "<bundle id>" and certificate leaf = H"<sha1 of the certificate>"`. It is stable across rebuilds (a TCC grant survives) and is exactly what `PeerCodeCheck::matches` already checks, so the broker gate needs no code change, only the new `designatedRequirement`/`staticMatches` helpers for tests and a startup log line.
 - The broker is signed with the same identity (identifier `io.github.westers.farside.console-host`), so a future TCC or firewall prompt names one stable program.
 - `disable-library-validation` (currently in `worker.entitlements`, because the hardened runtime otherwise refuses Homebrew's Qt, which is signed by another team): it can only be removed if every loaded library is signed by the same Team ID, and a self-signed certificate has no Team ID. Expected: it must stay in 2b. Compensation is plan 6's root-owned, read-only worker bundle (a user-writable bundle plus this entitlement would let the user's own malware load code into the screen-recording process). Task 1 includes experiment E3 that tries removing it and records the result.
 - Keychain lock policy (Steve, 2026-12-09: "I don't want an auto-lock"): the signing keychain has **no auto-lock timeout**: no idle timeout and no lock-on-sleep (`security set-keychain-settings "$KEYCHAIN"` with no `-l`, `-u` or `-t`; per `man security`, `-l` locks on sleep, `-u` locks after the timeout, and omitting `-t` means no timeout). Once unlocked it stays unlocked for the login session (a logout or reboot still locks it, so Steve unlocks it once per login). Recorded trade-off: any program running as Steve could sign code with this key, and the broker would admit that code as the worker. This is the same exception as in 2a and is closed by plan 6 (root-owned worker bundle). Steve may lock the keychain by hand at any time (`security lock-keychain`).
 - The gate and the tests change only as follows: `make-signing-identity.sh` and the CMake cache variable are new; `MacPeerCodeCheckIdentityTest` is skipped unless `FARSIDE_TEST_CODESIGN_IDENTITY` is set; the broker logs the designated requirement at start and warns when it contains `cdhash` (an ad hoc worker: every rebuild would invalidate permissions).

**D2. Cursor shape (b).** Recommendation: `SCStreamConfiguration.showsCursor = YES`, so the Mac pointer is drawn into the picture, and the worker sends one `CursorShape` record of type Hidden at start so the client shows no second pointer. Pointer motion then costs a frame, which is acceptable on a LAN. Real shape records (pointer, I-beam, resize) need either `NSCursor.currentSystemCursor`, which is deprecated and "will always be nil in a future version", or a private API; neither belongs in a product. Alternative if the picture-cursor feels laggy: a plan-after-2b spike on `CGSCurrentCursorSeed`.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (draw the cursor into the picture).

**D3. How the worker runs for the live test (c).** Recommendation: a hand-loaded LaunchAgent rendered by `scripts/mac/farside-agent.sh render` into `~/dev/farside-spike/m2/agent/io.github.westers.farside.worker.test.plist` (`LimitLoadToSessionType Aqua`, `RunAtLoad`, `KeepAlive`, `ThrottleInterval 1`, log to `~/dev/farside-spike/m2/logs/worker.log`) and loaded by **Steve** with `launchctl bootstrap gui/501 <plist>`. The worker retries the broker every second, so no on-demand start is needed; after the broker's Stop the worker exits and launchd restarts it in about 2 s, inside the broker's 15 s ready limit. A one-shot second agent (`--request-permissions`) shows the permission prompts attributed to the worker, not to Terminal. Nothing is placed in `~/Library/LaunchAgents`.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (hand-loaded LaunchAgent).

**D4. Protecting unlock typing (d).** Recommendation, in 2b-ii: (1) nothing logs keys or text (a test with a captured log); (2) the broker already forwards input only for the owner while input is enabled (`ConsoleHostController.cpp` `m_control.ownsControl(id) && m_inputEnabled`), and the worker accepts only the broker's socket, which the gate has admitted by uid plus signature; (3) while the screen is locked and the keyboard layout is not U.S./ABC, key events and non-US keysym text are refused with a log line saying so, because a password typed on a different layout would otherwise be typed wrong silently or, worse, partly right; (4) dead keys are unsupported in 2b; (5) `IsSecureEventInputEnabled` is logged (not the keys) when typing is refused or fails. The U.S. layout covers the unlock test.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as a deliberate safe limitation (unlock typing refused while locked on a non-US layout); proper non-US layout support is a very-low-priority todo (see "What Steve still cannot do").

**D5. Permission prompts and their order (e).** Two prompts need Steve at the Mac (or screen-shared); both are attributed to the worker through the grant agent, and neither can be answered from ssh. Order: (1) Screen & System Audio Recording (`CGRequestScreenCaptureAccess`), because without it the Mac has no picture and nothing else can be checked; Steve switches "Farside Worker" on in System Settings, then the worker must be restarted (macOS applies this permission to a new process only). (2) Accessibility (`AXIsProcessTrustedWithOptions` prompt; this plan treats `CGPreflightPostEventAccess` as part of the same permission and asks for both). Expect macOS to ask again about Screen Recording about monthly; an unattended Mac will then refuse connections with the permission message until someone clicks Allow. That is a macOS policy; plan 3 or 6 must document it.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (Screen Recording first, then Accessibility, at the Mac).

**D6. How a refusal reason reaches the client.** Finding: the Linux path (KRDPCTL `requestError`, then ERRINFO) never shows the reason, because the client ignores an `error` record with no matching request and shows text only from the ERRINFO code. The only reason-carrying record the client stores is `session-end` (`reason`, `message`). Recommendation: the broker also sends `session-end` with `reason` (`unavailable` | `permission-missing` | `not-owner`) and `message`, waits about 250 ms so the record flushes, then closes with ERRINFO as now; the client (krdp-client Task 8) stores the message and shows "<host> refused the connection: <message>". This is a Linux behaviour change (one extra record and 250 ms) and a client release (about 0.14.4) that needs Steve's OK. Without the client change, the server change is harmless and the reason stays in the broker log and in the 2b live-gate notes.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (`session-end` with a short close delay; needs a krdp-client release).

**D7. Split.** Recommendation: two plans in one file. 2b-i (screen, permissions, signing, reasons, LaunchAgent, gate A: see the real desktop, locked screen visible) is written in full. 2b-ii (keymap, CGEvent sink, unlock policy, gate B: unlock from Hal) is outlined and gets its own detailed pass once gate A passes, because gate A answers things the input code depends on (which permissions the worker really needs, whether the signature survives rebuilds, whether capture of the lock screen works under the signed build).
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (build 2b-i first, review 2b-ii after).

**D8. Shared changes that alter Linux behaviour** (each needs Steve's OK; all are gated by the Linux sets): (a) `session-end` record plus 250 ms close delay on a refusal (D6); (b) `syncControlState` calls `finishResize` only when a resize is pending, which removes the log line "Console resize refused: console control changed during resize" that appears on every connect on both platforms (cause found: the call is unconditional, `finishResize` logs whenever its argument is non-empty); (c) `console-resize` is answered at once with "unsupported" when the host has no topology feature (the Mac), instead of waiting for the deadline; (d) the Console device handler uses "no capabilities" when the host has no devices feature, so the Mac answers "this host cannot switch devices during a session" (closes the NoPlayback/NoMicrophone and unadvertised-Playback ledger items). (b) and (c)/(d) change no Linux behaviour except the removed log line; (a) is the only visible one.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (Linux-visible changes OK).

**D9. Wire stays 24.** The "permission missing" signal is an `Error` record whose payload starts with the new constant `ConsoleWorkerWire::PermissionMissingError` ("permission-missing"), exactly as `EncoderFailedError` works. A 2a broker would treat it as a plain failure, so there is no compatibility break. Alternative: bump to 25 for a dedicated record; not recommended, it touches both platforms and 2a's version tests for no gain.
 - **Approved by Steve 2026-12-09:** approved 2026-12-09 as written (wire stays 24).

**D10. Stall semantics.** Recommendation: "no sign of life" means no ScreenCaptureKit sample and no successful snapshot for 5 s. A static screen is alive. **Gate A (2026-12-09) disproved the Idle-sample heartbeat:** real ScreenCaptureKit on a static screen delivers one sample after open and then nothing, so liveness on a quiet stream is proven by successful snapshots (one is taken after max(initialFrameMs, stallMs/3) of silence; a failing snapshot lets the stall clock run to a restart). This is what the code does.

**D11. Sign the broker too.** Recommendation yes (see D1). Cost: one more codesign command. Benefit: one stable identity for macOS prompts, and `consolehost` can verify at startup that the worker it will admit is signed with a certificate (D1).

**D12. Keychain lock policy.** Amended by Steve (see D1): the dedicated keychain has no auto-lock timeout (no idle lock, no lock on sleep). Steve unlocks it once per login session; it then stays unlocked. Trade-off recorded in D1; Steve may lock it by hand any time.

---
# 2b-i: the real screen, permissions, signing, reasons, gate A

Order matters: Task 1 (signing) first, because every later live step uses the signed build; Tasks 2 to 7 are independent of the live Mac after their unit tests; Task 8 is in another repository; Task 9 (agent scripts) and Task 10 (gate A) come last.

Where each task is built and tested, and what stays untested:

| Task | Built and tested | Untested after the task |
|---|---|---|
| 1 Signing | Mac (compile, unit tests, `codesign` of scratch copies if Steve set the identity up) | a rebuilt worker keeping its permissions (live G11) |
| 2 CaptureSupervisor | Mac, fake streams, no screen | real ScreenCaptureKit timing |
| 3 Reasons (shared) | Linux sets on Hal, Mac build of the shared libraries | the client showing the text (Task 8, G7) |
| 4 Permissions + MacWorker | Mac, fakes | real TCC answers |
| 5 VtEncoder hardening | Mac (needs the hardware encoder: `gpu` label) | sleep/wake and long runs |
| 6 ScreenCaptureKit stream | Mac compile and link; `MacOwnerGateTest` (no screen) | everything real (gate A) |
| 7 Small Console fixes (shared) | Linux sets on Hal, Mac build | none beyond the tests |
| 8 Client display | Hal, client unit test | the client against a Mac server (G7) |
| 9 LaunchAgent scripts | Mac, `render` and `status` only | `load`, `grant` (Steve) |
| 10 Gate A | Mac live with Steve | see "What Steve still cannot do" |

**Steve-needed steps** (everything else in 2b-i an agent can do alone; its Mac access is read-only apart from `~/dev/farside-spike/`). `$FA` is `~/dev/farside-spike/m2/src/scripts/mac/farside-agent.sh`.

| Task | Step | What Steve does (exact command) |
|---|---|---|
| 1 | 9a | At the Mac, in a terminal: `~/dev/farside-spike/m2/src/scripts/mac/make-signing-identity.sh` (he types the keychain password at its two prompts). |
| 1 | 9b | Only if the keychain is locked or `codesign` over ssh says `errSecInternalComponent` / "User interaction is not allowed": at the Mac `security unlock-keychain ~/Library/Keychains/farside-signing.keychain-db` (password at the prompt); if the agent's ssh session still cannot sign, Steve runs the signed build himself (command in step 9). |
| 1 | 9c | Only if `codesign` says the certificate is not trusted (expect to need it): `security add-trusted-cert -p codeSign -k ~/Library/Keychains/farside-signing.keychain-db ~/farside-signing-cert.pem` (a trust change; macOS may show an authorisation dialog). |
| 3 | 8 | Commits the edit of `/home/westers/dev/farside/KRDPCTL-V2-CONTRACT.md` (that folder is not a repository the agent commits to). |
| 8 | 5 | Nothing to run. Whether a client with this change is built and installed on Hal or Buzz is his decision alone; agents never install a client. |
| 9 | 3 | None: the agent runs `render` and `status` only. `load`, `unload`, `grant` are his, used in Task 10. |
| 10 | G2 | `$FA grant`, three times (see G2), and answering the macOS prompts in System Settings. |
| 10 | G3 | The broker with `sudo` (command in G3), then `$FA load`. |
| 10 | G4 | Starts the client on Hal and connects. |
| 10 | G7 | Switches Screen Recording off and on for Farside Worker in System Settings; `launchctl kickstart -k gui/$(id -u)/io.github.westers.farside.worker.test`. |
| 10 | G8 | `launchctl kill SIGTERM gui/$(id -u)/io.github.westers.farside.worker.test`. |
| 10 | G9, G10 | Changes the display resolution; `caffeinate -d -t 900` in a second terminal, then Control-Command-Q to lock the Mac. |
| 10 | G11 | `$FA unload` before the agent rebuilds, `$FA load` after. |
| 10 | G12 | `$FA unload`; `launchctl bootout gui/$(id -u)/io.github.westers.farside.worker.grant`; Ctrl-C the broker; optionally `security lock-keychain ~/Library/Keychains/farside-signing.keychain-db`. |

---

### Task 1: Signing identity, signed build, requirement helpers

**Files:**
- Create: `scripts/mac/make-signing-identity.sh`
- Create: `autotests/MacPeerCodeCheckIdentityTest.cpp`
- Modify: `server/mac/PeerCodeCheck.h`, `server/mac/PeerCodeCheck.cpp`, `server/mac/CMakeLists.txt`, `server/mac/consolehost.cpp`, `autotests/MacPeerCodeCheckTest.cpp`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Produces: `QString PeerCodeCheck::designatedRequirement(const QString &path, QString *error)` (empty with `error` set when unsigned or unreadable) and `bool PeerCodeCheck::staticMatches(const QString &candidatePath, const QString &referencePath, QString *error)` (the candidate on disk satisfies the reference's designated requirement). CMake cache variables `FARSIDE_CODESIGN_IDENTITY` (exists, default `-`) and new `FARSIDE_CODESIGN_KEYCHAIN` (default empty). `scripts/mac/make-signing-identity.sh` prints the certificate SHA-1.

- [ ] **Step 1: Write the signing-identity script (Steve runs it; the agent only checks it with `bash -n`).**

```bash
#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Makes the code-signing identity "Farside Local Signing" in its own keychain. RUN BY STEVE AT THE MAC, in a terminal:
# it asks for the keychain password twice (typed at the prompt, never on a command line). Nothing here is passed in an
# argument list that another user could read; the temporary key file is deleted at the end.
set -euo pipefail

NAME="Farside Local Signing"
KEYCHAIN="$HOME/Library/Keychains/farside-signing.keychain-db"

if [ -e "$KEYCHAIN" ]; then
    echo "The keychain $KEYCHAIN already exists. Remove it yourself first if you want a new identity." >&2
    exit 1
fi

WORK=$(mktemp -d "${TMPDIR:-/tmp}/farside-sign.XXXXXX")
chmod 700 "$WORK"
cleanup() { [ -d "${WORK:?}" ] && rm -rf "${WORK:?}"; }
trap cleanup EXIT

cat >"$WORK/openssl.cnf" <<CNF
[req]
distinguished_name = dn
x509_extensions = ext
prompt = no
[dn]
CN = $NAME
[ext]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = critical,codeSigning
CNF

# /usr/bin/openssl (LibreSSL) writes a PKCS#12 that `security import` accepts; Homebrew's OpenSSL 3 needs -legacy.
/usr/bin/openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -config "$WORK/openssl.cnf" -keyout "$WORK/key.pem" -out "$WORK/cert.pem"
/usr/bin/openssl pkcs12 -export -inkey "$WORK/key.pem" -in "$WORK/cert.pem" -name "$NAME" -out "$WORK/identity.p12" -passout pass:

echo "Choose a password for the new keychain (you type it twice):"
security create-keychain "$KEYCHAIN"
security set-keychain-settings "$KEYCHAIN"   # no -l, -u or -t: no auto-lock (no idle timeout, no lock on sleep); Steve's decision 2026-12-09
security unlock-keychain "$KEYCHAIN"
security import "$WORK/identity.p12" -k "$KEYCHAIN" -P "" -T /usr/bin/codesign
echo "Type the keychain password once more so codesign may use the key without asking each time:"
security set-key-partition-list -S apple-tool:,apple:,codesign: -s "$KEYCHAIN" >/dev/null

cp "$WORK/cert.pem" "$HOME/farside-signing-cert.pem"   # the PUBLIC certificate only (never the key): for the trust fallback and for checks
security show-keychain-info "$KEYCHAIN"                 # read-only: must say "no-timeout" (Steve's no-auto-lock decision, D12)
HASH=$(/usr/bin/openssl x509 -in "$WORK/cert.pem" -noout -fingerprint -sha1 | sed 's/.*=//; s/://g')
echo
echo "Identity: $NAME"
echo "Keychain: $KEYCHAIN"
echo "SHA-1:    $HASH"
echo
echo "Build with:  -DFARSIDE_CODESIGN_IDENTITY=\"$NAME\" -DFARSIDE_CODESIGN_KEYCHAIN=\"$KEYCHAIN\""
echo "Test with:   FARSIDE_TEST_CODESIGN_IDENTITY=\"$NAME\" FARSIDE_TEST_CODESIGN_KEYCHAIN=\"$KEYCHAIN\""
echo "If codesign says the certificate is not trusted, the (Steve-only) fallback is:"
echo "  security add-trusted-cert -p codeSign -k \"$KEYCHAIN\" \"$HOME/farside-signing-cert.pem\""
```

The script always saves the public certificate (never the key; `key.pem` is deleted with `$WORK`) to `~/farside-signing-cert.pem`, for the trust fallback and for checks, and prints the keychain's timeout setting (`no-timeout` expected).

- [ ] **Step 2: Syntax-check it.** Run: `bash -n scripts/mac/make-signing-identity.sh && chmod 755 scripts/mac/make-signing-identity.sh`. Expected: no output.

- [ ] **Step 3: Write the failing tests.** Apply `patch_peertest.py` (below) to `autotests/MacPeerCodeCheckTest.cpp` (`python3 patch_peertest.py autotests`; it adds two tests that call the new functions), and create `autotests/MacPeerCodeCheckIdentityTest.cpp` with the content below.

`patch_peertest.py`:

```python
import sys
d=sys.argv[1]
p=d+'/MacPeerCodeCheckTest.cpp'
s=open(p).read()
old='''    void notASocketHasNoPeer()'''
new='''    // This test binary is only linker-signed (ad hoc): its requirement is its exact hash.
    void anAdHocProgramsRequirementIsItsHash()
    {
        QString error;
        const QString requirement = PeerCodeCheck::designatedRequirement(QCoreApplication::applicationFilePath(), &error);
        QVERIFY2(!requirement.isEmpty(), qPrintable(error));
        QVERIFY2(requirement.contains(QStringLiteral("cdhash")), qPrintable(requirement));
        QVERIFY(PeerCodeCheck::designatedRequirement(QStringLiteral("/nonexistent/program"), &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void aStaticCheckComparesAProgramWithAReference()
    {
        QString error;
        const QString self = QCoreApplication::applicationFilePath();
        QVERIFY2(PeerCodeCheck::staticMatches(self, self, &error), qPrintable(error));
        QVERIFY(!PeerCodeCheck::staticMatches(QStringLiteral("/bin/ls"), self, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!PeerCodeCheck::staticMatches(self, QStringLiteral("/nonexistent/program"), &error));
    }

    void notASocketHasNoPeer()'''
if s.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in %s: %s"%(s.count(old),p,old[:70]))
open(p,'w').write(s.replace(old,new,1))
```

`autotests/MacPeerCodeCheckIdentityTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include "PeerCodeCheck.h"

using namespace KRdp;

/// Needs the Farside signing identity (scripts/mac/make-signing-identity.sh) and the keychain that holds it unlocked:
/// FARSIDE_TEST_CODESIGN_IDENTITY (name or hash), optionally FARSIDE_TEST_CODESIGN_KEYCHAIN (its path). Skipped otherwise.
/// It signs copies of system tools in a temporary folder; nothing is installed, nothing is started.
class MacPeerCodeCheckIdentityTest : public QObject
{
    Q_OBJECT
    QString m_identity;
    QString m_keychain;
    QTemporaryDir m_directory;

    QString copyOf(const QString &tool, const QString &name)
    {
        const QString target = m_directory.filePath(name);
        QFile::remove(target);
        return QFile::copy(tool, target) ? target : QString();
    }
    bool sign(const QString &file, const QString &identity, const QString &identifier)
    {
        QStringList arguments{QStringLiteral("--force"), QStringLiteral("--sign"), identity};
        if (identity != QStringLiteral("-") && !m_keychain.isEmpty()) arguments << QStringLiteral("--keychain") << m_keychain;
        arguments << QStringLiteral("--identifier") << identifier << file;
        QProcess codesign;
        codesign.start(QStringLiteral("/usr/bin/codesign"), arguments);
        if (!codesign.waitForFinished(30000) || codesign.exitCode() != 0) {
            qWarning().noquote() << "codesign failed:" << QString::fromLocal8Bit(codesign.readAllStandardError());
            return false;
        }
        return true;
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_identity = qEnvironmentVariable("FARSIDE_TEST_CODESIGN_IDENTITY");
        m_keychain = qEnvironmentVariable("FARSIDE_TEST_CODESIGN_KEYCHAIN");
        if (m_identity.isEmpty()) QSKIP("FARSIDE_TEST_CODESIGN_IDENTITY is not set");
        QVERIFY(m_directory.isValid());
    }

    void anIdentityGivesACertificateBasedRequirement()
    {
        const QString program = copyOf(QStringLiteral("/bin/cat"), QStringLiteral("a"));
        QVERIFY(!program.isEmpty());
        QVERIFY(sign(program, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QString error;
        const QString requirement = PeerCodeCheck::designatedRequirement(program, &error);
        QVERIFY2(!requirement.isEmpty(), qPrintable(error));
        qInfo().noquote() << "designated requirement:" << requirement;
        QVERIFY2(requirement.contains(QStringLiteral("certificate leaf")), qPrintable(requirement));
        QVERIFY2(!requirement.contains(QStringLiteral("cdhash")), qPrintable(requirement));
    }

    void aRebuildOfTheSameProgramKeepsTheRequirement()
    {
        // Two different programs stand for two builds of the worker: different code, the same identity and identifier.
        const QString first = copyOf(QStringLiteral("/bin/cat"), QStringLiteral("build1"));
        const QString second = copyOf(QStringLiteral("/bin/sleep"), QStringLiteral("build2"));
        QVERIFY(sign(first, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QVERIFY(sign(second, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QString error;
        QVERIFY2(PeerCodeCheck::staticMatches(second, first, &error), qPrintable(error));
        QCOMPARE(PeerCodeCheck::designatedRequirement(second, &error), PeerCodeCheck::designatedRequirement(first, &error));
    }

    void anotherIdentifierOrAnAdHocSignatureDoesNotMatch()
    {
        const QString reference = copyOf(QStringLiteral("/bin/cat"), QStringLiteral("ref"));
        const QString otherName = copyOf(QStringLiteral("/bin/sleep"), QStringLiteral("other-name"));
        const QString adHoc = copyOf(QStringLiteral("/bin/echo"), QStringLiteral("ad-hoc"));
        QVERIFY(sign(reference, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QVERIFY(sign(otherName, m_identity, QStringLiteral("io.github.westers.farside.somethingelse")));
        QVERIFY(sign(adHoc, QStringLiteral("-"), QStringLiteral("io.github.westers.farside.signtest")));
        QString error;
        QVERIFY(!PeerCodeCheck::staticMatches(otherName, reference, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!PeerCodeCheck::staticMatches(adHoc, reference, &error));
    }
};

QTEST_GUILESS_MAIN(MacPeerCodeCheckIdentityTest)
#include "MacPeerCodeCheckIdentityTest.moc"
```

Register it in `autotests/MacTests.cmake` (after `MacPeerCodeCheckHardenedTest`'s block):

```cmake
krdp_mac_test(MacPeerCodeCheckIdentityTest LINK KRdpMacHost)
```

and in `autotests/TestLabels.cmake` add `MacPeerCodeCheckIdentityTest` to the `unit` list next to `MacPeerCodeCheckTest` (it starts only `/usr/bin/codesign` on copies in a temporary folder, and skips unless the identity variable is set).

- [ ] **Step 4: Run to verify they fail to build.** Sync, build and test on the Mac. Expected: compile error `no member named 'designatedRequirement' in namespace 'KRdp::PeerCodeCheck'`.

- [ ] **Step 5: Implement the helpers.** `PeerCodeCheck.cpp` already has `Ref<T>` and `fail(...)` in its anonymous namespace, and `matches()` builds the same static code and requirement inline. Reuse them: never define them a second time (a reopened unnamed namespace is the same namespace, so a second definition does not compile and the 2a behaviour must not change). The shared lines move into two helpers, `staticCodeAt` and `requirementOf`, which `matches()` then also uses with identical error texts, and the two new functions are added. Apply `patch_peercheck.py` (`python3 patch_peercheck.py server/mac`; it checks every anchor once before it writes, see Global Constraints):

```python
import sys
d=sys.argv[1]
h=d+'/PeerCodeCheck.h'
c=d+'/PeerCodeCheck.cpp'
texts={}
def sub(path, old, new):
    s=texts[path] if path in texts else open(path).read()
    if s.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in %s: %s"%(s.count(old),path,old[:70]))
    texts[path]=s.replace(old,new,1)

sub(h,'''bool matches(const Peer &peer, const QString &referencePath, bool requireHardenedRuntime, QString *error);
}''','''bool matches(const Peer &peer, const QString &referencePath, bool requireHardenedRuntime, QString *error);

/** The designated requirement of the signed code at \\a path, as text. Empty, with \\a error set, when unsigned or unreadable. */
QString designatedRequirement(const QString &path, QString *error);

/** True when the code at \\a candidatePath satisfies the designated requirement of the code at \\a referencePath (a static check of the files). */
bool staticMatches(const QString &candidatePath, const QString &referencePath, QString *error);
}''')

# The end of the file first: its anchor ("return true" at the end of matches()) must be found before the helpers add another one.
sub(c,'''    return true;
}
}
''','''    return true;
}

QString designatedRequirement(const QString &path, QString *error)
{
    Ref<SecStaticCodeRef> code;
    Ref<SecRequirementRef> requirement;
    if (!requirementOf(path, code, requirement, error)) return {};
    Ref<CFStringRef> text;
    const OSStatus status = SecRequirementCopyString(requirement.value, kSecCSDefaultFlags, &text.value);
    if (status != errSecSuccess || !text.value) {
        fail(error, QStringLiteral("cannot print the requirement of %1").arg(path), status);
        return {};
    }
    return QString::fromCFString(text.value);
}

bool staticMatches(const QString &candidatePath, const QString &referencePath, QString *error)
{
    Ref<SecStaticCodeRef> reference;
    Ref<SecRequirementRef> requirement;
    if (!requirementOf(referencePath, reference, requirement, error)) return false;
    Ref<SecStaticCodeRef> candidate;
    if (!staticCodeAt(candidatePath, candidate, error)) return false;
    const OSStatus status = SecStaticCodeCheckValidity(candidate.value, kSecCSDefaultFlags, requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 does not satisfy the requirement of %2").arg(candidatePath, referencePath), status);
    return true;
}
}
''')
# The two helpers, inside the existing anonymous namespace, after fail().
sub(c,'''    return false;
}
}

std::optional<Peer> peerOf(int socket)''','''    return false;
}

/** The static code at \\a path (released by its Ref). */
bool staticCodeAt(const QString &path, Ref<SecStaticCodeRef> &code, QString *error)
{
    const QByteArray encoded = QFile::encodeName(path);
    Ref<CFURLRef> url{CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(encoded.constData()), encoded.size(), false)};
    const OSStatus status = url.value ? SecStaticCodeCreateWithPath(url.value, kSecCSDefaultFlags, &code.value) : errSecParam;
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the signature of %1").arg(path), status);
    return true;
}

/** The static code at \\a path and its designated requirement. */
bool requirementOf(const QString &path, Ref<SecStaticCodeRef> &code, Ref<SecRequirementRef> &requirement, QString *error)
{
    if (!staticCodeAt(path, code, error)) return false;
    const OSStatus status = SecCodeCopyDesignatedRequirement(code.value, kSecCSDefaultFlags, &requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 is not signed").arg(path), status);
    return true;
}
}

std::optional<Peer> peerOf(int socket)''')
# matches(): use the helpers (same error texts as before).
sub(c,'''    const QByteArray path = QFile::encodeName(referencePath);
    Ref<CFURLRef> url{CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()), path.size(), false)};
    Ref<SecStaticCodeRef> reference;
    OSStatus status = url.value ? SecStaticCodeCreateWithPath(url.value, kSecCSDefaultFlags, &reference.value) : errSecParam;
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the signature of %1").arg(referencePath), status);
    Ref<SecRequirementRef> requirement;
    status = SecCodeCopyDesignatedRequirement(reference.value, kSecCSDefaultFlags, &requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 is not signed").arg(referencePath), status);
''','''    Ref<SecStaticCodeRef> reference;
    Ref<SecRequirementRef> requirement;
    if (!requirementOf(referencePath, reference, requirement, error)) return false;
    OSStatus status = errSecSuccess;
''')
for path,text in texts.items(): open(path,'w').write(text)
```

(`QFile` and the CoreFoundation and Security headers are already included by the file. The doc comments are written inside a Python string, so `\\a` in the script is `\a` in the header.)

- [ ] **Step 6: Run the tests.** Sync, build and test on the Mac, `-R 'MacPeerCodeCheck'`. Expected: `MacPeerCodeCheckTest` passes (the test binary is ad hoc signed by the linker, so its requirement contains `cdhash`), `MacPeerCodeCheckHardenedTest` still passes, `MacPeerCodeCheckIdentityTest` shows `SKIPPED` ("FARSIDE_TEST_CODESIGN_IDENTITY is not set").

- [ ] **Step 7: CMake: sign with an identity and a keychain, sign the broker too.** In `server/mac/CMakeLists.txt` replace the `set(FARSIDE_CODESIGN_IDENTITY ...)` line and the worker's `add_custom_command` with:

```cmake
set(FARSIDE_CODESIGN_IDENTITY "-" CACHE STRING "codesign identity of the broker and the capture worker (- = ad hoc, loses permissions at every rebuild)")
set(FARSIDE_CODESIGN_KEYCHAIN "" CACHE FILEPATH "keychain that holds the identity (empty = the default search list)")
set(_farside_sign --force --sign "${FARSIDE_CODESIGN_IDENTITY}")
if(FARSIDE_CODESIGN_KEYCHAIN)
    list(APPEND _farside_sign --keychain "${FARSIDE_CODESIGN_KEYCHAIN}")
endif()
```

and in place of the old command:

```cmake
add_custom_command(TARGET farside-worker POST_BUILD
    COMMAND codesign ${_farside_sign} --identifier io.github.westers.farside.worker --options runtime
            --entitlements ${CMAKE_CURRENT_SOURCE_DIR}/worker.entitlements $<TARGET_BUNDLE_DIR:farside-worker>
    VERBATIM)
add_custom_command(TARGET farside-console-host POST_BUILD
    COMMAND codesign ${_farside_sign} --identifier io.github.westers.farside.console-host $<TARGET_FILE:farside-console-host>
    VERBATIM)
```

Check the worker's bundle identifier in `worker-Info.plist.in` first and use that exact string for `--identifier` (an explicit identifier must equal it, or the requirement will name a different one than the bundle). The broker is signed with the identity and its identifier **only: no `--options runtime` and no entitlements**. It is unsigned today (2a; check with `codesign -dv build/bin/farside-console-host`), so this changes nothing about how it starts. It loads Homebrew's Qt, which a hardened runtime without `disable-library-validation` would refuse, and D1 justifies that entitlement for the worker only (a root process with it would be the risk spec 5 rules out). Experiment E4 (step 9) records what the hardened runtime would do, for Steve's decision; it is not applied.

- [ ] **Step 8: Broker startup check.** In `server/mac/consolehost.cpp`, right after the worker path is resolved (search for where `--worker` is read), add:

```cpp
    {
        QString error;
        const QString requirement = KRdp::PeerCodeCheck::designatedRequirement(workerPath, &error);
        if (requirement.isEmpty()) {
            qCritical().noquote() << "The worker at" << workerPath << "is not signed:" << error;
            return 1;
        }
        qInfo().noquote() << "Worker requirement:" << requirement;
        if (requirement.contains(QLatin1String("cdhash"))) {
            qWarning() << "The worker is signed ad hoc: every rebuild loses its macOS permissions. Sign with scripts/mac/make-signing-identity.sh";
        }
    }
```

(`workerPath` stands for whatever variable 2a's `consolehost.cpp` holds the `--worker` bundle path in; use the real name.)

- [ ] **Step 9: Build, test, then Steve's part.**
  1. The agent: sync, build and test on the Mac: all pass, Identity test skipped.
  2. **Steve (9a)**, at the Mac in a terminal: `~/dev/farside-spike/m2/src/scripts/mac/make-signing-identity.sh`, typing the keychain password at its prompts. It prints the SHA-1 and saves the public certificate to `~/farside-signing-cert.pem`. The agent waits.
  3. The agent checks, read-only, WITHOUT `-v` (`-v` lists only trusted identities and would hide an untrusted self-signed one): `security find-identity -p codesigning ~/Library/Keychains/farside-signing.keychain-db` must list "Farside Local Signing" (a `CSSMERR_TP_NOT_TRUSTED` note is expected and not a failure by itself); `security show-keychain-info ~/Library/Keychains/farside-signing.keychain-db` must say `no-timeout` (D12; it only reads).
  4. Keychain unlock is per login session: what Steve unlocked in his terminal may not be usable from the agent's ssh session. The agent configures with `-DFARSIDE_CODESIGN_IDENTITY="Farside Local Signing" -DFARSIDE_CODESIGN_KEYCHAIN=$HOME/Library/Keychains/farside-signing.keychain-db` and builds. If `codesign` fails with `errSecInternalComponent` or "User interaction is not allowed", the agent stops and reports. **Steve (9b)** then unlocks in his own terminal, `security unlock-keychain ~/Library/Keychains/farside-signing.keychain-db` (password at the prompt), and, if the agent's session still cannot sign, runs the signed build himself: `cd ~/dev/farside-spike && source ./env.sh && export CMAKE_PREFIX_PATH=$S/prefix-server:$CMAKE_PREFIX_PATH && cmake -S m2/src -B m2/build -DFARSIDE_CODESIGN_IDENTITY="Farside Local Signing" -DFARSIDE_CODESIGN_KEYCHAIN=$HOME/Library/Keychains/farside-signing.keychain-db && cmake --build m2/build -j8`.
  5. If `codesign` says the certificate is not trusted, or `codesign --verify` fails for that reason, the agent stops and reports. **Steve (9c)** runs the trust fallback (it changes a trust setting, macOS may ask for authorisation): `security add-trusted-cert -p codeSign -k ~/Library/Keychains/farside-signing.keychain-db ~/farside-signing-cert.pem`. Expect to need it: plan for this pause.
  6. The agent verifies the signed products without `-v`: `codesign --verify --strict --verbose=2 build/bin/farside-worker.app build/bin/farside-console-host` (exit 0), `codesign -d -r- build/bin/farside-worker.app` (requirement text with `certificate leaf`), `build/bin/farside-console-host --help` (the broker still starts: it has no hardened runtime), then runs `FARSIDE_TEST_CODESIGN_IDENTITY="Farside Local Signing" FARSIDE_TEST_CODESIGN_KEYCHAIN=$HOME/Library/Keychains/farside-signing.keychain-db ctest -R MacPeerCodeCheckIdentityTest --output-on-failure`. Expected: 3 tests pass and the log shows the requirement with `certificate leaf`.
  - **E1** record `codesign -d -r- build/bin/farside-worker.app` (the requirement). **E2** rebuild (touch a source), record again: identical text expected. **E3** edit a scratch copy (under `~/dev/farside-spike/m2/scratch/`) of `worker.entitlements` to remove `disable-library-validation`, sign a scratch copy of the bundle, run `<scratch bundle>/Contents/MacOS/farside-worker --help`; record whether it starts (prediction: it fails to load Qt from Homebrew). **E4** sign a scratch copy of `farside-console-host` with `--options runtime` and no entitlement and run `--help` on it; record the result (prediction: the same load failure), for Steve's decision about the broker. Do not change the real entitlements file or the real build products in E3 and E4.

- [ ] **Step 10: Commit.**

```bash
git add scripts/mac/make-signing-identity.sh autotests/MacPeerCodeCheckIdentityTest.cpp autotests/MacPeerCodeCheckTest.cpp autotests/MacTests.cmake autotests/TestLabels.cmake server/mac/PeerCodeCheck.h server/mac/PeerCodeCheck.cpp server/mac/CMakeLists.txt server/mac/consolehost.cpp
git commit -m "feat(mac): signing identity script, requirement helpers, signed broker and worker"
```

(with the trailer from Global Constraints.)

---

### Task 2: FrameSource failures and resend, the CaptureSupervisor

**Files:**
- Modify: `server/mac/FrameSource.h`, `server/mac/TestPatternSource.cpp`, `server/mac/MacWorker.cpp` (only the two `Failed` lambdas, step 4), `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`
- Create: `server/mac/ScreenStream.h`, `server/mac/CaptureSupervisor.h`, `server/mac/CaptureSupervisor.cpp`, `autotests/MacCaptureSupervisorTest.cpp`

**Interfaces:**
- Produces: `FrameSource::Failure {Kind Transient|Fatal|PermissionDenied; QString reason}`, `FrameSource::Failed = std::function<void(const Failure&)>`, `virtual void FrameSource::resend() {}`; `ScreenStream` (`start(int frameRate, Events)`, `stop()`, `snapshot(Snapshot)`), `makeGeometry(QRect points, QSize nativePixels, quint32 displayId)`; `CaptureSupervisor(StreamFactory, CaptureTiming = {}, QObject* = nullptr)` with `start(int, Frame, Failed)`, `stop()`, `resend()`, `displayChanged()`, `streamsOpened()`.
- Consumes: nothing from earlier tasks.

Both callbacks run on the worker's main thread. The supervisor owns the timing logic only; nothing in it knows ScreenCaptureKit.

- [ ] **Step 1: Write the failing test.** Create `autotests/MacCaptureSupervisorTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSignalSpy>
#include <QTest>

#include <memory>

#include "CaptureSupervisor.h"

using namespace KRdp;

namespace
{
/** A picture of the size a test display has. */
CVPixelBufferRef makePicture()
{
    CVPixelBufferRef buffer = nullptr;
    CVPixelBufferCreate(nullptr, 64, 48, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, nullptr, &buffer);
    return buffer;
}

const FrameSource::Geometry TestGeometry{QSize(64, 48), QRect(0, 0, 32, 24), QStringLiteral("Test")};

/** What a fake stream does is decided by the test through this record; the stream itself only reports to it. */
struct StreamRecord {
    int number = 0;
    int frameRate = 0;
    bool started = false;
    bool stopped = false;
    int snapshots = 0;
    bool snapshotWorks = true;
    ScreenStream::Events events;
};

class FakeStream final : public ScreenStream
{
public:
    explicit FakeStream(std::shared_ptr<StreamRecord> record)
        : m_record(std::move(record))
    {
    }
    void start(int frameRate, Events events) override
    {
        m_record->started = true;
        m_record->frameRate = frameRate;
        m_record->events = std::move(events);
    }
    void stop() override { m_record->stopped = true; }
    void snapshot(Snapshot done) override
    {
        ++m_record->snapshots;
        if (!m_record->snapshotWorks) {
            done(nullptr, {});
            return;
        }
        CVPixelBufferRef picture = makePicture();
        done(picture, TestGeometry);
        CVPixelBufferRelease(picture);
    }

private:
    std::shared_ptr<StreamRecord> m_record;
};

struct Rig {
    QList<std::shared_ptr<StreamRecord>> streams;
    int frames = 0;
    QList<FrameSource::Failure> failures;
    CaptureSupervisor supervisor;

    explicit Rig(CaptureSupervisor::Timing timing)
        : supervisor(
              [this] {
                  auto record = std::make_shared<StreamRecord>();
                  record->number = int(streams.size()) + 1;
                  streams.append(record);
                  return std::make_unique<FakeStream>(record);
              },
              timing)
    {
    }
    void start(int frameRate = 60)
    {
        supervisor.start(
            frameRate,
            [this](CVPixelBufferRef, const FrameSource::Geometry &) { ++frames; },
            [this](const FrameSource::Failure &failure) { failures.append(failure); });
    }
    StreamRecord &last() { return *streams.last(); }
    void sendFrame(StreamRecord &record)
    {
        CVPixelBufferRef picture = makePicture();
        record.events.frame(picture, TestGeometry);
        CVPixelBufferRelease(picture);
    }
};

/** Fast timers: the logic is the same, the test is short. */
CaptureSupervisor::Timing fast()
{
    CaptureSupervisor::Timing timing;
    timing.initialFrameMs = 60;
    timing.stallMs = 200;
    timing.settleMs = 40;
    timing.restartMinMs = 20;
    timing.restartMaxMs = 80;
    timing.maxFailures = 3;
    return timing;
}
}

class MacCaptureSupervisorTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void geometryHasEvenPixelsAndKeepsThePoints()
    {
        const auto geometry = makeGeometry(QRect(-1920, 0, 1920, 1080), QSize(3841, 2161), 7);
        QCOMPARE(geometry.pixels, QSize(3840, 2160));
        QCOMPARE(geometry.points, QRect(-1920, 0, 1920, 1080));
        QCOMPARE(geometry.name, QStringLiteral("Display 7"));
    }

    void startsOneStreamAndForwardsItsPictures()
    {
        Rig rig(fast());
        rig.start(30);
        QCOMPARE(rig.streams.size(), 1);
        QVERIFY(rig.last().started);
        QCOMPARE(rig.last().frameRate, 30);
        rig.sendFrame(rig.last());
        rig.sendFrame(rig.last());
        QCOMPARE(rig.frames, 2);
    }

    void aStreamThatStoppedIsReplacedAndTheReasonIsLoggedOnce()
    {
        Rig rig(fast());
        rig.start();
        rig.last().events.stopped(QStringLiteral("the display went away"), false);
        QTRY_COMPARE(rig.streams.size(), 2);
        QVERIFY(rig.streams.first()->stopped);
        rig.last().events.stopped(QStringLiteral("the display went away"), false);
        QTRY_COMPARE(rig.streams.size(), 3);
        QCOMPARE(rig.failures.size(), 1); // the same reason twice: reported once
        QCOMPARE(rig.failures.first().kind, FrameSource::Failure::Kind::Transient);
    }

    void aDeniedPermissionIsFatalAndNotRetried()
    {
        Rig rig(fast());
        rig.start();
        rig.last().events.stopped(QStringLiteral("the user declined"), true);
        QCOMPARE(rig.failures.size(), 1);
        QCOMPARE(rig.failures.first().kind, FrameSource::Failure::Kind::PermissionDenied);
        QTest::qWait(150);
        QCOMPARE(rig.streams.size(), 1);
    }

    void aStreamThatKeepsFailingGivesUp()
    {
        Rig rig(fast());
        rig.start();
        for (int i = 0; i < 4; ++i) {
            QTRY_COMPARE(rig.streams.size(), i + 1);
            rig.last().events.stopped(QStringLiteral("failure %1").arg(i), false);
        }
        QVERIFY(!rig.failures.isEmpty());
        QCOMPARE(rig.failures.last().kind, FrameSource::Failure::Kind::Fatal);
        QTest::qWait(150);
        QCOMPARE(rig.streams.size(), 4); // maxFailures restarts, then nothing more
    }

    void aSignOfLifeResetsTheFailureCount()
    {
        Rig rig(fast());
        rig.start();
        for (int i = 0; i < 6; ++i) {
            QTRY_COMPARE(rig.streams.size(), i + 1);
            rig.last().events.alive();
            rig.last().events.stopped(QStringLiteral("failure %1").arg(i), false);
        }
        QTRY_COMPARE(rig.streams.size(), 7);
        for (const auto &failure : rig.failures) QVERIFY(failure.kind != FrameSource::Failure::Kind::Fatal);
    }

    void aQuietButLivingStreamIsLeftAlone()
    {
        Rig rig(fast());
        rig.start();
        for (int i = 0; i < 12; ++i) { // 12 x 50 ms, far beyond the 200 ms stall limit
            rig.last().events.alive(); // "nothing changed" samples of a static screen
            QTest::qWait(50);
        }
        QCOMPARE(rig.streams.size(), 1);
    }

    void aSilentStreamIsRestarted()
    {
        Rig rig(fast());
        rig.start();
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 2000);
        QVERIFY(rig.streams.first()->stopped);
    }

    void withoutAPictureASnapshotIsTaken()
    {
        Rig rig(fast());
        rig.start();
        QTRY_COMPARE(rig.frames, 1);
        QCOMPARE(rig.last().snapshots, 1);
        QTest::qWait(150);
        QCOMPARE(rig.last().snapshots, 1); // one picture is enough
    }

    void aFailedSnapshotIsTriedAgain()
    {
        Rig rig(fast());
        rig.start();
        rig.last().snapshotWorks = false;
        QTRY_VERIFY(rig.last().snapshots >= 2);
        QCOMPARE(rig.frames, 0);
        rig.last().snapshotWorks = true;
        QTRY_COMPARE(rig.frames, 1);
    }

    void resendDeliversTheNewestPictureAgain()
    {
        Rig rig(fast());
        rig.start();
        rig.sendFrame(rig.last());
        QCOMPARE(rig.frames, 1);
        rig.supervisor.resend();
        QCOMPARE(rig.frames, 2);
        QCOMPARE(rig.last().snapshots, 0);
    }

    void resendWithoutAPictureTakesASnapshot()
    {
        Rig rig(fast());
        rig.start();
        rig.supervisor.resend();
        QCOMPARE(rig.frames, 1);
        QCOMPARE(rig.last().snapshots, 1);
    }

    void aBurstOfDisplayChangesIsOneRestart()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.initialFrameMs = 5000; // no automatic snapshot: this test asks for the new picture itself
        Rig rig(timing);
        rig.start();
        rig.sendFrame(rig.last());
        for (int i = 0; i < 4; ++i) {
            rig.supervisor.displayChanged();
            QTest::qWait(10);
        }
        QTRY_COMPARE(rig.streams.size(), 2);
        rig.last().events.alive(); // the new stream lives, it is only quiet
        QTest::qWait(80);
        QCOMPARE(rig.streams.size(), 2); // one restart for the whole burst
        QCOMPARE(rig.last().snapshots, 0);
        // The old picture may have another size now: it is not offered again, the new stream is asked for one.
        const int before = rig.frames;
        rig.supervisor.resend();
        QCOMPARE(rig.last().snapshots, 1); // would be 0 (and the old picture sent) if forgetPicture() were missing
        QCOMPARE(rig.frames, before + 1);
    }

    void whatAnOldStreamStillReportsIsIgnored()
    {
        Rig rig(fast());
        rig.start();
        const auto oldStream = rig.streams.first();
        rig.supervisor.displayChanged();
        QTRY_COMPARE(rig.streams.size(), 2);
        CVPixelBufferRef picture = makePicture();
        oldStream->events.frame(picture, TestGeometry);
        CVPixelBufferRelease(picture);
        oldStream->events.stopped(QStringLiteral("late"), true);
        QCOMPARE(rig.frames, 0);
        QVERIFY(rig.failures.isEmpty());
    }

    void startingAgainChangesTheFrameRateThroughANewStream()
    {
        Rig rig(fast());
        rig.start(60);
        rig.start(15);
        QCOMPARE(rig.streams.size(), 2);
        QCOMPARE(rig.last().frameRate, 15);
        QVERIFY(rig.streams.first()->stopped);
    }

    void stopClosesTheStreamAndSilencesEverything()
    {
        Rig rig(fast());
        rig.start();
        rig.supervisor.stop();
        QVERIFY(rig.last().stopped);
        QTest::qWait(300);
        QCOMPARE(rig.streams.size(), 1);
        QCOMPARE(rig.frames, 0);
    }
};

QTEST_GUILESS_MAIN(MacCaptureSupervisorTest)
#include "MacCaptureSupervisorTest.moc"
```

Register in `autotests/MacTests.cmake`: `krdp_mac_test(MacCaptureSupervisorTest LINK KRdpMacWorker Qt6::Gui)`; in `TestLabels.cmake` add `MacCaptureSupervisorTest` to the `unit` list (it needs only CoreVideo pixel buffers and timers).

- [ ] **Step 2: Run it to see it fail.** Sync, build and test on the Mac, `-R MacCaptureSupervisorTest`. Expected: build error `'CaptureSupervisor.h' file not found`.

- [ ] **Step 3: Change `FrameSource.h`** to this (`Failed` now carries a kind; `resend()` is new):

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

#include <functional>

#include <CoreVideo/CoreVideo.h>

namespace KRdp
{
/**
 * One screen's pictures for the Mac worker. start() may be called again to change the frame rate. Both callbacks
 * run on the worker's main thread. A source that loses its screen keeps trying by itself; it tells \a failed what
 * went wrong (once per distinct reason) and, when it gives up for good, with a Fatal or PermissionDenied failure.
 */
class FrameSource
{
public:
    struct Geometry {
        QSize pixels; ///< the size of every buffer delivered
        QRect points; ///< the screen's rectangle in the global point space input is posted to
        QString name;
        bool operator==(const Geometry &) const = default;
    };
    struct Failure {
        enum class Kind {
            Transient, ///< the source is retrying by itself; for the log
            Fatal, ///< the source has given up: the worker must end
            PermissionDenied, ///< macOS refused Screen Recording: the worker must tell the broker and end
        };
        Kind kind = Kind::Transient;
        QString reason;
    };
    using Frame = std::function<void(CVPixelBufferRef image, const Geometry &geometry)>;
    using Failed = std::function<void(const Failure &failure)>;

    virtual ~FrameSource() = default;
    virtual void start(int frameRate, Frame frame, Failed failed) = 0;
    virtual void stop() = 0;
    /**
     * Deliver the newest picture again (through the Frame callback given to start()), or take one now when there is
     * none yet. A screen that has not changed sends nothing by itself, so a new encoder or a keyframe request needs this.
     * Default: nothing, for sources that always keep moving.
     */
    virtual void resend() {}
};
}
```

- [ ] **Step 4: Adapt the two users of `Failed`, by hand, so the tree builds after this task.** Task 4's `patch_worker.py` is anchored on exactly this result: keep the text identical.
  1. `server/mac/TestPatternSource.cpp`, in `start()`: the line `if (failed) failed(QStringLiteral("cannot create pixel buffers"));` becomes `if (failed) failed({Failure::Kind::Fatal, QStringLiteral("cannot create pixel buffers")});`. Task 4 does not touch this file.
  2. `server/mac/MacWorker.cpp`: both `m_source->start(...)` calls (in `start()`, and in the frame-rate branch of the encoder-configuration handler) pass the lambda `[](const QString &reason) { qWarning().noquote() << "Screen capture:" << reason; }` as `Failed`. Replace the lambda, in both places, with `[](const FrameSource::Failure &failure) { qWarning().noquote() << "Screen capture:" << failure.reason; }` (one line, same indentation). Task 4 patches the code around them and expects exactly this lambda.

- [ ] **Step 5: Create the stream interface** `server/mac/ScreenStream.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QRect>
#include <QSize>
#include <QString>

#include <functional>

#include <CoreVideo/CoreVideo.h>

#include "FrameSource.h"

namespace KRdp
{
/**
 * One capture stream of the main display. Everything happens on the worker's main thread: start() returns at once and
 * the stream reports through \a Events later. A stream is used once: after it stopped (itself or through stop()) the
 * supervisor drops it and makes a new one.
 */
class ScreenStream
{
public:
    struct Events {
        /** A new picture. The image is valid only during the call: retain it to keep it. */
        std::function<void(CVPixelBufferRef image, const FrameSource::Geometry &geometry)> frame;
        /** The stream is alive: called for every sample it delivers. Not a heartbeat on a static screen (gate A): snapshots prove liveness. */
        std::function<void()> alive;
        /** The stream ended or could not start. \a permissionDenied: macOS refused Screen Recording. */
        std::function<void(const QString &reason, bool permissionDenied)> stopped;
    };
    /** The same shape as Events::frame, for snapshot(): a null image says the picture could not be taken. */
    using Snapshot = std::function<void(CVPixelBufferRef image, const FrameSource::Geometry &geometry)>;

    virtual ~ScreenStream() = default;
    virtual void start(int frameRate, Events events) = 0;
    virtual void stop() = 0;
    /** One picture of the display right now, whatever the stream is doing (the stream must have been started). */
    virtual void snapshot(Snapshot done) = 0;
};

/**
 * The geometry of a display for the encoder and for input: both pixel sides even (4:2:0 video), the screen's
 * rectangle in global points as it is. \a nativePixels is the display's real resolution.
 */
inline FrameSource::Geometry makeGeometry(const QRect &pointsRect, const QSize &nativePixels, quint32 displayId)
{
    return {QSize(nativePixels.width() & ~1, nativePixels.height() & ~1), pointsRect, QStringLiteral("Display %1").arg(displayId)};
}
}
```

- [ ] **Step 6: Create the supervisor.** `server/mac/CaptureSupervisor.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>

#include "FrameSource.h"
#include "ScreenStream.h"

namespace KRdp
{
struct CaptureTiming {
    int initialFrameMs = 1000; ///< no picture yet after this: take one by snapshot
    int stallMs = 5000; ///< no sign of life for this long: restart the stream
    int settleMs = 500; ///< display changes this close together restart once
    int restartMinMs = 500; ///< the pause before the first restart, doubled up to restartMaxMs
    int restartMaxMs = 5000;
    int maxFailures = 6; ///< restarts in a row without a sign of life, then the source gives up
};

/**
 * Keeps one screen capture running: a new stream after the old one ended (with a growing pause), after the display
 * changed (once it settles), or after it went silent; a first picture even when the screen never changes; the newest
 * picture again on request. No macOS API in here: a ScreenStream does the capturing, so all of this is tested with a fake.
 *
 * A stream that is quiet is not a stream that is dead. (Original text; gate A disproved the Idle-sample heartbeat: real
 * ScreenCaptureKit delivers one sample after open and then nothing on a static screen, so liveness on a quiet stream is
 * proven by successful snapshots. See D10 and server/mac/CaptureSupervisor.h for the shipped text.)
 */
class CaptureSupervisor : public QObject
{
    Q_OBJECT
public:
    using Timing = CaptureTiming;
    using StreamFactory = std::function<std::unique_ptr<ScreenStream>()>;

    explicit CaptureSupervisor(StreamFactory factory, Timing timing = {}, QObject *parent = nullptr);
    ~CaptureSupervisor() override;

    /** Starts, or restarts at the new \a frameRate when already running. */
    void start(int frameRate, FrameSource::Frame frame, FrameSource::Failed failed);
    void stop();
    void resend();
    /** A display was added, removed or reconfigured. */
    void displayChanged();
    /** Streams opened so far (tests). */
    int streamsOpened() const { return m_opened; }

private:
    void open();
    void closeStream();
    void restartNow(const QString &reason);
    void streamStopped(quint64 generation, const QString &reason, bool permissionDenied);
    void alive(quint64 generation);
    void gotFrame(CVPixelBufferRef image, const FrameSource::Geometry &geometry);
    void takeSnapshot(quint64 generation);
    void checkStall();
    void scheduleRestart(const QString &reason);
    void report(FrameSource::Failure::Kind kind, const QString &reason);
    void keep(CVPixelBufferRef image, const FrameSource::Geometry &geometry);
    void forgetPicture();

    StreamFactory m_factory;
    Timing m_timing;
    std::unique_ptr<ScreenStream> m_stream;
    FrameSource::Frame m_frame;
    FrameSource::Failed m_failed;
    int m_frameRate = 60;
    bool m_running = false;
    quint64 m_generation = 0; ///< events of an older stream are ignored
    int m_opened = 0;
    int m_failures = 0; ///< restarts in a row without a sign of life
    int m_delayMs = 0;
    bool m_gotFrame = false; ///< this stream delivered a picture
    CVPixelBufferRef m_last = nullptr;
    FrameSource::Geometry m_lastGeometry;
    QString m_lastReported;
    QElapsedTimer m_silence;
    QTimer m_initialTimer;
    QTimer m_stallTimer;
    QTimer m_settleTimer;
    QTimer m_restartTimer;
    QString m_restartReason;
};
}
```

`server/mac/CaptureSupervisor.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CaptureSupervisor.h"

#include <QDebug>

#include <algorithm>

namespace KRdp
{
CaptureSupervisor::CaptureSupervisor(StreamFactory factory, Timing timing, QObject *parent)
    : QObject(parent)
    , m_factory(std::move(factory))
    , m_timing(timing)
{
    for (QTimer *timer : {&m_initialTimer, &m_settleTimer, &m_restartTimer}) timer->setSingleShot(true);
    m_initialTimer.setInterval(m_timing.initialFrameMs);
    m_settleTimer.setInterval(m_timing.settleMs);
    m_stallTimer.setInterval(std::max(10, m_timing.stallMs / 5));
    connect(&m_initialTimer, &QTimer::timeout, this, [this] { takeSnapshot(m_generation); });
    connect(&m_stallTimer, &QTimer::timeout, this, &CaptureSupervisor::checkStall);
    connect(&m_settleTimer, &QTimer::timeout, this, [this] { restartNow(QStringLiteral("the display changed")); });
    connect(&m_restartTimer, &QTimer::timeout, this, [this] {
        closeStream();
        open();
    });
}

CaptureSupervisor::~CaptureSupervisor()
{
    stop();
}

void CaptureSupervisor::start(int frameRate, FrameSource::Frame frame, FrameSource::Failed failed)
{
    const bool wasRunning = m_running;
    m_frameRate = frameRate;
    m_frame = std::move(frame);
    m_failed = std::move(failed);
    m_running = true;
    if (wasRunning) {
        closeStream();
    }
    m_failures = 0;
    m_delayMs = m_timing.restartMinMs;
    open();
}

void CaptureSupervisor::stop()
{
    m_running = false;
    for (QTimer *timer : {&m_initialTimer, &m_stallTimer, &m_settleTimer, &m_restartTimer}) timer->stop();
    closeStream();
    forgetPicture();
}

void CaptureSupervisor::open()
{
    if (!m_running) return;
    ++m_generation;
    ++m_opened;
    m_gotFrame = false;
    m_silence.restart();
    m_stream = m_factory();
    const quint64 generation = m_generation;
    ScreenStream::Events events;
    events.frame = [this, generation](CVPixelBufferRef image, const FrameSource::Geometry &geometry) {
        if (generation == m_generation) gotFrame(image, geometry);
    };
    events.alive = [this, generation] { alive(generation); };
    events.stopped = [this, generation](const QString &reason, bool permissionDenied) { streamStopped(generation, reason, permissionDenied); };
    m_initialTimer.start();
    m_stallTimer.start();
    m_stream->start(m_frameRate, std::move(events));
}

void CaptureSupervisor::closeStream()
{
    m_initialTimer.stop();
    m_stallTimer.stop();
    ++m_generation; // whatever the old stream still reports is stale
    if (m_stream) {
        m_stream->stop();
        // The stream may be inside its own callback right now: it is destroyed from the event loop, not from here.
        std::shared_ptr<ScreenStream> old(std::move(m_stream));
        QTimer::singleShot(0, this, [old] {});
    }
}

void CaptureSupervisor::restartNow(const QString &reason)
{
    if (!m_running) return;
    qInfo().noquote() << "Screen capture restarts:" << reason;
    closeStream();
    forgetPicture(); // the screen may have another size now
    open();
}

void CaptureSupervisor::alive(quint64 generation)
{
    if (generation != m_generation) return;
    m_silence.restart();
    m_failures = 0;
    m_delayMs = m_timing.restartMinMs;
}

void CaptureSupervisor::gotFrame(CVPixelBufferRef image, const FrameSource::Geometry &geometry)
{
    m_gotFrame = true;
    m_initialTimer.stop();
    alive(m_generation);
    keep(image, geometry);
    if (m_frame) m_frame(image, geometry);
}

void CaptureSupervisor::takeSnapshot(quint64 generation)
{
    if (!m_running || !m_stream || generation != m_generation || m_gotFrame) return;
    m_stream->snapshot([this, generation](CVPixelBufferRef image, const FrameSource::Geometry &geometry) {
        if (generation != m_generation || !m_running) return;
        if (!image) {
            m_initialTimer.start(); // try again; the screen may be asleep for now
            return;
        }
        gotFrame(image, geometry);
    });
}

void CaptureSupervisor::resend()
{
    if (!m_running) return;
    if (m_last) {
        if (m_frame) m_frame(m_last, m_lastGeometry);
    } else if (m_stream) {
        takeSnapshot(m_generation);
    }
}

void CaptureSupervisor::displayChanged()
{
    if (m_running) m_settleTimer.start(); // restarts the countdown: a burst of changes is one restart
}

void CaptureSupervisor::checkStall()
{
    if (!m_stream || m_silence.elapsed() < m_timing.stallMs) return;
    qWarning() << "Screen capture sent nothing for" << m_silence.elapsed() << "ms";
    scheduleRestart(QStringLiteral("screen capture went silent"));
}

void CaptureSupervisor::streamStopped(quint64 generation, const QString &reason, bool permissionDenied)
{
    if (generation != m_generation || !m_running) return;
    if (permissionDenied) {
        report(FrameSource::Failure::Kind::PermissionDenied, reason);
        stop();
        return;
    }
    scheduleRestart(reason);
}

void CaptureSupervisor::scheduleRestart(const QString &reason)
{
    closeStream();
    if (++m_failures > m_timing.maxFailures) {
        report(FrameSource::Failure::Kind::Fatal, QStringLiteral("screen capture keeps failing: %1").arg(reason));
        stop();
        return;
    }
    report(FrameSource::Failure::Kind::Transient, reason);
    m_restartTimer.start(m_delayMs);
    m_delayMs = std::min(m_delayMs * 2, m_timing.restartMaxMs);
}

void CaptureSupervisor::report(FrameSource::Failure::Kind kind, const QString &reason)
{
    if (kind == FrameSource::Failure::Kind::Transient) {
        if (reason == m_lastReported) return; // once per distinct reason
        m_lastReported = reason;
    }
    if (m_failed) m_failed({kind, reason});
}

void CaptureSupervisor::keep(CVPixelBufferRef image, const FrameSource::Geometry &geometry)
{
    CVPixelBufferRetain(image);
    if (m_last) CVPixelBufferRelease(m_last);
    m_last = image;
    m_lastGeometry = geometry;
}

void CaptureSupervisor::forgetPicture()
{
    if (m_last) CVPixelBufferRelease(m_last);
    m_last = nullptr;
}
}
```

- [ ] **Step 7: CMake.** In `server/mac/CMakeLists.txt` add `CaptureSupervisor.cpp` to `KRdpMacWorker`'s sources (`target_sources(KRdpMacWorker PRIVATE CaptureSupervisor.cpp)`); it already links CoreVideo and Qt.

- [ ] **Step 8: Run the test.** Expected: all 16 tests pass, none longer than 3 s. A flaky timing test is a failure of the plan, not of the machine: widen the `fast()` timings in the test, not the production defaults.

- [ ] **Step 9: Run the whole Mac set** (the `FrameSource` change touches 2a tests): all pass.

- [ ] **Step 10: Commit** (`feat(mac): CaptureSupervisor with restart, watchdog, snapshot and resend`).

**What stays untested:** whether real ScreenCaptureKit behaves like the fake (Task 6, gate A).

---

### Task 3: Refusal reasons reach the client (shared code)

**Files:**
- Modify: `server/ConsoleWorkerWire.h`, `server/ConsoleWorkerEndpoint.h`, `server/ConsoleWorkerEndpoint.cpp`, `server/ConsoleHostController.h`, `server/ConsoleHostController.cpp`, `autotests/ConsoleWorkerEndpointTest.cpp`, `autotests/ConsoleHostLifecycleTest.cpp`
- Doc (outside the worktree): `/home/westers/dev/farside/KRDPCTL-V2-CONTRACT.md`

**Interfaces:**
- Produces: `ConsoleWorkerWire::PermissionMissingError` (`QLatin1StringView "permission-missing"`); signal `ConsoleWorkerEndpoint::permissionMissing(const QString &detail)` (emitted before `protocolError`, like `encoderFailed`); the broker refuses waiting clients with reason `permission-missing` and a readable message; every refusal sends `session-end{reason, errorInfo, message}` before the ERRINFO close, which is delayed by 250 ms. The Linux wire is unchanged (D9). The existing test seam `m_recordSent` also sees that `session-end` record (step 6.4). Needs Steve's OK for D6/D8(a) before starting.
- Consumes: nothing.

- [ ] **Step 1: Failing endpoint test.** In `autotests/ConsoleWorkerEndpointTest.cpp` next to `encoderFailureIsReportedBeforeTheWorkerIsDropped`, add (and declare the slot in the class like its neighbours):

```cpp
// 2b: an Error record tagged permission-missing says what macOS refused, before the worker is dropped.
void ConsoleWorkerEndpointTest::aMissingPermissionIsReportedBeforeTheWorkerIsDropped()
{
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QStringList order;
    QStringList details;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::permissionMissing, this, [&](const QString &detail) { order << QStringLiteral("permission"); details << detail; });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::encoderFailed, this, [&](const QString &) { order << QStringLiteral("encoder"); });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&](const QString &) { order << QStringLiteral("error"); });
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error, QByteArrayLiteral("permission-missing: screen-recording,accessibility")));
    w.worker.flush();
    QTRY_VERIFY(order.contains(QStringLiteral("error")));
    QCOMPARE(order, QStringList({QStringLiteral("permission"), QStringLiteral("error")}));
    QCOMPARE(details, QStringList{QStringLiteral("screen-recording,accessibility")});
    QVERIFY(!w.endpoint.ready());
}
```

- [ ] **Step 2: Run it (Linux `ConsoleWorkerEndpointTest`, via the Linux sets' build and `ctest -R ConsoleWorkerEndpointTest`).** Expected: compile failure, no `permissionMissing`.

- [ ] **Step 3: Implement.** `ConsoleWorkerWire.h`, after `EncoderFailedError`:

```cpp
/// Prefix of an Error record's payload when the worker lacks a permission of its operating system (macOS Screen Recording or
/// Accessibility). The rest is ": " and a comma-separated list of what is missing ("screen-recording,accessibility"). The wire
/// version does not change: a broker that does not know the prefix treats the record as any other worker failure.
inline constexpr QLatin1StringView PermissionMissingError{"permission-missing"};
```

`ConsoleWorkerEndpoint.h`, after `encoderFailed`:

```cpp
    /** The worker is missing an operating-system permission (an Error record tagged ConsoleWorkerWire::PermissionMissingError): emitted just before protocolError(). */
    void permissionMissing(const QString &detail);
```

`ConsoleWorkerEndpoint.cpp`, in the `Kind::Error` branch right after the `encoderFailed` block:

```cpp
            if (reason.startsWith(ConsoleWorkerWire::PermissionMissingError)) {
                QString detail = reason.mid(ConsoleWorkerWire::PermissionMissingError.size());
                if (detail.startsWith(QLatin1Char(':'))) detail.remove(0, 1);
                Q_EMIT permissionMissing(detail.trimmed());
                if (!m_worker) return false;
            }
```

- [ ] **Step 4: Run the endpoint test.** Expected: passes; the existing `encoderFailureIsReportedBeforeTheWorkerIsDropped` still passes.

- [ ] **Step 5: Failing controller tests.** In `autotests/ConsoleHostLifecycleTest.cpp`, next to `aClientIsRefusedWhenNoWorkerBecomesReady` and `ownerOnlyRefusesEveryoneButTheConsoleUser` (same harness: `Server`, `FakeLauncher`, `Me`, `user()`), add the helper and three tests. They observe the records through the existing `m_recordSent` seam (step 6.4 makes it see the refusal's `session-end` record, which is handed to the seam whether or not the test connection has a control channel; the fake `RdpConnection(&server, -1)` has none) and the closes through `setRefuse`.

```cpp
// The session-end record among the records a host handed to its connections, or an empty object.
QJsonObject sessionEndOf(const QList<QJsonObject> &records)
{
    for (const QJsonObject &record : records) {
        if (record.value(QStringLiteral("type")).toString() == QStringLiteral("session-end")) return record;
    }
    return {};
}

// 2b: a worker that reports a missing permission gets the waiting client refused with that reason, not "cannot be captured".
void aMissingPermissionRefusesTheClientWithItsReason()
{
    QTemporaryDir runtime;
    Server server;
    FakeLauncher launcher;
    ConsoleHostController host(&server, launcher.functions(), runtime.path());
    host.setWorkerReadyLimit(60000); // the ready deadline must not be what refuses this client
    host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
    QList<quint32> refused;
    host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
    QList<QJsonObject> sent;
    host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
    host.setSeatSessions({user(QStringLiteral("3"), Me)});
    RdpConnection client(&server, -1);
    host.addClient(&client);
    Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
    Q_EMIT host.m_endpoint.permissionMissing(QStringLiteral("screen-recording"));
    QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 3000);
    QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_DENIED_CONNECTION));
    const QJsonObject end = sessionEndOf(sent);
    QCOMPARE(end.value(QStringLiteral("reason")).toString(), QStringLiteral("permission-missing"));
    const QString text = end.value(QStringLiteral("message")).toString();
    QVERIFY2(text.contains(QStringLiteral("Screen & System Audio Recording")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("System Settings")), qPrintable(text));
}

// 2b: every refusal sends session-end{reason, message} before the ERRINFO close, so the client can show the reason.
void aRefusalSendsSessionEndBeforeTheClose()
{
    QTemporaryDir runtime;
    Server server;
    FakeLauncher launcher;
    ConsoleHostController host(&server, launcher.functions(), runtime.path());
    host.setWorkerReadyLimit(50); // no worker becomes ready: the deadline refuses the client
    host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
    QStringList order;
    QJsonObject sessionEnd;
    host.setRefuse([&order](RdpConnection *, quint32) { order << QStringLiteral("close"); });
    host.m_recordSent = [&](RdpConnection *, const QJsonObject &record) {
        if (record.value(QStringLiteral("type")).toString() == QStringLiteral("session-end")) {
            sessionEnd = record;
            order << QStringLiteral("session-end");
        }
    };
    host.setSeatSessions({user(QStringLiteral("3"), Me)});
    RdpConnection client(&server, -1);
    host.addClient(&client);
    Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
    QTRY_COMPARE_WITH_TIMEOUT(order, QStringList({QStringLiteral("session-end"), QStringLiteral("close")}), 3000); // the close waits 250 ms
    QCOMPARE(sessionEnd.value(QStringLiteral("reason")).toString(), QStringLiteral("unavailable"));
    QCOMPARE(sessionEnd.value(QStringLiteral("errorInfo")).toInteger(), qint64(ERRINFO_SERVER_DENIED_CONNECTION));
    QVERIFY(!sessionEnd.value(QStringLiteral("message")).toString().isEmpty());
}

// 2b: the owner-only refusal (ERRINFO 0x9, which a client reads as "wrong password") carries its own reason too.
void aNotOwnerRefusalCarriesItsReasonToo()
{
    Server server;
    ConsoleHostController host(&server, {}, {});
    host.setOwnerOnly(true);
    host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 1001; });
    QList<quint32> refused;
    host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
    QList<QJsonObject> sent;
    host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
    RdpConnection nobodySignedIn(&server, -1);
    host.addClient(&nobodySignedIn);
    Q_EMIT nobodySignedIn.stateChanged(RdpConnection::State::Streaming);
    QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 3000);
    QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
    const QJsonObject end = sessionEndOf(sent);
    QCOMPARE(end.value(QStringLiteral("reason")).toString(), QStringLiteral("not-owner"));
    QCOMPARE(end.value(QStringLiteral("errorInfo")).toInteger(), qint64(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
    QVERIFY(!end.value(QStringLiteral("message")).toString().isEmpty());
}
```

Declare the slots like the neighbours. If a harness detail differs (fixture names, whether `user()` needs a third argument), adapt the test code to the real names; the three assertions of each test stay.

- [ ] **Step 6: Implement in `ConsoleHostController`.**
 1. `ConsoleHostController.h`: add `QString m_workerRefusal;` and `QString m_workerRefusalCode;` next to `m_readyDeadline`; slot `void workerPermissionMissing(const QString &detail);`; `void refuseWaitingClients(const QString &message, const QString &code);` and `void sendRefusalRecord(RdpConnection *connection, const QJsonObject &record);`.
 2. `.cpp`: connect `m_endpoint.permissionMissing` to the slot where `encoderFailed` is connected (the constructor). Implementation:

```cpp
void ConsoleHostController::workerPermissionMissing(const QString &detail)
{
    QStringList names;
    for (const QString &token : detail.split(u',', Qt::SkipEmptyParts)) {
        const QString trimmed = token.trimmed();
        if (trimmed == u"screen-recording") names << u"Screen & System Audio Recording"_s;
        else if (trimmed == u"accessibility") names << u"Accessibility"_s;
    }
    if (names.isEmpty()) names << u"the permissions it needs"_s;
    m_workerRefusalCode = u"permission-missing"_s;
    m_workerRefusal = u"this computer has not given Farside permission for %1: open System Settings > Privacy & Security and switch Farside Worker on"_s.arg(names.join(u" and "_s));
    refuseWaitingClients(m_workerRefusal, m_workerRefusalCode);
}
```

 3. Factor the loop in `workerReadyDeadlineElapsed` into `refuseWaitingClients(message, code)` which evicts every admitted client with `ERRINFO_SERVER_DENIED_CONNECTION`; `workerReadyDeadlineElapsed` calls it with `m_workerRefusal`/`m_workerRefusalCode` when set, else the existing text and `u"unavailable"_s`. Clear both strings where the worker becomes ready.
 4. `evictClient`: keep the guarded `requestError` record, add the `session-end` record through the new helper, and delay the close:

```cpp
    if (connection) {
        if (connection->hasControlChannel()) {
            // Own client only: a readable reason in its UI. Never required.
            connection->sendControlRecord(BrokerControlRecords::requestError(u"console"_s, code, message));
        }
        // 2b (D6): the reason the client keeps and shows (it ignores requestError without a request). Sent before the close.
        sendRefusalRecord(connection, LayoutControl::sessionEndRecord(code, errorInfo, message));
        // The standard path every RDP client understands: disconnect with an ERRINFO reason. Queued and 250 ms late so the
        // session-end record is flushed first (the close ends the connection); never inside its own emission or our loops.
        QTimer::singleShot(250, this, [this, connection, errorInfo] {
            if (connection && m_refuse) m_refuse(connection, errorInfo);
        });
    }
```

```cpp
/** A refusal's reason for an own client. The same guard as the requestError record (a stock client has no control channel and
 *  must not make sendControlRecord warn on every refusal); the test seam sees the record either way, and is empty on a real host. */
void ConsoleHostController::sendRefusalRecord(RdpConnection *connection, const QJsonObject &record)
{
    if (m_recordSent) m_recordSent(connection, record);
    if (connection->hasControlChannel()) connection->sendControlRecord(record);
}
```
   Include `LayoutControl.h` and `<QTimer>` if not yet included. On Linux the only differences are the extra record (own clients), the 250 ms and the seam being empty.

- [ ] **Step 7: Run the Linux sets** (Common commands). Expected: all pass, including the two new tests and the unchanged Linux tests of `evictClient` (adapt a Linux test only if it asserts the exact record list of a refusal; if one does, show Steve the diff, since that is D8(a)).

- [ ] **Step 8: Contract text.** Add to `/home/westers/dev/farside/KRDPCTL-V2-CONTRACT.md` (note for Steve: that folder is not a repository this agent commits to) in the `session-end` section: reasons `unavailable`, `permission-missing`, `not-owner` sent with a `message` on a refusal before the ERRINFO close (about 250 ms earlier), and, closing the open ledger item, the reason `encoder-failed` with its meaning ("the host's capture session ended because its encoder kept failing").

- [ ] **Step 9: Build the shared libraries on the Mac** (sync, build and test on the Mac): all pass.

- [ ] **Step 10: Commit** (`feat(console): refusal reasons as session-end; permission-missing from the worker`).

**What stays untested:** the client showing the text (Task 8), a real macOS permission refusal (gate A).

---

### Task 4: Permissions, and the MacWorker that uses them

**Files:**
- Create: `server/mac/Permissions.h`, `server/mac/Permissions.cpp`, `autotests/MacPermissionsTest.cpp`
- Modify: `server/mac/MacWorker.h`, `server/mac/MacWorker.cpp`, `server/mac/workermain.cpp`, `server/mac/CMakeLists.txt`, `autotests/MacWorkerTest.cpp`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 2 (`FrameSource::Failure`, `resend()`), Task 3 (`ConsoleWorkerWire::PermissionMissingError`).
- Produces: `PermissionState {screenRecording, accessibility; all(); missingTokens(); missingNames()}`, `PermissionKind {ScreenRecording, Accessibility}`, `permissionName(kind)`, `PermissionState::firstMissing()` (the grant order, D5), `Permissions {check() const; request(PermissionKind); static system()}`; `MacWorker::setPermissions(std::shared_ptr<Permissions>)`, `bool MacWorker::setEncoder(...)` (false once started or null), `MacWorker::requestStop()`, `static MacWorker::pointFor(geometry, pixels)` and `deltaFor(geometry, pixels)` (both `std::optional<QPointF>`); the worker sends `Error "permission-missing: <tokens>"` before Ready when permissions are missing, a Hidden `CursorShape` once at start, and calls `resend()` on RequestKeyFrame, encoder reopen and codec change.

- [ ] **Step 1: Failing tests.** Create `autotests/MacPermissionsTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "Permissions.h"

using namespace KRdp;

class MacPermissionsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void nothingIsMissingWhenEverythingIsAllowed()
    {
        const PermissionState state{true, true};
        QVERIFY(state.all());
        QVERIFY(state.missingTokens().isEmpty());
        QVERIFY(state.missingNames().isEmpty());
    }

    void missingPermissionsAreNamedForTheWireAndForThePerson()
    {
        QCOMPARE(PermissionState({false, true}).missingTokens(), QByteArray("screen-recording"));
        QCOMPARE(PermissionState({true, false}).missingTokens(), QByteArray("accessibility"));
        QCOMPARE(PermissionState({false, false}).missingTokens(), QByteArray("screen-recording,accessibility"));
        QCOMPARE(PermissionState({false, false}).missingNames(),
                 QStringList({QStringLiteral("Screen & System Audio Recording"), QStringLiteral("Accessibility")}));
        QVERIFY(!PermissionState({false, true}).all());
    }

    // check() must never prompt: it runs at every worker start. The answer depends on the machine, so only that it returns.
    void theSystemCheckReturnsWithoutAsking()
    {
        const auto permissions = Permissions::system();
        QVERIFY(permissions);
        const PermissionState first = permissions->check();
        const PermissionState second = permissions->check();
        QCOMPARE(first.all(), second.all());
    }
    // The grant run asks for one permission per run, Screen Recording first (D5): macOS applies it to a new process only.
    void theGrantRunAsksForTheFirstMissingPermissionOnly()
    {
        QVERIFY(PermissionState({false, false}).firstMissing() == PermissionKind::ScreenRecording);
        QVERIFY(PermissionState({false, true}).firstMissing() == PermissionKind::ScreenRecording);
        QVERIFY(PermissionState({true, false}).firstMissing() == PermissionKind::Accessibility);
        QVERIFY(!PermissionState({true, true}).firstMissing());
        QCOMPARE(permissionName(PermissionKind::ScreenRecording), QStringLiteral("Screen & System Audio Recording"));
        QCOMPARE(permissionName(PermissionKind::Accessibility), QStringLiteral("Accessibility"));
    }
};

QTEST_GUILESS_MAIN(MacPermissionsTest)
#include "MacPermissionsTest.moc"
```

Register `krdp_mac_test(MacPermissionsTest LINK KRdpMacWorker)` and add `MacPermissionsTest` to the `unit` label list (`check()` only reads state; it never prompts or captures).

Apply `patch_workertest.py` (below) to `autotests/MacWorkerTest.cpp`: it adds a `ControlledSource`, a `FakePermissions`, a `Rig` that accepts a source, permissions and a before-start hook, and the tests `aMissingPermissionIsReportedAndEndsTheWorkerWithoutCapturing`, `allowedPermissionsStartTheCapture`, `aSourceThatLosesItsPermissionTellsTheBroker`, `aFatalSourceEndsTheWorkerAndATransientOneDoesNot`, `theClientIsToldToShowNoPointerOfItsOwn`, `aKeyframeRequestAsksTheSourceForAPictureAgain`, `aNewCodecAsksTheSourceForAPictureToStartFrom`, `pointerInputIsClampedToTheScreenAndNonsenseIsDropped`, `keysNeedNoScreenAndRelativeMovesAreScaled`, `requestStopReleasesEverythingHeldAndEndsWithZero`, `theEncoderCannotBeReplacedOnceTheWorkerHasStarted`. Before running it, read the current `MacWorkerTest.cpp`: the patch assumes the 2a names `Rig`, `FakeInput` (with `positions` and `releases` members), `records`, `saw(Kind)`, `lastFrame()`, `pump()`, `broker`, `input`; if a name differs, adjust the patch's test bodies to the real names (the structure of each test stays).

`patch_workertest.py`:

```python
import sys
d=sys.argv[1]
p=d+'/MacWorkerTest.cpp'
s=open(p).read()
def sub(old,new):
    global s
    if s.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in MacWorkerTest.cpp: %s"%(s.count(old),old[:70]))
    s=s.replace(old,new,1)
sub('#include "TestPatternSource.h"\n','#include <functional>\n\n#include <QSignalSpy>\n\n#include "Permissions.h"\n#include "TestPatternSource.h"\n')
sub('''/** An encoder that fails, loses pictures or refuses to reopen on demand. */''','''/** A source the test drives: it delivers a picture only when told to, and counts what the worker asks of it. */
class ControlledSource : public FrameSource
{
public:
    int starts = 0;
    int resends = 0;
    bool stopped = false;
    Frame frame;
    Failed failed;

    void start(int, Frame newFrame, Failed newFailed) override
    {
        ++starts;
        frame = std::move(newFrame);
        failed = std::move(newFailed);
    }
    void stop() override { stopped = true; }
    void resend() override { ++resends; }
    void deliver()
    {
        const void *keys[] = {kCVPixelBufferIOSurfacePropertiesKey};
        CFDictionaryRef empty = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const void *values[] = {empty};
        CFDictionaryRef attributes = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CVPixelBufferRef buffer = nullptr;
        CVPixelBufferCreate(nullptr, 640, 480, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attributes, &buffer);
        CFRelease(attributes);
        CFRelease(empty);
        frame(buffer, Geometry{QSize(640, 480), QRect(100, 50, 320, 240), QStringLiteral("Controlled")});
        CVPixelBufferRelease(buffer);
    }
};

class FakePermissions : public Permissions
{
public:
    PermissionState state{true, true};
    PermissionState check() const override { return state; }
    void request(PermissionKind) override {}
};

/** An encoder that fails, loses pictures or refuses to reopen on demand. */''')
sub('''    explicit Rig(std::unique_ptr<VtEncoder> encoder = {})
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<ScaledSource>(), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        if (encoder) worker->setEncoder(std::move(encoder));
        worker->start(pair.client, 501);
    }''','''    explicit Rig(std::unique_ptr<VtEncoder> encoder = {}, std::unique_ptr<FrameSource> source = {}, std::shared_ptr<Permissions> permissions = {}, std::function<void(MacWorker &)> beforeStart = {})
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        if (!source) source = std::make_unique<ScaledSource>();
        worker = std::make_unique<MacWorker>(std::move(source), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        if (encoder) worker->setEncoder(std::move(encoder));
        if (permissions) worker->setPermissions(std::move(permissions));
        if (beforeStart) beforeStart(*worker); // attach signal spies here: start() can emit finished() before the constructor returns
        worker->start(pair.client, 501);
    }
    std::optional<QByteArray> errorPayload()
    {
        pump();
        for (const auto &record : records) {
            if (record.kind == Wire::Kind::Error) return record.payload;
        }
        return std::nullopt;
    }''')
sub('''};

QTEST_GUILESS_MAIN(MacWorkerTest)''','''
    void aMissingPermissionIsReportedAndEndsTheWorkerWithoutCapturing()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        auto permissions = std::make_shared<FakePermissions>();
        permissions->state = {false, true};
        // start() reports the missing permission and finishes before the Rig's constructor returns: the spy has to exist before that.
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, std::move(source), permissions, [&finished](MacWorker &worker) { finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished); });
        QVERIFY(finished);
        QTRY_VERIFY(rig.errorPayload());
        QCOMPARE(*rig.errorPayload(), QByteArray("permission-missing: screen-recording"));
        QCOMPARE(finished->size(), 1); // a spy created after the Rig would have seen nothing: this fails if the worker does not finish
        QCOMPARE(finished->first().first().toInt(), 1);
        QCOMPARE(controlled->starts, 0);
    }

    void allowedPermissionsStartTheCapture()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source), std::make_shared<FakePermissions>());
        QCOMPARE(controlled->starts, 1);
        QVERIFY(!rig.errorPayload());
    }

    void aSourceThatLosesItsPermissionTellsTheBroker()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        controlled->failed({FrameSource::Failure::Kind::PermissionDenied, QStringLiteral("declined")});
        QTRY_VERIFY(rig.errorPayload());
        QCOMPARE(*rig.errorPayload(), QByteArray("permission-missing: screen-recording"));
        QTRY_COMPARE(finished.size(), 1);
    }

    void aFatalSourceEndsTheWorkerAndATransientOneDoesNot()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        controlled->failed({FrameSource::Failure::Kind::Transient, QStringLiteral("retrying")});
        QTest::qWait(100);
        QCOMPARE(finished.size(), 0);
        controlled->failed({FrameSource::Failure::Kind::Fatal, QStringLiteral("gave up")});
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
        QVERIFY(!rig.errorPayload()); // not a permission problem: the broker is told nothing special
    }

    void theClientIsToldToShowNoPointerOfItsOwn()
    {
        Rig rig;
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        for (const auto &record : rig.records) {
            if (const auto cursor = Wire::cursorShape(record)) {
                QCOMPARE(cursor->type, Wire::CursorShape::Type::Hidden);
                return;
            }
        }
        QFAIL("no cursor record");
    }

    void aKeyframeRequestAsksTheSourceForAPictureAgain()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        controlled->deliver();
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(controlled->resends, 0);
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        QTRY_COMPARE(controlled->resends, 1);
    }

    void aNewCodecAsksTheSourceForAPictureToStartFrom()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        controlled->deliver();
        QTRY_VERIFY(rig.lastFrame());
        Wire::EncoderConfig config;
        config.generation = 3;
        config.codec = VideoCodec::Hevc;
        rig.broker.write(Wire::frame(Wire::ControlState{3, true}));
        rig.broker.write(Wire::frame(config));
        QTRY_COMPARE(controlled->resends, 1);
    }

    void pointerInputIsClampedToTheScreenAndNonsenseIsDropped()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        const auto send = [&rig](QPointF position) {
            Wire::Input input;
            input.type = Wire::Input::Type::Mouse;
            input.eventType = QEvent::MouseMove;
            input.position = position;
            rig.broker.write(Wire::frame(input));
        };
        send(QPointF(100000, 100000));
        send(QPointF(-50, -50));
        send(QPointF(std::nan(""), 10));
        send(QPointF(1e300, std::numeric_limits<double>::infinity()));
        send(QPointF(320, 240)); // the sentinel: it arrives after the others, so they have all been seen
        QTRY_COMPARE(rig.input.positions.size(), 3);
        QCOMPARE(rig.input.positions.at(0), QPointF(419.5, 289.5)); // the last pixel of a 640x480 picture on a 320x240 screen at (100, 50)
        QCOMPARE(rig.input.positions.at(1), QPointF(100, 50));
        QCOMPARE(rig.input.positions.at(2), QPointF(260, 170));
    }

    void keysNeedNoScreenAndRelativeMovesAreScaled()
    {
        FrameSource::Geometry geometry{QSize(640, 480), QRect(100, 50, 320, 240), QStringLiteral("g")};
        QCOMPARE(*MacWorker::deltaFor(geometry, QPointF(10, 6)), QPointF(5, 3));
        QVERIFY(!MacWorker::deltaFor(geometry, QPointF(std::nan(""), 1)));
        QVERIFY(!MacWorker::pointFor({}, QPointF(1, 1))); // no screen yet
        QCOMPARE(*MacWorker::deltaFor({}, QPointF(10, 6)), QPointF(10, 6));
        Rig rig({}, std::make_unique<ControlledSource>()); // no picture, so no geometry
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        Wire::Input key;
        key.type = Wire::Input::Type::Key;
        key.eventType = QEvent::KeyPress;
        key.nativeScanCode = 30;
        rig.broker.write(Wire::frame(key));
        QTRY_COMPARE(rig.input.positions.size(), 1);
        QCOMPARE(rig.input.positions.first(), QPointF());
    }

    void requestStopReleasesEverythingHeldAndEndsWithZero()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        const int before = rig.input.releases;
        rig.worker->requestStop();
        QCOMPARE(rig.input.releases, before + 1);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void theEncoderCannotBeReplacedOnceTheWorkerHasStarted()
    {
        Rig rig;
        QVERIFY(!rig.worker->setEncoder(std::make_unique<VtEncoder>()));
        QVERIFY(!rig.worker->setEncoder({}));
    }
};

QTEST_GUILESS_MAIN(MacWorkerTest)''')
open(p,'w').write(s)
```

- [ ] **Step 2: Run to see failures.** Expected: `MacPermissionsTest` fails to build (`Permissions.h` not found); `MacWorkerTest` fails to build (`setPermissions`, `requestStop`).

- [ ] **Step 3: Permissions.** Create `server/mac/Permissions.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QStringList>

#include <memory>
#include <optional>

namespace KRdp
{
enum class PermissionKind {
    ScreenRecording, ///< "Screen & System Audio Recording"
    Accessibility, ///< "Accessibility": the control and the posting of input events
};

/** The name System Settings shows. */
QString permissionName(PermissionKind kind);

/** What macOS lets this worker do. Accessibility covers both the control and the posting of input events. */
struct PermissionState {
    bool screenRecording = false;
    bool accessibility = false;
    bool all() const { return screenRecording && accessibility; }
    /** The wire tokens of what is missing, "screen-recording,accessibility": the Error record's detail. */
    QByteArray missingTokens() const;
    /** Names as System Settings shows them. */
    QStringList missingNames() const;
    /** What the grant run asks for next: Screen Recording first, then Accessibility (D5). None when everything is allowed. */
    std::optional<PermissionKind> firstMissing() const;
};

/** The macOS permission checks, behind an interface so the worker is tested with a fake. */
class Permissions
{
public:
    virtual ~Permissions() = default;
    /** Never prompts. */
    virtual PermissionState check() const = 0;
    /** Asks macOS for ONE permission: prompts the person at the Mac. Only for the grant run, one kind per run. */
    virtual void request(PermissionKind kind) = 0;
    static std::unique_ptr<Permissions> system();
};
}
```

`server/mac/Permissions.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "Permissions.h"

#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>

namespace KRdp
{
QString permissionName(PermissionKind kind)
{
    return kind == PermissionKind::ScreenRecording ? QStringLiteral("Screen & System Audio Recording") : QStringLiteral("Accessibility");
}

QByteArray PermissionState::missingTokens() const
{
    QByteArrayList tokens;
    if (!screenRecording) tokens.append("screen-recording");
    if (!accessibility) tokens.append("accessibility");
    return tokens.join(',');
}

QStringList PermissionState::missingNames() const
{
    QStringList names;
    if (!screenRecording) names.append(permissionName(PermissionKind::ScreenRecording));
    if (!accessibility) names.append(permissionName(PermissionKind::Accessibility));
    return names;
}

std::optional<PermissionKind> PermissionState::firstMissing() const
{
    if (!screenRecording) return PermissionKind::ScreenRecording;
    if (!accessibility) return PermissionKind::Accessibility;
    return std::nullopt;
}

namespace
{
class SystemPermissions final : public Permissions
{
public:
    PermissionState check() const override
    {
        return {CGPreflightScreenCaptureAccess(), AXIsProcessTrusted() && CGPreflightPostEventAccess()};
    }

    void request(PermissionKind kind) override
    {
        if (kind == PermissionKind::ScreenRecording) {
            if (!CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();
            return;
        }
        const void *keys[] = {kAXTrustedCheckOptionPrompt};
        const void *values[] = {kCFBooleanTrue};
        CFDictionaryRef options = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        AXIsProcessTrustedWithOptions(options);
        CFRelease(options);
        if (!CGPreflightPostEventAccess()) CGRequestPostEventAccess();
    }
};
}

std::unique_ptr<Permissions> Permissions::system()
{
    return std::make_unique<SystemPermissions>();
}
}
```

CMake: `target_sources(KRdpMacWorker PRIVATE Permissions.cpp)` and add `"-framework ApplicationServices"` to its link libraries.

- [ ] **Step 4: Patch the worker.** Run `python3 patch_worker.py <dir of server/mac>` (below). It edits `MacWorker.h` and `MacWorker.cpp` by exact-text replacement, anchored on the 2a text **as Task 2 step 4 left it** (the `Failed` lambdas already take a `FrameSource::Failure`; `TestPatternSource.cpp` is not touched here). It checks every anchor exactly once before it writes any file; when one does not match it exits with `anchor found N times (need exactly 1) in <file>: ...` and changes nothing, and then you make the same edit by hand following the script's intent (each `sub` call is one self-contained edit). Then add the constant: `ConsoleWorkerWire::PermissionMissingError` exists from Task 3.

`patch_worker.py`:

```python
import re,sys
d=sys.argv[1]
texts={}
def sub(path, old, new, count=1):
    s=texts[path] if path in texts else open(path).read()
    if s.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in %s: %s"%(s.count(old),path,old[:60]))
    texts[path]=s.replace(old,new,count)

h=d+'/MacWorker.h'
sub(h,'#include "InputSink.h"\n','#include "InputSink.h"\n#include "Permissions.h"\n')
sub(h,'''    /** Replaces the encoder (tests: a double that fails on demand). Before start(). */
    void setEncoder(std::unique_ptr<VtEncoder> encoder) { m_encoder = std::move(encoder); }
''','''    /** Replaces the encoder (tests: a double that fails on demand). False, and nothing changes, once start() was called. */
    bool setEncoder(std::unique_ptr<VtEncoder> encoder);

    /** What macOS lets this worker do; checked at start(). Without one the worker assumes it may do everything. Before start(). */
    void setPermissions(std::shared_ptr<Permissions> permissions) { m_permissions = std::move(permissions); }
''')
sub(h,'''    bool start(qintptr socketDescriptor, quint32 uid);
''','''    bool start(qintptr socketDescriptor, quint32 uid);

    /** Ends the worker as the broker's Stop does (exit code 0), releasing every held key and button. For SIGTERM. */
    void requestStop() { finish(0); }

    /** Where a client point in picture pixels is in the screen's global points, clamped to the screen; none when it is not finite. */
    static std::optional<QPointF> pointFor(const FrameSource::Geometry &geometry, const QPointF &pixels);
    /** A relative movement in picture pixels as points; none when it is not finite. */
    static std::optional<QPointF> deltaFor(const FrameSource::Geometry &geometry, const QPointF &pixels);
''')
sub(h,'''    QPointF globalPoint(const QPointF &pixels) const;
    void finish(int exitCode);''','''    void inject(const ConsoleWorkerWire::Input &input);
    void startSource();
    void sourceFailed(const FrameSource::Failure &failure);
    void denyPermissions(const QByteArray &tokens);
    /** Asks the source for a picture on the next turn of the event loop (never from inside capture()). */
    void requestPicture();
    void finish(int exitCode);''')
sub(h,'''    bool m_finished = false;
};''','''    std::shared_ptr<Permissions> m_permissions;
    bool m_started = false;
    bool m_pointerRefusalLogged = false;
    bool m_finished = false;
};''')

c=d+'/MacWorker.cpp'
sub(c,'#include <QDebug>\n','#include <QDebug>\n\n#include <cmath>\n')
sub(c,'''bool MacWorker::start(qintptr socketDescriptor, quint32 uid)
{
    if (!m_socket.setSocketDescriptor(socketDescriptor)) {''','''bool MacWorker::setEncoder(std::unique_ptr<VtEncoder> encoder)
{
    if (m_started || !encoder) return false;
    m_encoder = std::move(encoder);
    return true;
}

bool MacWorker::start(qintptr socketDescriptor, quint32 uid)
{
    if (m_started) return false;
    m_started = true;
    if (!m_socket.setSocketDescriptor(socketDescriptor)) {''')
sub(c,'''    m_heartbeat.start();
    m_source->start(
        m_frameRate,
        [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
        [](const FrameSource::Failure &failure) { qWarning().noquote() << "Screen capture:" << failure.reason; });
    return true;
}
''','''    m_heartbeat.start();
    if (m_permissions) {
        const PermissionState state = m_permissions->check();
        if (!state.all()) {
            qWarning().noquote() << "macOS has not allowed this worker:" << state.missingNames().join(QStringLiteral(", "));
            denyPermissions(state.missingTokens());
            return true; // the connection is still ours to close
        }
    }
    // The Mac's own pointer is part of the picture (the capture draws it): the client shows none of its own.
    ConsoleWorkerWire::CursorShape hidden;
    hidden.type = ConsoleWorkerWire::CursorShape::Type::Hidden;
    m_outbox.cursor(hidden);
    startSource();
    return true;
}

void MacWorker::startSource()
{
    m_source->start(
        m_frameRate,
        [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
        [this](const FrameSource::Failure &failure) { sourceFailed(failure); });
}

void MacWorker::sourceFailed(const FrameSource::Failure &failure)
{
    if (m_finished) return;
    qWarning().noquote() << "Screen capture:" << failure.reason;
    if (failure.kind == FrameSource::Failure::Kind::PermissionDenied) {
        denyPermissions(PermissionState{false, true}.missingTokens());
    } else if (failure.kind == FrameSource::Failure::Kind::Fatal) {
        finish(1);
    }
}

/** Tells the broker which permission is missing (it refuses the client with that reason), then ends: launchd restarts us. */
void MacWorker::denyPermissions(const QByteArray &tokens)
{
    send(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error, QByteArray(ConsoleWorkerWire::PermissionMissingError.data()) + ": " + tokens));
    finish(1);
}

void MacWorker::requestPicture()
{
    QMetaObject::invokeMethod(
        this,
        [this] {
            if (!m_finished) m_source->resend();
        },
        Qt::QueuedConnection);
}
''')
sub(c,'''    qWarning() << "The video encoder keeps failing; reopening it";
    m_encoder->close();
    if (!openEncoder(m_geometry)) finish(1);
}''','''    qWarning() << "The video encoder keeps failing; reopening it";
    m_encoder->close();
    if (!openEncoder(m_geometry)) {
        finish(1);
        return;
    }
    requestPicture(); // a screen that has not changed sends nothing for the new encoder to start from
}''')
sub(c,'''    } else if (record.kind == Kind::RequestKeyFrame) {
        m_encoder->requestKeyFrame();''','''    } else if (record.kind == Kind::RequestKeyFrame) {
        m_encoder->requestKeyFrame();
        requestPicture();''')
sub(c,'''        if (m_control.active) {
            m_input->inject(*input, globalPoint(input->position));
        }''','''        if (m_control.active) inject(*input);''')
sub(c,'''QPointF MacWorker::globalPoint(const QPointF &pixels) const
{
    // The client points at pixels of the picture; input is posted in the screen's global points.
    if (m_geometry.pixels.isEmpty()) {
        return {};
    }
    return QPointF(m_geometry.points.x() + pixels.x() * m_geometry.points.width() / m_geometry.pixels.width(),
                   m_geometry.points.y() + pixels.y() * m_geometry.points.height() / m_geometry.pixels.height());
}''','''std::optional<QPointF> MacWorker::pointFor(const FrameSource::Geometry &geometry, const QPointF &pixels)
{
    // The client points at pixels of the picture; input is posted in the screen's global points.
    if (geometry.pixels.isEmpty() || geometry.points.isEmpty() || !std::isfinite(pixels.x()) || !std::isfinite(pixels.y())) {
        return std::nullopt;
    }
    // Inside the picture, so inside the screen: a point on the far edge would belong to the display next to it.
    const double x = qBound(0.0, pixels.x(), double(geometry.pixels.width() - 1));
    const double y = qBound(0.0, pixels.y(), double(geometry.pixels.height() - 1));
    return QPointF(geometry.points.x() + x * geometry.points.width() / geometry.pixels.width(),
                   geometry.points.y() + y * geometry.points.height() / geometry.pixels.height());
}

std::optional<QPointF> MacWorker::deltaFor(const FrameSource::Geometry &geometry, const QPointF &pixels)
{
    if (!std::isfinite(pixels.x()) || !std::isfinite(pixels.y())) return std::nullopt;
    if (geometry.pixels.isEmpty() || geometry.points.isEmpty()) return pixels;
    return QPointF(pixels.x() * geometry.points.width() / geometry.pixels.width(), pixels.y() * geometry.points.height() / geometry.pixels.height());
}

void MacWorker::inject(const ConsoleWorkerWire::Input &input)
{
    using Type = ConsoleWorkerWire::Input::Type;
    std::optional<QPointF> where = QPointF(); // a key has no position and needs no screen
    if (input.type == Type::Mouse || input.type == Type::Wheel) where = pointFor(m_geometry, input.position);
    else if (input.type == Type::RelativePointer) where = deltaFor(m_geometry, input.position);
    if (!where) {
        if (!std::exchange(m_pointerRefusalLogged, true)) qWarning() << "Pointer input dropped: no screen yet, or a position that is not a number";
        return;
    }
    m_input->inject(input, *where);
}''')
sub(c,'''    if (frameRate != m_frameRate) {
        m_frameRate = frameRate;
        m_encoder->setFrameRate(frameRate);
        m_source->start(
            m_frameRate,
            [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
            [](const FrameSource::Failure &failure) { qWarning().noquote() << "Screen capture:" << failure.reason; });
    }''','''    if (frameRate != m_frameRate) {
        m_frameRate = frameRate;
        m_encoder->setFrameRate(frameRate);
        startSource();
    }''')
sub(c,'''        m_codec = codec; // the next picture reopens the encoder, starting with a keyframe
''','''        m_codec = codec; // the next picture reopens the encoder, starting with a keyframe
        requestPicture(); // ... and a screen that does not change has to supply that picture
''')
# Every anchor matched exactly once: only now are the files written (TestPatternSource.cpp was changed in Task 2 step 4).
for path,text in texts.items(): open(path,'w').write(text)
```

(`MacWorker.h` also needs `#include <optional>`, `<memory>` if absent.)

- [ ] **Step 5: workermain: SIGTERM, source choice, grant mode.** Replace `LoggingInput`-only construction with these changes to `server/mac/workermain.cpp`:
 1. Options: `--source capture|testpattern` (default `capture` once Task 6 exists; until then the worker keeps `testpattern` and logs that capture is not built in) and `--request-permissions` (one-shot, flag).
 2. Self-pipe SIGTERM/SIGINT handler, the same pattern as `consolehost.cpp` (copy its `signalPipe`/`QSocketNotifier` code): on the signal, if a worker exists call `worker->requestStop()` (which emits `finished(0)` after releasing input), else `QCoreApplication::exit(0)`.
 3. With `--request-permissions` (the grant run: ONE permission per run, in the D5 order, because macOS applies Screen Recording to a process started after the switch): `auto permissions = KRdp::Permissions::system();` print one line per permission with its state, names only (`Screen & System Audio Recording: allowed|missing`, `Accessibility: allowed|missing`); take `const auto next = permissions->check().firstMissing();` when there is none print `grant: all allowed` and exit 0; otherwise call `permissions->request(*next)` (never the second permission in the same run), print `grant: asked for <name>; switch Farside Worker on in System Settings, then run grant again`, keep the process (and so its prompt) alive for at most 20 s while polling `check()` once a second (Accessibility can turn allowed in that time; Screen Recording will not, it needs a new process), print the state lines again, and exit 0 when everything is allowed, 2 otherwise. The branch comes before `EncoderSupport::probe()` and before any worker object exists. No window is opened by the process itself; macOS shows its prompts.
 4. Normal mode: `worker->setPermissions(std::shared_ptr<KRdp::Permissions>(KRdp::Permissions::system().release()));` before `start()`.
 5. Source: `std::unique_ptr<KRdp::FrameSource>` chosen by `--source`; the capture class is constructed in Task 6.

- [ ] **Step 6: Run the tests.** `MacPermissionsTest`, `MacWorkerTest` (note: it carries the `gpu` label because it uses VideoToolbox) and the rest of the Mac set. Expected: all pass. `MacWorkerSeamTest` must still pass unchanged (it uses `TestPatternSource`).

- [ ] **Step 7: Commit** (`feat(mac): permissions, cursor, resend, clamped pointer input and SIGTERM in the worker`).

**What stays untested:** `Permissions::system().check()` answers on a LaunchAgent (gate A); `--request-permissions` (Task 9 and gate A).

---

### Task 5: VtEncoder hardening

**Files:**
- Modify: `server/mac/VtEncoder.h`, `server/mac/VtEncoder.cpp`, `autotests/MacVtEncoderTest.cpp`

**Interfaces:**
- Produces: `static QByteArray VtEncoder::toAnnexB(CMSampleBufferRef, bool hevc, bool keyFrame)` (empty when the sample is not what its format says), `static bool VtEncoder::isKeyFrameSample(CMSampleBufferRef)` (false only when `NotSync` is true), `open()` fails when frame reordering cannot be switched off, other property refusals are logged, `encode()` rejects an image whose size differs from the configuration (once-logged).

- [ ] **Step 1: Failing tests.** Apply `patch_vttest.py` to `autotests/MacVtEncoderTest.cpp` (it adds helpers that encode one real keyframe and build samples with 2- and 4-byte NAL length prefixes from its SPS/PPS, and the tests `aPictureOfAnotherSizeIsRefused`, `theNalLengthPrefixComesFromTheFormatDescription`, `aSampleThatIsNotWhatItsFormatSaysGivesNothing`, `onlyNotSyncTrueMarksADependentFrame`). Read the file's existing `open()` configuration struct and `TestPatternSource` constructor use first, and adapt the helper `encodeOneKeyFrame` if the 2a names differ.

```python
import sys
d=sys.argv[1]
p=d+'/MacVtEncoderTest.cpp'
s=open(p).read()
def sub(old,new):
    global s
    if s.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in MacVtEncoderTest.cpp: %s"%(s.count(old),old[:70]))
    s=s.replace(old,new,1)
sub('#include <QTest>\n','#include <QTest>\n\n#include <CoreMedia/CoreMedia.h>\n')
sub('''int firstNalType(''','''/** The NAL units of an Annex B stream, without their start codes. */
QList<QByteArray> splitNals(const QByteArray &annexB)
{
    const QByteArray startCode("\\0\\0\\0\\1", 4);
    QList<QByteArray> nals;
    qsizetype at = annexB.indexOf(startCode);
    while (at >= 0) {
        const qsizetype next = annexB.indexOf(startCode, at + 4);
        nals.append(annexB.mid(at + 4, next < 0 ? -1 : next - at - 4));
        at = next;
    }
    return nals;
}

/** One real keyframe from the hardware encoder. */
QByteArray encodeOneKeyFrame()
{
    QMutex mutex;
    QByteArray first;
    VtEncoder encoder;
    QString error;
    if (!encoder.open({QSize(640, 480), 30, 80, VideoCodec::Avc420},
                      [&](const QByteArray &data, bool key) {
                          QMutexLocker lock(&mutex);
                          if (first.isEmpty() && key) first = data;
                      },
                      &error)) {
        return {};
    }
    TestPatternSource source(QSize(640, 480));
    int sent = 0;
    source.start(30, [&](CVPixelBufferRef image, const FrameSource::Geometry &) { if (sent < 1) encoder.encode(image, ++sent * 33333); }, {});
    for (int i = 0; i < 100 && sent < 1; ++i) QTest::qWait(50);
    source.stop();
    encoder.flush();
    QMutexLocker lock(&mutex);
    return first;
}

/** A sample whose NAL units are \\a nals behind a length prefix of \\a prefix bytes, described by SPS and PPS from the keyframe. */
CMSampleBufferRef makeSample(const QList<QByteArray> &keyFrameNals, int prefix, QByteArray &storage)
{
    QList<QByteArray> parameterSets;
    for (const auto &nal : keyFrameNals) {
        const int type = quint8(nal[0]) & 0x1f;
        if (type == 7 || type == 8) parameterSets.append(nal);
        else {
            for (int shift = prefix - 1; shift >= 0; --shift) storage.append(char((nal.size() >> (8 * shift)) & 0xff));
            storage += nal;
        }
    }
    const uint8_t *pointers[] = {reinterpret_cast<const uint8_t *>(parameterSets[0].constData()), reinterpret_cast<const uint8_t *>(parameterSets[1].constData())};
    const size_t sizes[] = {size_t(parameterSets[0].size()), size_t(parameterSets[1].size())};
    CMFormatDescriptionRef format = nullptr;
    if (CMVideoFormatDescriptionCreateFromH264ParameterSets(nullptr, 2, pointers, sizes, prefix, &format) != noErr) return nullptr;
    CMBlockBufferRef block = nullptr;
    CMBlockBufferCreateWithMemoryBlock(nullptr, storage.data(), size_t(storage.size()), kCFAllocatorNull, nullptr, 0, size_t(storage.size()), 0, &block);
    CMSampleBufferRef sample = nullptr;
    const size_t length = size_t(storage.size());
    CMSampleBufferCreateReady(nullptr, block, format, 1, 0, nullptr, 1, &length, &sample);
    CFRelease(block);
    CFRelease(format);
    return sample;
}

int firstNalType(''')
sub('''    void otherCodecsAreRefused()''','''    void aPictureOfAnotherSizeIsRefused()
    {
        VtEncoder encoder;
        QString error;
        QVERIFY2(encoder.open({QSize(640, 480), 30, 80, VideoCodec::Avc420}, [](const QByteArray &, bool) {}, &error), qPrintable(error));
        TestPatternSource wrong(QSize(320, 240));
        int calls = 0;
        bool accepted = true;
        wrong.start(30, [&](CVPixelBufferRef image, const FrameSource::Geometry &) { ++calls; accepted = encoder.encode(image, 0); }, {});
        QTRY_VERIFY_WITH_TIMEOUT(calls > 0, 5000);
        wrong.stop();
        QVERIFY(!accepted);
    }

    void theNalLengthPrefixComesFromTheFormatDescription()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QVERIFY(nals.size() >= 3); // SPS, PPS, picture
        for (const int prefix : {2, 4}) { // a 1-byte prefix cannot hold a picture of this size
            QByteArray storage;
            CMSampleBufferRef sample = makeSample(nals, prefix, storage);
            QVERIFY2(sample, "cannot build a test sample");
            QByteArray expected;
            for (const auto &nal : nals) expected += QByteArray("\\0\\0\\0\\1", 4) + nal;
            QCOMPARE(VtEncoder::toAnnexB(sample, false, true), expected);
            QByteArray withoutSets;
            for (const auto &nal : nals) {
                const int type = quint8(nal[0]) & 0x1f;
                if (type != 7 && type != 8) withoutSets += QByteArray("\\0\\0\\0\\1", 4) + nal;
            }
            QCOMPARE(VtEncoder::toAnnexB(sample, false, false), withoutSets);
            CFRelease(sample);
        }
    }

    void aSampleThatIsNotWhatItsFormatSaysGivesNothing()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QByteArray storage;
        CMSampleBufferRef sample = makeSample(nals, 4, storage);
        QVERIFY(sample);
        storage.append('\\1'); // a stray byte after the last unit
        // The block buffer references \\a storage: the sample now claims one byte more than any NAL unit covers.
        CMBlockBufferRef block = nullptr;
        CMBlockBufferCreateWithMemoryBlock(nullptr, storage.data(), size_t(storage.size()), kCFAllocatorNull, nullptr, 0, size_t(storage.size()), 0, &block);
        CMSampleBufferRef bad = nullptr;
        const size_t length = size_t(storage.size());
        CMSampleBufferCreateReady(nullptr, block, CMSampleBufferGetFormatDescription(sample), 1, 0, nullptr, 1, &length, &bad);
        QVERIFY(bad);
        QVERIFY(VtEncoder::toAnnexB(bad, false, true).isEmpty());
        CFRelease(bad);
        CFRelease(block);
        CFRelease(sample);
    }

    void onlyNotSyncTrueMarksADependentFrame()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QByteArray storage;
        CMSampleBufferRef sample = makeSample(nals, 4, storage);
        QVERIFY(sample);
        QVERIFY(VtEncoder::isKeyFrameSample(sample)); // no attachment: a sync sample
        const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, true);
        const auto dictionary = const_cast<CFMutableDictionaryRef>(static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0)));
        CFDictionarySetValue(dictionary, kCMSampleAttachmentKey_NotSync, kCFBooleanFalse);
        QVERIFY(VtEncoder::isKeyFrameSample(sample));
        CFDictionarySetValue(dictionary, kCMSampleAttachmentKey_NotSync, kCFBooleanTrue);
        QVERIFY(!VtEncoder::isKeyFrameSample(sample));
        CFRelease(sample);
    }

    void otherCodecsAreRefused()''')
open(p,'w').write(s)
```

- [ ] **Step 2: Run:** `MacVtEncoderTest` fails to build (`toAnnexB`, `isKeyFrameSample` not members).

- [ ] **Step 3: Implement.** Run `python3 patch_vt.py server/mac` (it rewrites the two functions, makes `setNumber` return a status, adds `setProperty`, the size check and the `open()` hardening). It checks every anchor exactly once before it writes anything (Global Constraints); if it stops with `anchor found N times ...`, nothing was changed: make the same edit by hand.

```python
import sys
d=sys.argv[1]
texts={}
def sub(path, old, new):
    s=texts[path] if path in texts else open(path).read()
    if s.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in %s: %s"%(s.count(old),path,old[:70]))
    texts[path]=s.replace(old,new,1)
def once(text, old, new):
    if text.count(old)!=1: raise SystemExit("anchor found %d times (need exactly 1) in VtEncoder.cpp: %s"%(text.count(old),old[:70]))
    return text.replace(old,new,1)
h=d+'/VtEncoder.h'
sub(h,'''    /** The target bit rate for a size, rate and quality (0..100): 0.02 to 0.12 bits per pixel. */
    static int bitRate(QSize size, int frameRate, quint8 quality);
''','''    /** The target bit rate for a size, rate and quality (0..100): 0.02 to 0.12 bits per pixel. */
    static int bitRate(QSize size, int frameRate, quint8 quality);

    /**
     * One encoder sample as Annex B: parameter sets in front of a keyframe, every NAL unit behind a start code. The length of
     * the sample's NAL length prefix is read from its format description. Empty when the sample cannot be converted.
     */
    static QByteArray toAnnexB(CMSampleBufferRef sample, bool hevc, bool keyFrame);
    /** False only when the sample says it depends on an earlier one (kCMSampleAttachmentKey_NotSync is true). */
    static bool isKeyFrameSample(CMSampleBufferRef sample);
''')
sub(h,'''    void setNumber(CFStringRef key, int value);
''','''    OSStatus setNumber(CFStringRef key, int value);
    OSStatus setProperty(CFStringRef key, CFTypeRef value);
''')
sub(h,'''    bool m_keyFrameWanted = false;
};''','''    bool m_keyFrameWanted = false;
    bool m_sizeMismatchLogged = false;
};''')
c=d+'/VtEncoder.cpp'
s=open(c).read()
a=s.index('bool isKeyFrame(CMSampleBufferRef sample)')
b=s.index('VtEncoder::~VtEncoder()')
s=s[:a].rstrip()+'\n}\n\n'+s[b:]
# fix namespace closing: original anonymous namespace ended with "}\n" before the destructor; we re-closed it above
s=once(s,'#include <CoreMedia/CoreMedia.h>\n','#include <QDebug>\n\n#include <CoreMedia/CoreMedia.h>\n')
s=once(s,'''VtEncoder::~VtEncoder()''','''bool VtEncoder::isKeyFrameSample(CMSampleBufferRef sample)
{
    const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (!attachments || CFArrayGetCount(attachments) == 0) return true;
    const auto first = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
    // The key is present on dependent frames only, but only its value says so: "NotSync = false" is still a sync sample.
    const auto notSync = static_cast<CFBooleanRef>(CFDictionaryGetValue(first, kCMSampleAttachmentKey_NotSync));
    return !(notSync && CFBooleanGetValue(notSync));
}

QByteArray VtEncoder::toAnnexB(CMSampleBufferRef sample, bool hevc, bool keyFrame)
{
    QByteArray result;
    const CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
    if (!format) return {};
    int nalHeader = 0; // the length prefix of every NAL unit in the sample: 1, 2 or 4 bytes, as the format says
    size_t count = 0;
    const auto read = [format, hevc, &nalHeader](size_t index, const uint8_t **set, size_t *size, size_t *total) {
        return hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, index, set, size, total, &nalHeader)
                    : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, index, set, size, total, &nalHeader);
    };
    if (read(0, nullptr, nullptr, &count) != noErr || nalHeader < 1 || nalHeader > 4) return {};
    if (keyFrame) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t *set = nullptr;
            size_t size = 0;
            if (read(i, &set, &size, nullptr) != noErr) return {};
            result += StartCode;
            result.append(reinterpret_cast<const char *>(set), qsizetype(size));
        }
    }
    const CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    const size_t total = block ? CMBlockBufferGetDataLength(block) : 0;
    QByteArray data(qsizetype(total), Qt::Uninitialized);
    if (!total || CMBlockBufferCopyDataBytes(block, 0, total, data.data()) != kCMBlockBufferNoErr) return {};
    qsizetype offset = 0;
    while (offset + nalHeader <= data.size()) {
        quint32 length = 0;
        for (int i = 0; i < nalHeader; ++i) length = (length << 8) | quint8(data[offset + i]);
        offset += nalHeader;
        if (qsizetype(length) > data.size() - offset) return {};
        result += StartCode;
        result.append(data.constData() + offset, qsizetype(length));
        offset += qsizetype(length);
    }
    return offset == data.size() ? result : QByteArray(); // bytes left over: the sample is not what the format says
}

VtEncoder::~VtEncoder()''')
s=once(s,'''void VtEncoder::setNumber(CFStringRef key, int value)
{
    if (!m_session) return;
    CFNumberRef number = CFNumberCreate(nullptr, kCFNumberIntType, &value);
    VTSessionSetProperty(m_session, key, number);
    CFRelease(number);
}''','''OSStatus VtEncoder::setProperty(CFStringRef key, CFTypeRef value)
{
    if (!m_session) return kVTInvalidSessionErr;
    const OSStatus status = VTSessionSetProperty(m_session, key, value);
    if (status != noErr) qWarning().noquote() << "VideoToolbox refused" << QString::fromCFString(key) << "(status" << int(status) << ")";
    return status;
}

OSStatus VtEncoder::setNumber(CFStringRef key, int value)
{
    CFNumberRef number = CFNumberCreate(nullptr, kCFNumberIntType, &value);
    const OSStatus status = setProperty(key, number);
    CFRelease(number);
    return status;
}''')
s=once(s,'''    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_ProfileLevel,
                         hevc ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel);''','''    m_sizeMismatchLogged = false;
    // Pictures are decoded in the order they are sent, so reordering must be off: no encoder that cannot do that is usable.
    if (setProperty(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse) != noErr) {
        close();
        if (error) *error = QStringLiteral("VideoToolbox cannot turn frame reordering off");
        return false;
    }
    // The rest tunes latency and quality: a refusal is logged by setProperty() and the encoder still works.
    setProperty(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    setProperty(kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue);
    setProperty(kVTCompressionPropertyKey_ProfileLevel, hevc ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel);''')
s=once(s,'''    if (!m_session || !image) return false;
    CFDictionaryRef options = nullptr;''','''    if (!m_session || !image) return false;
    if (CVPixelBufferGetWidth(image) != size_t(m_config.size.width()) || CVPixelBufferGetHeight(image) != size_t(m_config.size.height())) {
        if (!std::exchange(m_sizeMismatchLogged, true)) {
            qWarning() << "A picture of" << CVPixelBufferGetWidth(image) << "x" << CVPixelBufferGetHeight(image) << "does not fit the encoder's" << m_config.size;
        }
        return false;
    }
    CFDictionaryRef options = nullptr;''')
s=once(s,'const bool key = isKeyFrame(sample);\n            const QByteArray data = annexB(sample, hevc, key);','const bool key = isKeyFrameSample(sample);\n            const QByteArray data = toAnnexB(sample, hevc, key);')
s=once(s,'#include <algorithm>\n','#include <algorithm>\n#include <utility>\n')
texts[c]=s
for path,text in texts.items(): open(path,'w').write(text)
```

- [ ] **Step 4: Run** `MacVtEncoderTest` and `MacWorkerTest`. Expected: all pass (these run the hardware encoder; they carry the `gpu` label and run on the Mac only).

- [ ] **Step 5: Commit** (`fix(mac): VtEncoder reads the NAL header length, checks NotSync, property statuses and image size`).

**What stays untested:** HEVC `toAnnexB` with a real HEVC sample (the test builds an H.264 sample; the HEVC branch uses the symmetrical `CMVideoFormatDescriptionGetHEVCParameterSetAtIndex` call and is exercised by the existing 2a HEVC encode test through `encode()`); long runs and sleep/wake.

---

### Task 6: The ScreenCaptureKit stream and source

**Files:**
- Create: `server/mac/OwnerGate.h`, `autotests/MacOwnerGateTest.cpp`, `server/mac/ScreenCaptureKitStream.h`, `server/mac/ScreenCaptureKitStream.mm`, `server/mac/ScreenCaptureKitSource.h`, `server/mac/ScreenCaptureKitSource.cpp`
- Modify: `CMakeLists.txt` (top level: enable OBJCXX and its C++ standard), `server/mac/CMakeLists.txt`, `server/mac/workermain.cpp`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 2 (`ScreenStream`, `makeGeometry`, `CaptureSupervisor`), Task 4 (`workermain` `--source`).
- Produces: `OwnerGate` (header-only: `post(work)` from any thread, `detach()`), `std::unique_ptr<ScreenStream> makeScreenCaptureKitStream()`, `class ScreenCaptureKitSource : public QObject, public FrameSource`. The ScreenCaptureKit code itself cannot be unit-tested (a test would capture the screen); its blocks never use the stream object directly (see the lifetime rule in the code) and the gate they use has `MacOwnerGateTest`. The deliverable otherwise is "compiles, links, starts under `--source testpattern` as before, and `--source capture` builds".

- [ ] **Step 1: Top-level CMake.** In the `if(APPLE)` block at line 39 of `CMakeLists.txt` add `enable_language(OBJCXX)` (it must be at the top level, not in `server/mac`); if `project()` lists languages, add `OBJCXX` there instead. Also `set(CMAKE_OBJCXX_STANDARD 20)` and `set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)`: OBJCXX does not inherit `CMAKE_CXX_STANDARD`, and `FrameSource.h` uses a defaulted `operator==` (C++20).

- [ ] **Step 1a: `OwnerGate` and its test** (the one part of this task that can be tested without the screen). `server/mac/OwnerGate.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>

#include <functional>
#include <utility>

namespace KRdp
{
/**
 * How a foreign thread (ScreenCaptureKit's queues) hands work to an object on the main thread without ever touching the
 * object after it is torn down. Shared by the object and every block that may outlive it (std::shared_ptr). post() takes the
 * mutex, so detach() cannot return while a post is in flight; after detach() nothing is posted any more. Work posted before the
 * detach runs on the owner's thread while the owner lives, and Qt drops it when the owner is destroyed first.
 */
class OwnerGate
{
public:
    explicit OwnerGate(QObject *owner)
        : m_owner(owner)
    {
    }
    /** From any thread. False (and nothing posted) once detached. */
    bool post(std::function<void()> work)
    {
        QMutexLocker lock(&m_mutex);
        if (!m_owner) return false;
        QMetaObject::invokeMethod(m_owner, std::move(work), Qt::QueuedConnection);
        return true;
    }
    /** Owner's thread, owner still alive, before it is destroyed. */
    void detach()
    {
        QMutexLocker lock(&m_mutex);
        m_owner = nullptr;
    }

private:
    QMutex m_mutex;
    QObject *m_owner;
};
}
```

`autotests/MacOwnerGateTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>
#include <QThread>

#include <atomic>
#include <memory>
#include <thread>

#include "OwnerGate.h"

using namespace KRdp;

class MacOwnerGateTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void workPostedFromAnotherThreadRunsLaterOnTheOwnersThread()
    {
        QObject owner;
        OwnerGate gate(&owner);
        std::atomic<bool> ran{false};
        QThread *where = nullptr;
        std::thread([&] { gate.post([&] { where = QThread::currentThread(); ran = true; }); }).join();
        QVERIFY(!ran); // queued: nothing ran in the posting thread
        QTRY_VERIFY(ran);
        QCOMPARE(where, QThread::currentThread());
    }

    void nothingIsPostedAfterDetach()
    {
        QObject owner;
        OwnerGate gate(&owner);
        int ran = 0;
        QVERIFY(gate.post([&] { ++ran; }));
        gate.detach();
        QVERIFY(!gate.post([&] { ++ran; }));
        QTRY_COMPARE(ran, 1); // what was posted before detach() still runs while the owner lives
        QTest::qWait(30);
        QCOMPARE(ran, 1);
    }

    // The capture queue keeps delivering while the stream is torn down: once detached and destroyed, no work may run.
    void aLateThreadNeverReachesADestroyedOwner()
    {
        auto owner = std::make_unique<QObject>();
        OwnerGate gate(owner.get());
        std::atomic<bool> ownerGone{false};
        std::atomic<bool> stop{false};
        std::atomic<int> accepted{0};
        std::atomic<int> lateRuns{0};
        std::thread poster([&] {
            while (!stop) {
                if (gate.post([&] { if (ownerGone) ++lateRuns; })) ++accepted;
                std::this_thread::yield();
            }
        });
        QTRY_VERIFY(accepted > 10);
        gate.detach();
        owner.reset();
        ownerGone = true;
        QTest::qWait(50);
        stop = true;
        poster.join();
        QCOMPARE(lateRuns.load(), 0);
    }
};

QTEST_GUILESS_MAIN(MacOwnerGateTest)
#include "MacOwnerGateTest.moc"
```

Run it on the Mac (`-R MacOwnerGateTest`) once registered (step 4): 3 tests pass.

- [ ] **Step 2: Create the stream.** `server/mac/ScreenCaptureKitStream.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "ScreenStream.h"

namespace KRdp
{
/** A ScreenCaptureKit stream of the main display (the only file that talks to ScreenCaptureKit). */
std::unique_ptr<ScreenStream> makeScreenCaptureKitStream();
}
```

`server/mac/ScreenCaptureKitStream.mm`:

```objc
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "ScreenCaptureKitStream.h"

#include <QDebug>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>

#include <memory>
#include <type_traits>
#include <utility>

#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "OwnerGate.h"

/** Receives ScreenCaptureKit's samples on its own queue and forwards plain values to blocks. */
@interface FarsideStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate>
@property(nonatomic, copy) void (^onSample)(CMSampleBufferRef sample, SCFrameStatus status);
@property(nonatomic, copy) void (^onStop)(NSError *error);
@end

@implementation FarsideStreamOutput
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer ofType:(SCStreamOutputType)type
{
    if (type != SCStreamOutputTypeScreen || !self.onSample) return;
    SCFrameStatus status = SCFrameStatusIdle;
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, false);
    if (attachments && CFArrayGetCount(attachments) > 0) {
        NSDictionary *info = (__bridge NSDictionary *)CFArrayGetValueAtIndex(attachments, 0);
        NSNumber *number = info[SCStreamFrameInfoStatus];
        if (number) status = (SCFrameStatus)number.integerValue;
    }
    self.onSample(sampleBuffer, status);
}
- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error
{
    if (self.onStop) self.onStop(error);
}
@end

namespace KRdp
{
namespace
{
bool isPermissionError(NSError *error)
{
    // -3801: the user declined; a stream that fails to start while Screen Recording is off is the same thing.
    return (error.code == SCStreamErrorUserDeclined && [error.domain isEqualToString:SCStreamErrorDomain]) || !CGPreflightScreenCaptureAccess();
}

QString describe(NSError *error)
{
    return QStringLiteral("%1 (%2 %3)").arg(QString::fromNSString(error.localizedDescription), QString::fromNSString(error.domain)).arg(qlonglong(error.code));
}

/** The newest picture from the capture queue, handed to the main thread (older ones are dropped, never queued up). */
struct Mailbox {
    QMutex mutex;
    CVPixelBufferRef image = nullptr;
    bool scheduled = false;
    ~Mailbox()
    {
        if (image) CVPixelBufferRelease(image);
    }
};

/** A retained pixel buffer that releases itself wherever its last copy dies (a posted lambda that never runs still lets go). */
using Picture = std::shared_ptr<std::remove_pointer_t<CVPixelBufferRef>>;
Picture retained(CVPixelBufferRef image)
{
    if (!image) return {};
    CVPixelBufferRetain(image);
    return Picture(image, [](CVPixelBufferRef buffer) { CVPixelBufferRelease(buffer); });
}

/**
 * Lifetime rule: the blocks below run on ScreenCaptureKit's threads, possibly after this object is gone, so a block never
 * dereferences `this`. A block holds only the OwnerGate, the shared `alive` flag, the mailbox and copies of plain values, all of
 * which outlive the stream, and reaches the stream only through gate->post(), which refuses once stop() detached the gate.
 * `this` is copied into the posted lambda but used only when that lambda runs on the main thread, and Qt drops a lambda that
 * was posted to an object destroyed before it ran.
 *
 * Teardown order (stop(), also from the destructor): 1. detach the gate, so no block can reach the object any more; 2. stop the
 * ScreenCaptureKit stream; 3. keep the stream, the delegate and the queue alive until the stop completed and the serial queue
 * ran every block it had already accepted; only then do they go (ARC).
 */
class SckStream final : public QObject, public ScreenStream
{
public:
    SckStream()
        : m_gate(std::make_shared<OwnerGate>(this))
    {
    }
    ~SckStream() override { stop(); }

    void start(int frameRate, Events events) override
    {
        m_events = std::move(events);
        m_alive = std::make_shared<bool>(true);
        const auto alive = m_alive;
        const auto gate = m_gate;
        [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent *content, NSError *error) {
            gate->post([this, alive, frameRate, content, error] {
                if (!*alive) return;
                if (!content || content.displays.count == 0) {
                    const bool denied = error && isPermissionError(error);
                    fail(error ? describe(error) : QStringLiteral("no display is available (is it asleep?)"), denied);
                    return;
                }
                open(content, frameRate);
            });
        }];
    }

    void stop() override
    {
        m_gate->detach(); // 1
        if (m_alive) *m_alive = false;
        if (m_stream) {
            SCStream *stream = m_stream;
            FarsideStreamOutput *output = m_output;
            dispatch_queue_t queue = m_queue;
            [stream stopCaptureWithCompletionHandler:^(NSError *) { // 2
                // 3: this block runs after every block the serial queue had accepted; only then are the three released.
                dispatch_async(queue, ^{
                    (void)stream;
                    (void)output;
                });
            }];
        }
        m_stream = nil;
        m_output = nil;
        m_queue = nil;
    }

    void snapshot(Snapshot done) override
    {
        if (!m_filter || !m_configuration) {
            done(nullptr, {});
            return;
        }
        const auto alive = m_alive;
        const auto gate = m_gate;
        const FrameSource::Geometry geometry = m_geometry;
        [SCScreenshotManager captureSampleBufferWithFilter:m_filter configuration:m_configuration completionHandler:^(CMSampleBufferRef sample, NSError *error) {
            const Picture image = retained(sample ? CMSampleBufferGetImageBuffer(sample) : nullptr);
            gate->post([alive, image, geometry, done, error] {
                if (!*alive) return;
                if (!image && error) qInfo().noquote() << "Screen snapshot failed:" << describe(error);
                done(image.get(), geometry);
            });
        }];
    }

private:
    void fail(const QString &reason, bool permissionDenied)
    {
        if (m_events.stopped) m_events.stopped(reason, permissionDenied);
    }

    void open(SCShareableContent *content, int frameRate)
    {
        const CGDirectDisplayID displayId = CGMainDisplayID();
        SCDisplay *display = content.displays.firstObject;
        for (SCDisplay *candidate in content.displays) {
            if (candidate.displayID == displayId) display = candidate;
        }
        CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display.displayID);
        const QSize pixels = mode ? QSize(int(CGDisplayModeGetPixelWidth(mode)), int(CGDisplayModeGetPixelHeight(mode))) : QSize(int(display.width), int(display.height));
        if (mode) CGDisplayModeRelease(mode);
        const CGRect bounds = CGDisplayBounds(display.displayID);
        m_geometry = makeGeometry(QRect(int(bounds.origin.x), int(bounds.origin.y), int(bounds.size.width), int(bounds.size.height)), pixels, display.displayID);

        SCStreamConfiguration *configuration = [SCStreamConfiguration new];
        configuration.width = size_t(m_geometry.pixels.width());
        configuration.height = size_t(m_geometry.pixels.height());
        configuration.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        configuration.minimumFrameInterval = CMTimeMake(1, qBound(1, frameRate, 60));
        configuration.queueDepth = 5;
        configuration.showsCursor = YES; // the Mac's pointer is part of the picture (plan 2b decision: cursor)
        m_configuration = configuration;
        m_filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];

        auto mailbox = std::make_shared<Mailbox>();
        const auto alive = m_alive;
        const auto gate = m_gate;
        const FrameSource::Geometry geometry = m_geometry;
        FarsideStreamOutput *output = [FarsideStreamOutput new];
        output.onSample = ^(CMSampleBufferRef sample, SCFrameStatus status) {
            // Any sample shows that the stream is alive (a static screen sends none after the first: snapshots cover that).
            CVPixelBufferRef image = status == SCFrameStatusComplete ? CMSampleBufferGetImageBuffer(sample) : nullptr;
            bool schedule = false;
            {
                QMutexLocker lock(&mailbox->mutex);
                if (image) {
                    CVPixelBufferRetain(image);
                    if (mailbox->image) CVPixelBufferRelease(mailbox->image);
                    mailbox->image = image;
                }
                schedule = !std::exchange(mailbox->scheduled, true);
            }
            if (!schedule) return;
            gate->post([this, alive, mailbox, geometry] {
                CVPixelBufferRef newest = nullptr;
                {
                    QMutexLocker lock(&mailbox->mutex);
                    mailbox->scheduled = false;
                    newest = std::exchange(mailbox->image, nullptr);
                }
                if (*alive) {
                    if (m_events.alive) m_events.alive();
                    if (newest && m_events.frame) m_events.frame(newest, geometry);
                }
                if (newest) CVPixelBufferRelease(newest);
            });
        };
        output.onStop = ^(NSError *error) {
            gate->post([this, alive, reason = describe(error), denied = isPermissionError(error)] {
                if (*alive) fail(reason, denied);
            });
        };
        m_output = output;

        SCStream *stream = [[SCStream alloc] initWithFilter:m_filter configuration:m_configuration delegate:output];
        NSError *error = nil;
        m_queue = dispatch_queue_create("io.github.westers.farside.capture", DISPATCH_QUEUE_SERIAL);
        if (![stream addStreamOutput:output type:SCStreamOutputTypeScreen sampleHandlerQueue:m_queue error:&error]) {
            fail(describe(error), isPermissionError(error));
            return;
        }
        m_stream = stream;
        [stream startCaptureWithCompletionHandler:^(NSError *startError) {
            if (!startError) return;
            gate->post([this, alive, reason = describe(startError), denied = isPermissionError(startError)] {
                if (*alive) fail(reason, denied);
            });
        }];
    }

    Events m_events;
    std::shared_ptr<bool> m_alive;
    std::shared_ptr<OwnerGate> m_gate;
    FrameSource::Geometry m_geometry;
    SCStream *m_stream = nil;
    FarsideStreamOutput *m_output = nil;
    dispatch_queue_t m_queue = nil;
    SCContentFilter *m_filter = nil;
    SCStreamConfiguration *m_configuration = nil;
};
}

std::unique_ptr<ScreenStream> makeScreenCaptureKitStream()
{
    return std::make_unique<SckStream>();
}
}
```

- [ ] **Step 3: Create the source.** `server/mac/ScreenCaptureKitSource.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QObject>

#include <memory>

#include "CaptureSupervisor.h"
#include "FrameSource.h"

namespace KRdp
{
/** The Mac's main display through ScreenCaptureKit, kept running by a CaptureSupervisor. */
class ScreenCaptureKitSource : public QObject, public FrameSource
{
    Q_OBJECT
public:
    explicit ScreenCaptureKitSource(QObject *parent = nullptr);
    ~ScreenCaptureKitSource() override;
    void start(int frameRate, Frame frame, Failed failed) override;
    void stop() override;
    void resend() override;

private:
    CaptureSupervisor m_supervisor;
};
}
```

`server/mac/ScreenCaptureKitSource.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "ScreenCaptureKitSource.h"

#include <ApplicationServices/ApplicationServices.h>

#include "ScreenCaptureKitStream.h"

namespace KRdp
{
namespace
{
/** CoreGraphics calls this on the main thread's run loop, once before and once after every display change. */
void displayReconfigured(CGDirectDisplayID, CGDisplayChangeSummaryFlags flags, void *userInfo)
{
    if (flags & kCGDisplayBeginConfigurationFlag) return; // wait for the end of the change
    auto *supervisor = static_cast<CaptureSupervisor *>(userInfo);
    QMetaObject::invokeMethod(supervisor, &CaptureSupervisor::displayChanged, Qt::QueuedConnection);
}
}

ScreenCaptureKitSource::ScreenCaptureKitSource(QObject *parent)
    : QObject(parent)
    , m_supervisor([] { return makeScreenCaptureKitStream(); })
{
    CGDisplayRegisterReconfigurationCallback(displayReconfigured, &m_supervisor);
}

ScreenCaptureKitSource::~ScreenCaptureKitSource()
{
    CGDisplayRemoveReconfigurationCallback(displayReconfigured, &m_supervisor);
}

void ScreenCaptureKitSource::start(int frameRate, Frame frame, Failed failed)
{
    m_supervisor.start(frameRate, std::move(frame), std::move(failed));
}

void ScreenCaptureKitSource::stop()
{
    m_supervisor.stop();
}

void ScreenCaptureKitSource::resend()
{
    m_supervisor.resend();
}
}
```

- [ ] **Step 4: CMake.** In `server/mac/CMakeLists.txt`:

```cmake
add_library(KRdpMacCapture STATIC ScreenCaptureKitStream.mm ScreenCaptureKitSource.cpp)
target_include_directories(KRdpMacCapture PUBLIC ${CMAKE_SOURCE_DIR}/server ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/src)
set_source_files_properties(ScreenCaptureKitStream.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(KRdpMacCapture PUBLIC KRdpMacWorker Qt6::Core Qt6::Gui
    "-framework ScreenCaptureKit" "-framework CoreGraphics" "-framework CoreMedia" "-framework CoreVideo" "-framework Foundation" "-framework ApplicationServices")
target_link_libraries(farside-worker PRIVATE KRdpMacCapture)
```
`OwnerGate.h` is header-only (no CMake line). Register its test in `autotests/MacTests.cmake`: `krdp_mac_test(MacOwnerGateTest LINK KRdpMacWorker)`, and add `MacOwnerGateTest` to the `unit` list of `autotests/TestLabels.cmake`.

The project's real flags include `-DQT_NO_KEYWORDS` and `-fno-exceptions`; the `.mm` file uses neither Qt keywords nor C++ exceptions (all files were syntax-checked with those flags). `ScreenCaptureKitStream.mm` must not include Qt headers that use `signals`/`slots`.

- [ ] **Step 5: workermain.** Add `#include "ScreenCaptureKitSource.h"` and choose the source: `capture` (default) -> `std::make_unique<KRdp::ScreenCaptureKitSource>()`, `testpattern` -> `TestPatternSource` as before. The default of `capture` makes a worker started without options real, which is what gate A needs; the unit tests never start `workermain`.

- [ ] **Step 6: Build and run all Mac tests.** Expected: builds and links (frameworks present), all tests pass including `MacOwnerGateTest` (none of them starts the screen capture). Then `build/bin/farside-worker.app/Contents/MacOS/farside-worker --help` lists `--source` and `--request-permissions`. Do not run it in capture mode or with `--request-permissions`: that would capture the screen or raise prompts (**Steve**, gate A).

- [ ] **Step 7: Commit** (`feat(mac): ScreenCaptureKit stream and source`).

**Risks that only gate A can settle (also in "Gaps and risks"):** whether `Idle` samples arrive for a static screen (D10; settled by gate A: they do not, snapshots prove liveness); whether capturing under the lock screen works from a LaunchAgent with the signed build; `SCStreamConfiguration` pixel size on a Retina display (native pixels are used, `makeGeometry` evens them); whether `CGPreflightScreenCaptureAccess` from a LaunchAgent gives the same answer as ScreenCaptureKit; whether ScreenCaptureKit delivers buffers of exactly the even-ized `configuration.width/height` (Task 5's `encode()` refuses any other size, so native odd-sized buffers would show as repeated "does not fit the encoder" lines and a worker that ends: look there first if G4 shows nothing).

---

### Task 7: Three small Console fixes (shared code)

**Files:**
- Modify: `server/ConsoleHostController.cpp`, `autotests/ConsoleHostControllerTest.cpp` (it holds the console-resize and device-control coverage; test (a), the log line, can sit in `autotests/ConsoleHostLifecycleTest.cpp` next to the connect tests)

**Interfaces:**
- Consumes: `m_features.topology`, `m_features.devices` (`HostFeatures`, set by `setHostFeatures`). Needs Steve's OK for D8(b),(c),(d).

- [ ] **Step 1: Failing tests** (Linux, in the test that already builds a `ConsoleHostController` with fake connections; copy its harness): (a) after a client connects and control is taken, the captured log does not contain `console control changed during resize` (use `QTest::ignoreMessage`-free capture via the harness's message handler; if it has none, install a `qInstallMessageHandler` for the test body); (b) with `HostFeatures{.topology=false}` a `console-resize` record gets an immediate `console-resize` reply with `ok=false` and error text `"this host cannot resize its screen"`, with no pending resize and no deadline running; (c) with `HostFeatures{.devices=false}` a `device-control` record gets the `DeviceControl::checkSupported` refusal ("this host cannot switch devices during a session"), and with `devices=true` Linux behaviour is unchanged. Use the exact field names of `HostFeatures` from `ConsoleHostController.h` (`grep -n "struct HostFeatures" -A12 server/ConsoleHostController.h`).

- [ ] **Step 2: Run:** the three tests fail.

- [ ] **Step 3: Implement.**
 (a) `syncControlState` (about line 2641): `if (m_pendingResize) finishResize(u"console control changed during resize"_s);`
 (b) in the `console-resize` handler (line ~1945) after `refuse` is defined: `if (!m_features.topology) { refuse(u"this host cannot resize its screen"_s); return; }`
 (c) `onControlDevice` (line ~2150): when `!m_features.devices`, pass `std::nullopt` as the capabilities to `DeviceControl::checkSupported(request, capabilities)`; it already takes `const std::optional<LayoutControl::DeviceCapabilities> &` (`src/DeviceControl.h`, line 79) and answers "this host cannot switch devices during a session" for `std::nullopt`, so no overload is needed. With `devices` true the capabilities are built and passed exactly as today.

- [ ] **Step 4: Run the Linux sets** and the Mac build and test. Expected: all pass; on Linux the only difference is the missing log line.

- [ ] **Step 5: Commit** (`fix(console): no resize-refusal log on every connect; resize and devices refused early on hosts without them`).

---

### Task 8: The client shows the reason (krdp-client repository)

**Files (in `/home/westers/dev/krdp-client`, a different repository and branch; needs Steve's OK, D6):**
- Modify: `src/ui/SessionModel.h` (near line 713, `m_sessionEndReason`), `src/ui/SessionModelControl.cpp` (line ~1025), `src/ui/App.cpp` (`removeSession`, ~line 1250), `src/ui/ErrorText.h`, `src/ui/ErrorText.cpp`, `autotests/ErrorTextTest.cpp`

**Interfaces:**
- Consumes: the broker's `session-end{reason, errorInfo, message}` for `unavailable`, `permission-missing`, `not-owner` (Task 3).
- Produces: `SessionModel::sessionEndMessage()`; `ErrorText::refusalError(message)`, `ErrorText::refusalFromSessionEnd(reason, message)`, `ErrorText::refusedWithReason(raw)`, `ErrorText::endedForAnotherReason(raw)`; `describe` text "`<host>` refused the connection: `<message>`" (the server's own sentence, no full stop added) with action `reconnect`.

How the client already carries a server's reason (read before editing): `describe(raw, host)` is reached from QML through `App::describeError(raw, host)` with only the session's stored error text, so a message cannot be passed to it as an argument. The existing "opened elsewhere" end solves this in `App::removeSession` (App.cpp ~1258): it **rewrites the stored error text** into a shape `ErrorText` recognises (`takenOver()`, `describe()`). Task 8 does the same for refusals. Two more facts from the client code: the not-owner refusal closes with ERRINFO 0x9 (`ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES`), which `AuthFailure` reads as `serverRejected`, after which `removeSession` replaces the text with "The host rejected the user name or password" (App.cpp ~1277 to 1290); and `AuthFailure::Facts::otherReason` (today set only for a takeover) is what keeps a named reason from being read as a wrong password.

- [ ] **Step 1: Read** `ErrorText.cpp` lines 85 to 175 (`serverEndCode`, `takenOver`, `describe`), `App::removeSession` (App.cpp ~1250 to 1330, including `Reconnect::wanted(...)`), `src/core/AuthFailure.h`, and `ErrorTextTest.cpp`.

- [ ] **Step 2: Failing tests** in `autotests/ErrorTextTest.cpp` (add `#include "core/AuthFailure.h"`; the test target already has `src` on its include path):

```cpp
    // Task 8: a host's own refusal sentence reaches the card, whatever ERRINFO closed the connection.
    void aRefusalCarriesTheServersReason()
    {
        const QString message = QStringLiteral("this computer has not given Farside permission for Screen & System Audio Recording: open System Settings > Privacy & Security and switch Farside Worker on");
        const QString raw = ErrorText::refusalFromSessionEnd(QStringLiteral("permission-missing"), message);
        QVERIFY(!raw.isEmpty());
        const auto described = ErrorText::describe(raw, QStringLiteral("mac"));
        QCOMPARE(described.text, QStringLiteral("mac refused the connection: ") + message);
        QCOMPARE(described.action, QStringLiteral("reconnect"));
        const auto again = ErrorText::describe(raw + QStringLiteral(" - reconnecting in 3 s"), QStringLiteral("mac"));
        QVERIFY(again.text.startsWith(QStringLiteral("mac refused the connection: ")));
        QVERIFY(again.text.endsWith(QStringLiteral("Reconnecting in 3 seconds…")));
        QVERIFY(ErrorText::refusedWithReason(raw));
        QVERIFY(ErrorText::refusedWithReason(raw + QStringLiteral(" - gave up reconnecting")));
        QVERIFY(ErrorText::endedForAnotherReason(raw));
    }

    void onlyRefusalReasonsWithAMessageAreCarried()
    {
        for (const QString &reason : {QStringLiteral("unavailable"), QStringLiteral("permission-missing"), QStringLiteral("not-owner")}) {
            QVERIFY(!ErrorText::refusalFromSessionEnd(reason, QStringLiteral("a sentence")).isEmpty());
            QVERIFY(ErrorText::refusalFromSessionEnd(reason, QString()).isEmpty());
        }
        QVERIFY(ErrorText::refusalFromSessionEnd(QStringLiteral("opened-elsewhere"), QStringLiteral("x")).isEmpty()); // has its own path
        QVERIFY(ErrorText::refusalFromSessionEnd(QStringLiteral("encoder-failed"), QStringLiteral("x")).isEmpty());
        // Without a message the old texts are unchanged (a Linux ERRINFO 0x7 end).
        QCOMPARE(ErrorText::describe(QStringLiteral("server ended the session: x (0x7)"), QStringLiteral("sol")).text, QStringLiteral("sol refused the connection."));
        QVERIFY(!ErrorText::refusedWithReason(QStringLiteral("server ended the session: x (0x7)")));
        QVERIFY(!ErrorText::endedForAnotherReason(QStringLiteral("connect failed: x (0x9)")));
    }

    // The not-owner refusal closes with ERRINFO 0x9, which the engine reports as an authentication rejection.
    void aNamedRefusalIsNeverAWrongPassword()
    {
        AuthFailure::Facts facts;
        facts.serverRejected = true;
        facts.endedByServer = true;
        facts.otherReason = ErrorText::endedForAnotherReason(ErrorText::refusalError(QStringLiteral("only the user who is signed in at this computer may connect")));
        QVERIFY(AuthFailure::classify(facts) == AuthFailure::Verdict::None);
        facts.otherReason = ErrorText::endedForAnotherReason(QStringLiteral("connect failed: x (0x9)"));
        QVERIFY(AuthFailure::classify(facts) == AuthFailure::Verdict::Rejected); // a real wrong password still is one
    }
```

- [ ] **Step 3: Implement.**
 1. `SessionModel.h`: `QString sessionEndMessage() const { return m_sessionEndMessage; }` beside `sessionEndReason()`, member `QString m_sessionEndMessage;`. `SessionModelControl.cpp`, `session-end` handler: `m_sessionEndMessage = record.value(QLatin1String("message")).toString().left(300);`.
 2. `ErrorText.h/.cpp`, in the namespace: a file-local `RefusedPrefix` = `"server refused the connection: "`; `QString refusalError(const QString &message)` (prefix + message); `QString refusalFromSessionEnd(const QString &reason, const QString &message)` (returns `refusalError(message.trimmed())` when `reason` is `unavailable`, `permission-missing` or `not-owner` and the trimmed message is not empty, else an empty string); `bool refusedWithReason(const QString &raw)` (`stripReconnectSuffix(raw).startsWith(RefusedPrefix)`); `bool endedForAnotherReason(const QString &raw)` (`takenOver(raw) || refusedWithReason(raw)`). In `describe()`, make the first branch of the sentence chain `if (core.startsWith(RefusedPrefix)) { sentence = i18nc("%1 a PC's host name, %2 the reason the host gave in its own words", "%1 refused the connection: %2", host, core.mid(RefusedPrefix.size())); out.action = QStringLiteral("reconnect"); } else if (serverCode == ErrInfoOtherConnection) {` (the existing first `if` becomes `else if`).
 3. `App::removeSession`: after the opened-elsewhere block add `else if (const QString refusal = ErrorText::refusalFromSessionEnd(session->sessionEndReason(), session->sessionEndMessage()); !refusal.isEmpty()) { error = refusal; }` (same comment style: the host said why before closing). Change `facts.otherReason = ErrorText::takenOver(error);` to `facts.otherReason = ErrorText::endedForAnotherReason(error);`, and add `const bool refused = ErrorText::refusedWithReason(error);` beside `takenOver`, passing `authVerdict != AuthFailure::Verdict::None || refused` where `Reconnect::wanted(...)` now gets `authVerdict != AuthFailure::Verdict::None`: a host's explicit refusal is not retried every few seconds (the card offers Reconnect; before this change a not-owner refusal counted as a rejected login and was not retried either). Steve may drop the `|| refused` if he wants retries.
 4. The card shows `text` as plain text like all error text: check with `grep -rn describeError src/qml` that the element showing it has `textFormat: Text.PlainText` (or is not rich text); if it is auto-detected, set it.

- [ ] **Step 4: Run** the client's `ErrorTextTest`, `AuthFailureTest` and the whole client unit set offscreen (`QT_QPA_PLATFORM=offscreen`); known baseline failure `VirtualSessionsDialogModelTest` is not new. Expected: all else pass.

- [ ] **Step 5: Commit in the client repository** (branch `mac-refusal-reason` off `main`; no push, no version bump; no build is installed anywhere by an agent: Steve decides the release, about 0.14.4, and any install on Hal or Buzz).

**What stays untested:** a real Mac refusal rendered in the GUI (live G7). The server side works without this task: the reason then stays in the broker log.

---

### Task 9: LaunchAgent scripts for the live test

**Files:**
- Create: `scripts/mac/farside-agent.sh`, `scripts/mac/worker.agent.plist.in`, `scripts/mac/grant.agent.plist.in`

**Interfaces:**
- Produces: `farside-agent.sh render|status|load|unload|grant` (the worker bundle comes from `FARSIDE_WORKER`, default `~/dev/farside-spike/m2/build/bin/farside-worker.app`). `render` and `status` are safe for an agent (they write only under `~/dev/farside-spike/m2/`; `status` runs `launchctl print`, which reads and loads nothing); `load`, `unload` and `grant` call `launchctl bootstrap/bootout` and are **Steve only**, run as `~/dev/farside-spike/m2/src/scripts/mac/farside-agent.sh <verb>`.

- [ ] **Step 1: Plist templates.** `scripts/mac/worker.agent.plist.in`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>io.github.westers.farside.worker.test</string>
    <key>ProgramArguments</key>
    <array>
        <string>@WORKER@/Contents/MacOS/farside-worker</string>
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

`scripts/mac/grant.agent.plist.in` is the same with `Label` `io.github.westers.farside.worker.grant`, `ProgramArguments` extended by `<string>--request-permissions</string>` (the worker asks for ONE permission per run, Screen Recording first: Task 4 step 5), `RunAtLoad` true, **`KeepAlive` false**, and log file `@LOGDIR@/grant.log`.

- [ ] **Step 2: The script.**

```bash
#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Hand-loaded LaunchAgents for testing the Mac worker. Nothing is installed in ~/Library/LaunchAgents (that is plan 3).
#   render   writes the two plists under ~/dev/farside-spike/m2/agent/        (safe for an agent)
#   status   shows what launchd knows and the tail of the logs                (safe for an agent)
#   load     STEVE: launchctl bootstrap gui/$UID worker plist
#   unload   STEVE: launchctl bootout   gui/$UID/<label>
#   grant    STEVE: one-shot permission request as the worker, ONE permission per run (Screen Recording first); run it again for the next one (the prompts name Farside Worker, not Terminal)
set -euo pipefail

BASE="$HOME/dev/farside-spike/m2"
AGENTS="$BASE/agent"
LOGS="$BASE/logs"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORKER="${FARSIDE_WORKER:-$BASE/build/bin/farside-worker.app}"
WORKER_LABEL="io.github.westers.farside.worker.test"
GRANT_LABEL="io.github.westers.farside.worker.grant"
DOMAIN="gui/$(id -u)"

render() {
    [ -d "$WORKER" ] || { echo "no worker bundle at $WORKER (set FARSIDE_WORKER)" >&2; exit 1; }
    mkdir -p "$AGENTS" "$LOGS"
    chmod 700 "$LOGS"
    for kind in worker grant; do
        label=$WORKER_LABEL; [ "$kind" = grant ] && label=$GRANT_LABEL
        sed -e "s#@WORKER@#$WORKER#g" -e "s#@LOGDIR@#$LOGS#g" "$HERE/$kind.agent.plist.in" >"$AGENTS/$label.plist"
        plutil -lint "$AGENTS/$label.plist"
    done
}

status() {
    launchctl print "$DOMAIN/$WORKER_LABEL" 2>&1 | grep -E 'state|pid|last exit code|runs' || echo "$WORKER_LABEL is not loaded"
    for log in worker grant; do
        [ -f "$LOGS/$log.log" ] && { echo "--- $log.log (last 15 lines)"; tail -n 15 "$LOGS/$log.log"; }
    done
    return 0
}

case "${1:-}" in
    render) render ;;
    status) status ;;
    load)   render; launchctl bootstrap "$DOMAIN" "$AGENTS/$WORKER_LABEL.plist" ;;
    unload) launchctl bootout "$DOMAIN/$WORKER_LABEL" ;;
    grant)  render; launchctl bootout "$DOMAIN/$GRANT_LABEL" 2>/dev/null || true
            launchctl bootstrap "$DOMAIN" "$AGENTS/$GRANT_LABEL.plist"
            echo "One permission per run. Watch System Settings > Privacy & Security; log: $LOGS/grant.log. Run grant again when its last line says to, until it says: grant: all allowed" ;;
    *) echo "usage: $0 render|status|load|unload|grant" >&2; exit 2 ;;
esac
```

- [ ] **Step 3: Check.** `bash -n scripts/mac/farside-agent.sh && chmod 755 scripts/mac/farside-agent.sh`. On the Mac (after sync), the agent runs `FARSIDE_WORKER=$HOME/dev/farside-spike/m2/build/bin/farside-worker.app scripts/mac/farside-agent.sh render` and then `plutil -lint` on both files (done by the script). Expected: `OK` twice; two files in `~/dev/farside-spike/m2/agent/`. The agent does not run `load`, `unload` or `grant`; `status` only runs `launchctl print`, which reads and loads nothing.

- [ ] **Step 4: Commit** (`feat(mac): hand-loaded LaunchAgent scripts for the live test`).

---

### Task 10: Live gate A (with Steve)

This task has no code. Steve must be at the Mac for G2, G7, G10; the rest he can run from Hal and Mac ssh. The agent prepares each step, **Steve** runs those marked **Steve** with the exact commands given (the agent never runs them; see Global Constraints), and the agent records results in `/home/westers/dev/farside/evidence/2026-12-09-macos-2b-i/live-results.md`. Pass criteria are written before the run. In this task `$FA` is `~/dev/farside-spike/m2/src/scripts/mac/farside-agent.sh`, `$B` is `~/dev/farside-spike/m2/build/bin`, the worker agent's label is `io.github.westers.farside.worker.test` and the launchd domain is `gui/$(id -u)`.

Preconditions: Tasks 1 to 9 committed and unit-green on Mac and Linux; the signed build in `~/dev/farside-spike/m2/build`; the keychain unlocked by Steve (it has no auto-lock, so it stays unlocked for the session; Task 1 step 9).

- [ ] **G1 build, sign, record the requirement (agent, read-only).** Build with the identity (Task 1 step 9). Record `codesign -d -r- $B/farside-worker.app`, `codesign -dv --verbose=4 $B/farside-console-host` and `codesign --verify --strict --verbose=2 $B/farside-worker.app $B/farside-console-host`. Pass: the worker's requirement contains `certificate leaf`, not `cdhash`; both verifications exit 0.
- [ ] **G2 Steve, permission grant: two permissions, three runs.** Screen Recording applies only to a process started after the switch, so one grant run asks for one permission and exits (D5). Steve runs `$FA grant` and watches `~/dev/farside-spike/m2/logs/grant.log`:
  1. Run 1: the log shows `Screen & System Audio Recording: missing`, `Accessibility: missing` and `grant: asked for Screen & System Audio Recording ...`. Steve switches **Farside Worker** on under Privacy & Security > Screen & System Audio Recording (macOS may offer to quit and reopen the app: allow).
  2. Run 2, `$FA grant` again: the log shows `Screen & System Audio Recording: allowed` and `grant: asked for Accessibility ...`. Steve switches Farside Worker on under Accessibility.
  3. Run 3, `$FA grant` again: the log ends with `grant: all allowed`.
  Pass: run 3's log shows both permissions `allowed` and the last line `grant: all allowed`. Then Steve: `launchctl bootout gui/$(id -u)/io.github.westers.farside.worker.grant` removes the one-shot.
- [ ] **G3 Steve, start the broker and the worker agent.** Terminal 1, the options of 2a's `LIVE-TEST.md` (`/home/westers/dev/farside/evidence/2026-12-08-macos-2a/LIVE-TEST.md`; `--address` is required): `export B=$HOME/dev/farside-spike/m2/build/bin; sudo "$B/farside-console-host" --worker "$B/farside-worker.app" --certificate /private/var/root/farside-test/server.crt --certificate-key /private/var/root/farside-test/server.key --address 192.168.48.20` (the files from 2a are still there, or the broker makes them as 2a's notes say). Terminal 2: `$FA load`. Pass: the broker log prints `Worker requirement: ... certificate leaf ...` and no ad hoc warning; `$FA status` (the agent may run it) shows the worker running.
- [ ] **G4 Steve connects from Hal** with the `mac` profile (Steve starts the Hal client himself; the Mac is a test machine, so no Hal rule applies to the server side). Pass: Steve sees the Mac's real desktop within 3 s, and moving the Mac's own mouse shows a pointer in the picture (D2). If nothing is shown, the first thing to read in `worker.log` is a "does not fit the encoder" line (Gaps and risks 10).
- [ ] **G5 static screen 60 s.** Leave the desktop untouched for 60 s. Pass: `worker.log` has no `Screen capture restarts:` line and no `Screen capture sent nothing for` line in that time; Steve sees no freeze when he then moves the pointer.
- [ ] **G6 reconnect.** Steve disconnects and reconnects. Pass: the picture is there at once without moving anything (resend).
- [ ] **G7 Steve, permission revoked.** Steve switches Screen Recording off for Farside Worker in System Settings (macOS may ask to quit the worker), then connects. Pass: the client shows "mac refused the connection: this computer has not given Farside permission for Screen & System Audio Recording ..." (needs Task 8 in the Hal client; whether such a client is built and installed on Hal is Steve's decision alone, agents install nothing; without it the broker log shows the reason and the client shows its standard text). Then he switches it on again and restarts the worker: `launchctl kickstart -k gui/$(id -u)/io.github.westers.farside.worker.test`.
- [ ] **G8 SIGTERM.** Steve: `launchctl kill SIGTERM gui/$(id -u)/io.github.westers.farside.worker.test`. Pass: the worker exits with code 0 in `worker.log`, launchd restarts it within 3 s, a connected client reconnects or is refused with a message, no key stays pressed.
- [ ] **G9 optional display change.** Steve changes the resolution once. Pass: picture resumes within 3 s at the new size with no worker restart (`worker.log` shows one `Screen capture restarts:` line).
- [ ] **G10 Steve, lock screen visible.** Steve, in a second terminal at the Mac: `caffeinate -d -t 900` (keeps the display awake, ends by itself after 15 minutes), then locks the Mac with Control-Command-Q. Pass: the client shows the lock screen. (Typing is 2b-ii.)
- [ ] **G11 rebuild keeps permissions.** Steve runs `$FA unload` first (a rebuild replaces the bundle under a running worker); the agent rebuilds the worker (touch one source) with the same identity; Steve runs `$FA load`. Pass: no new permission prompt and capture works.
- [ ] **G12 cleanup, Steve.** `$FA unload`; `launchctl bootout gui/$(id -u)/io.github.westers.farside.worker.grant` (if still loaded); Ctrl-C the broker; the signing keychain stays unlocked (no auto-lock, Steve's decision), and he may lock it by hand: `security lock-keychain ~/Library/Keychains/farside-signing.keychain-db`. The agent removes nothing it did not create; scratch folders under `~/dev/farside-spike/m2/` stay as the working tree. The agent checks `/Library/Logs/DiagnosticReports` and `~/Library/Logs/DiagnosticReports` (read-only) for new Farside crash reports and lists them.

If any pass criterion fails: stop and report with the log excerpts (no keys, no passwords); do not retry with different permissions or trust settings.

---

## What Steve can do when 2b-i is finished

- Connect from Hal to the Mac and see its real desktop with the pointer, including a static screen without freezes, and reconnect to an unchanged screen.
- Rebuild and re-sign the worker without losing macOS permissions (if G11 passes).
- Lock the Mac and see the lock screen from Hal.
- Get a clear message when a macOS permission is missing (with the Task 8 client).

## What Steve still cannot do after 2b-i

- Click or type on the Mac from Hal (input is still logging only): 2b-ii.
- Unlock the Mac from Hal: 2b-ii.
- Resize or add monitors, use clipboard or sound, wake the display, lock on disconnect: plans 3 to 5.
- Run the server as an installed service, or after reboot: plan 3 and 6.
- See the login window: stage 2.
- Very low priority (Steve, 2026-12-09): proper unlock typing on non-US keyboard layouts (needs typing real characters into the lock screen's secure field, unproven).

---

# 2b-ii (outline): real input and the unlock gate

Written in full after gate A passes, with its findings. The tasks, in order:

**Task 11, evdev to macOS key table** (`server/mac/MacKeymap.h/.cpp`, `autotests/MacKeymapTest.cpp`, built and tested on Mac with no input posted; also testable on Linux as pure data if the header has no Apple include, which keeps `-L unit` coverage on Hal). Table from `src/EvdevCodes.h` evdev codes to `kVK_*` (Carbon `Events.h` values; the spike's `keymap.h` in `evidence/2026-12-08-macos-spike/server-probe/` is the starting point, to be re-verified key by key). Modifiers: Ctrl to Control, Alt to Option, Super to Command (left and right). Tests: every evdev code the client can send is either mapped or listed in a "deliberately unmapped" set; no duplicate targets except intentional ones; the numpad and arrow cluster; a golden test for the letters and digits. Unverified until a test through the real WinPR pipeline on the Mac proves that WinPR's `nativeScanCode` equals the kernel `KEY_*` numbers (believed from the 2a seam work; first step of this task).

**Task 12, input planner** (`server/mac/InputPlanner.h/.cpp`, `autotests/MacInputPlannerTest.cpp`; pure C++, no CGEvent). Turns `ConsoleWorkerWire::Input` plus the state (buttons held, last click time/position, held keys) into a list of plain `PlannedEvent` values: key down/up with flags, mouse move / drag (type chosen by held button), button down/up with click count (`kCGMouseEventClickState`: same button within the double-click interval and distance), scroll in pixels (`angleDelta` 120 per notch; the wire's positive y is "scroll down", so the sign flip to CGEvent is decided here and covered by a test, then confirmed live), relative motion deltas, and keysym-only text (`nativeScanCode == 0`: the X keysym via `Platform::keysymForCharacter`, to a Unicode string). Tests with a fake clock.

**Task 13, the CGEvent sink** (`server/mac/CGEventInputSink.h/.mm`; the only file calling `CGEventCreate*`, `CGEventPost`, `CGEventKeyboardSetUnicodeString`). `releaseAll()` uses `PressedInputTracker` (`src/PressedInputTracker.h`) so a disconnect, SIGTERM (`requestStop`) and any worker exit release every held key and button; posted with `kCGHIDEventTap`. Unit test: the planner's output is turned into events by a thin function that takes an injectable "post" callback; the test passes a recorder, never the real `CGEventPost`.

**Task 14, unlock safety** (`server/mac/KeyboardLayout.h/.mm`, wired in `MacWorker::inject`). Reads the current input source (TIS) and `CGSSessionScreenIsLocked`/`IsSecureEventInputEnabled`. While locked with a non-U.S./ABC layout: key events and non-US keysym text are refused with one log line each time (no key, no character in the log). A test with a fake layout provider and a captured log asserts both the refusal and that nothing secret appears in the log (D4). Dead keys unsupported.

**Task 15, live gate B (Steve at the Mac or Hal):** G13 type into TextEdit from Hal (letters, shifted symbols, Cmd shortcuts); G14 mouse: move, click, double-click, drag, right-click; G15 scroll direction (decides the sign flip); G16 disconnect with a key held, no stuck key; G17 lock, then type the real password and Return from Hal and see `locked` go 1 to 0 (the 2a spike did this; this proves it through the real worker); G18 wrong password path, nothing is logged. The password is typed by Steve on the client; no agent sees it.

---

## Spec coverage

| Spec / ledger item | Where |
|---|---|
| 2a outline 1: ScreenCaptureKit source with restart, watchdog, initial frame, re-encode on keyframe | Tasks 2, 4, 6 |
| 2a outline 2: evdev to virtual-key table | 2b-ii Task 11 |
| 2a outline 3: CGEvent sink (modifiers, drag, click count, scroll, relative, release all, keysym text) | 2b-ii Tasks 12, 13 |
| 2a outline 4: cursor | Task 4 (Hidden record) + Task 6 (`showsCursor`), D2 |
| 2a outline 5: permissions with a reason | Tasks 3, 4, 8 |
| 2a outline 6: hand-loaded LaunchAgent | Task 9, D3 |
| 2a outline 7: live gate | Task 10 (A), Task 15 (B) |
| Signing certificate | Task 1, D1, D11, D12 |
| `globalPoint` clamp, non-finite rejected, keys without geometry | Task 4 |
| SIGTERM calls `finish()` | Task 4 (`requestStop`, `workermain`) |
| Capture stall detection | Tasks 2, 6, D10 |
| SCK initial frame so Ready is sent | Tasks 2 (snapshot), 6 |
| Refusal REASON reaches the client | Tasks 3, 8, D6 |
| VtEncoder hardening (NAL header, NotSync, property statuses, image size) | Task 5 |
| `MacWorker::setEncoder` guard | Task 4 |
| NoPlayback/NoMicrophone reason; unadvertised Playback not accepted | Task 7 (c) |
| "Console resize refused" log on every connect | cause found; fix Task 7 (a), D8(b) |
| Resize, virtual displays, multi-monitor, clipboard, sound, display wake, lock on disconnect, installed services, installer, login window | out of scope (plans 3 to 6, stage 2) |
| Spec 4.1 owner-only refusal with a reason | unchanged from 2a; Task 3 makes the reason visible |

## Gaps and risks (cannot be settled without the real Mac or Steve)

1. A self-signed certificate might need to be trusted for `codesign` or for TCC to accept it; the leaf-hash requirement might not validate without trust. Gate G1/G2 settles it; the fallback is a Steve-only trust command.
2. `disable-library-validation` probably cannot go (E3); the root-owned bundle of plan 6 is the compensation.
3. ScreenCaptureKit does not deliver `Idle` samples for a static screen (gate A confirmed; D10's snapshot fallback is what the code does).
4. `CGPreflightScreenCaptureAccess` and `CGPreflightPostEventAccess` behaviour from a LaunchAgent, and whether "Accessibility" is what posting events really needs on macOS 27, is unverified.
5. macOS re-asks for Screen Recording about monthly: an unattended Mac refuses connections with the permission message until someone clicks Allow.
6. WinPR's `nativeScanCode` numbering and CGEvent scroll sign are unverified (2b-ii).
7. Task 8 is a client release; Task 3 and Task 7 change Linux log lines or timing (250 ms close delay, one extra `session-end` record): both need Steve's OK before starting (D8).
8. Whether a worker that exits when a permission is missing, restarted by launchd every second, floods the log; `ThrottleInterval 1` plus the one-line message makes about one line per second: acceptable for a test, plan 3 must use a longer throttle.
9. The `Idle`/stall timing constants (5 s, 1 s initial snapshot) are guesses until gate A.
10. Whether ScreenCaptureKit delivers buffers of exactly the even-ized size that was configured (`makeGeometry`). `VtEncoder::encode()` refuses any other size, so native odd-sized buffers would show as repeated "does not fit the encoder" lines and a worker that ends. Read `worker.log` for that first if G4 shows nothing.
11. Keychain unlock is per login session: signing from the agent's ssh session may need Steve to unlock from that session or to run the signed build himself (Task 1 step 9).
12. The broker is signed without the hardened runtime (it loads Homebrew Qt, and `disable-library-validation` is justified for the worker only); experiment E4 records what the runtime would do. If Steve wants the broker hardened, D1 must say so and the root-process loading risk (spec 5) must be re-judged.
13. A refusal that carries a message is no longer retried automatically by the client (Task 8): retrying every few seconds cannot change a host's decision, and the card offers Reconnect. Steve may reverse that.

