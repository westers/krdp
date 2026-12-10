# Farside macOS Server, Plan 2b-ii: Real Input and the Unlock Gate

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (the method Steve chose). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Steve at the Hal client can move the pointer, click, drag, scroll and type on the Mac mini's real desktop, and can type the real password at the lock screen to unlock it; nothing stays pressed when a connection ends in any way.

**Architecture:** Plan 2a/2b-i left an `InputSink` seam in the Mac worker (`MacWorker::inject` maps the client's picture pixels to global points, then calls `InputSink::inject(input, point)` and `releaseAll()`). 2b-ii fills it in three layers, each testable without posting a single event: (1) a keymap (evdev to macOS virtual key code, plain data); (2) an `InputPlanner` (plain C++, injected clock and context) that turns one wire `Input` into a list of `PlannedEvent` values and owns every piece of state (held keys and buttons, modifier flags, click count, scroll remainder, the lock-screen policy); (3) a `PlannedInputSink` (the `InputSink`) that coalesces motion, logs refusals without leaking keys, and hands events to an `EventPoster`. The real `EventPoster` is one ObjC++ file (`CGEventPoster.mm`) and the real lock/layout reader is another (`MacInputEnvironment.mm`); everything else also builds and runs on Hal.

**Tech Stack:** C++20, Qt 6.12 (Core, Gui, Test), ObjC++ with ARC for CoreGraphics/Carbon (CGEvent, TIS), WinPR (test only), CMake/Ninja, Bash. No new dependency.

**Spec:** `docs/superpowers/specs/2026-12-08-farside-macos-server-design.md` (section 4.5 Input, section 6 step 2 "unlock with the real password", section 7 risks). Plan 2b: `docs/superpowers/plans/2026-12-09-farside-macos-2b-screen-and-input.md` (its outline of Tasks 11 to 15 is the scope; its Global Constraints, decisions D1 to D12 and "Gaps and risks" still hold). Live results of 2b-i, which shaped this plan: `/home/westers/dev/farside/evidence/2026-12-09-macos-2b-i/live-results.md` (real ScreenCaptureKit differs from the assumptions the plan made: so every behaviour below that depends on macOS has a fake-driven test AND a live step, and the live step is where the answer is recorded). Spike code to read, never to copy blindly: `/home/westers/dev/farside/evidence/2026-12-08-macos-spike/server-probe/` (`unlock.m`, `type.m`, `input.m`, `keymap.h`; it typed into the real lock screen from a per-user LaunchAgent with a U.S. layout and unlocked the Mac, 2026-12-08).

## Global Constraints

(Copied from plans 2a and 2b, unchanged except where marked "2b-ii".)

- Linux behaviour does not change (log lines, user-visible strings, timing). This plan changes no shared server code at all (`server/*.cpp`, `src/*`); it adds files under `server/mac/`, edits `server/mac/` files, and registers tests. The Linux sets must still pass because three new pure tests are also built on Linux (Tasks 11, 12, 14).
- `server/consoleworker.cpp` gets no `#ifdef`s (spec 3.1). The Mac worker is separate code in `server/mac/`.
- `InputHandler` emits evdev codes; platforms translate from them. (Verified on Hal for this plan: WinPR's `GetKeycodeFromVirtualKeyCode(..., WINPR_KEYCODE_TYPE_EVDEV)` returns kernel `KEY_*` numbers, for example scancode 0x1E gives 30 and extended 0x5B gives 125; Task 11 pins this with a test.)
- Broker and worker ship together. The wire stays `ConsoleWorkerWire::ProtocolVersion` 24 in this plan. This plan needs no wire change; if a task finds it must change a record, stop and report.
- The Console port on macOS is **3391**. Never 3389.
- Sign-in is PAM; TLS only; NLA off; `ExtSecurity=false` (spec 4.1). Do not change it.
- Only the user whose desktop is on the console may connect. Anyone else, or nobody signed in, gets a refusal with a reason, never a black screen (spec 4.1). Input is accepted only from the controlling client (`MacWorker::handle` checks `m_control.active`; do not weaken that).
- Unsupported features are not advertised (spec 4.7). The Mac advertises no relative pointer, so relative pointer input is dropped here (Ruling R3).
- Passwords, key codes and typed text are never logged. **2b-ii:** a test in Task 14 and one in Task 17 pin this for the whole input path (the log lines are fixed phrases plus counts and the words `on`/`off`).
- The branch `macos-server` is not released, pushed or merged without Steve's OK. `pkg-kwin-6.6.7` (`da2280b2`) is not in this branch; merge it before any packaging.
- Hal (this workstation): build and `ctest -L unit` / `-L loopback` only, with `TMPDIR=/tmp/m1`. Never the daemon, gpu or full sets. Never touch `~/dev/krdp/build`, `~/dev/krdp/.deps`, installed services or `~/.config`. Hal's own display, keyboard and mouse are never driven by anything in this plan.
- Full suite on Sol only (`ssh -o BatchMode=yes sol`). Never touch Sol's apt packages or holds.
- Mac (`westers@192.168.48.20`): no agent uses sudo, starts GUI apps, loads launchd jobs, captures the screen, posts input events, changes permissions, trust or keychains. Work only under `~/dev/farside-spike/`. Steps that need any of those are marked **Steve**. Unit tests never capture the screen or post input: they use fakes. (`Permissions::system().check()` only reads state and never prompts.)
- Every new test is added to `autotests/TestLabels.cmake`: tests that need no hardware (including the Mac ones that only read state or use fakes) in the `unit` list, tests that need the hardware encoder (like `MacWorkerTest`) in the `gpu` list.
- Every commit message ends with:

```
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM
```

- The signing identity's private key never leaves the Mac, is never in a repository, an argument list, a log or this plan. Passwords for keychains are typed by Steve at a prompt, never passed on a command line. The identity is named **Farside Local Signing** (SHA-1 `38B1F743D69EBB7E6FBC273018C4F75973C75E0B`, keychain `~/Library/Keychains/farside-signing.keychain-db`, no auto-lock).
- Nothing logs key codes, characters typed, or clipboard text.
- The hand-loaded LaunchAgent for testing lives in `~/dev/farside-spike/m2/agent/`, not in `~/Library/LaunchAgents`. An installed service is plan 3.
- **Build helper exception (Steve, 2026-12-09, "can you automate the builds from now on"):** while Steve runs `~/farside-build-helper.sh` in his Terminal, agents may request exactly the allow-listed actions `build|test|g1|reload|status` via `scripts/mac/farside-build-request.sh`. Agents still never type or see the keychain password, never run sudo, change trust settings, or run `launchctl`/`codesign`/`unlock-keychain` themselves. The helper bridges the gap that an ssh session cannot use the GUI-unlocked keychain (see its TRUST MODEL header). The helper's `build` action re-runs `cmake` with the identity, so new source files in a synced tree are picked up; sync first, then request. `reload` unloads the worker agent, builds and loads it again (the worker bundle is never replaced under a running worker); it needs the helper, not Steve's hands.
- **Steve-only steps.** A step marked **Steve** is run by Steve himself with the exact command given in the step. An agent never runs it and never substitutes another command. This covers everything that uses `sudo`; changes a trust setting or a keychain; unlocks a keychain; loads, unloads, kicks or kills a launchd job (`launchctl bootstrap|bootout|kickstart|kill`) other than through the helper's `reload`; starts the broker, or the worker in capture mode; answers a macOS permission prompt; captures the screen; posts input; locks the Mac; or installs a client build on any host. An agent may read state (`launchctl print`, `codesign -d`, `codesign --verify`, `security find-identity`, `plutil -lint`, `ioreg`) and may render files under `~/dev/farside-spike/m2/`. When the next step is a Steve step, the agent stops, names it, and waits.
- **Edits to existing files use the edit tool with an anchor that occurs exactly once** (every anchor in this plan was checked with `grep -c` against the tree at `7a2479dd`; if an anchor no longer matches exactly once, read the file and make the equivalent edit by hand, never guess). There are no patch scripts in this plan.
- No background task, helper process or watcher is left running by any task (Definition of Done of every task includes it).

## Common commands

**Linux (Hal)**, "the Linux sets" (identical to 2a and 2b):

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

Expected: every test passes (a skip is acceptable only where it also skips on `master`) and the boundary check prints `platform boundary: clean`. At the start of 2b-ii the unit set was 169/169 and the loopback set 15/15 (2b-i ledger); each task below says how many unit tests it adds on Linux. Test counts in the Definitions of Done are test functions (slots); QtTest's `Totals:` line also counts its own `initTestCase` and `cleanupTestCase`, so it reads 2 more. To run one test: `... ctest --test-dir $W/build -R '^MacKeymapTest$' --output-on-failure` with the same environment variables.

**Mac**, "sync, build and test on the Mac" (identical to 2a and 2b). If key authentication needs the agent: `export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX`.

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

To run one Mac test, append `-R '^MacKeymapTest$'` to the `ctest` line. The short `TMPDIR` matters (104-byte socket paths). The cache in `m2/build` keeps the signing identity the helper set (`FARSIDE_CODESIGN_IDENTITY`, `FARSIDE_CODESIGN_KEYCHAIN`); the agent's configure line above passes neither and must not. When the helper is running, prefer **the helper for the signed build and the Mac suite**: sync with the `rsync` line above (and nothing else from the block), then:

```bash
export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX
$W/scripts/mac/farside-build-request.sh build   # signed build of the synced tree
$W/scripts/mac/farside-build-request.sh test    # Mac ctest, signed, TMPDIR=<m2>/tmp
```

(exit status 3 and "build helper is not running" means Steve has not started it: fall back to the unsigned block above, which is enough for every unit test; only live steps need the signed build.) At the start of 2b-ii the Mac suite was 46/46.

## What was and was not verified while writing this plan

Verified on Hal (a probe program using the installed WinPR 3.33.1, compiled and run in a scratch folder, removed afterwards): the exact evdev numbers WinPR produces for the RDP scancodes this plan's key table assumes (30 for 0x1E, 29/97 for left/right Ctrl, 125/126 for left/right Win, 105 for the extended Left arrow, 75 for keypad 4, 59 for F1, 83 for keypad dot, 139 for Menu, 0 for the Yen key), and the complete set of nonzero evdev codes WinPR can produce for scancodes 1 to 0x7F with and without the extended bit (the table and the deliberately-unmapped list in Task 11 together cover exactly that set). Verified by `grep -c` against the tree at `7a2479dd`: every anchor for an edit of an existing file.

Verified by a pre-flight review (2026-12-10): the pure code and tests of Tasks 11 to 14 (`MacKeymap`, `InputPlanner`, `PlannedInputSink` with their three test files, as written in this plan after the review fixes) were extracted into a scratch folder, compiled with Qt 6.10 and WinPR on Hal and run: `MacKeymapTest` 12/12, `MacInputPlannerTest` 34/34, `MacPlannedInputSinkTest` 15/15 (QtTest totals, including its two housekeeping slots); the key numbers of `MacKeyCodes.def` additions and the NX_KEYTYPE values were read from the SDK headers on the Mac (`Events.h`, `ev_keymap.h`); the scratch folder was removed. NOT verified (the ObjC++ was not compiled, nothing was linked on the Mac, no CMake edit was run): every line of ObjC++ (`CGEventPoster.mm`, `MacInputEnvironment.mm`), `MacWorker` edits and Task 15 to 17 code, every test's pass or fail, and every "Expected:" below, which is a prediction until its step runs. The macOS virtual key numbers in `MacKeyCodes.def` are written from the Carbon `kVK_*` list; `MacKeyCodesSdkTest` (Task 11) compares every one of them with the SDK header, so a transcription error is found on the Mac, not in a live test. The CoreGraphics and Carbon calls (`CGEventCreateKeyboardEvent`, `CGEventCreateMouseEvent`, `CGEventCreateScrollWheelEvent2`, `CGEventKeyboardSetUnicodeString`, `CGEventSetIntegerValueField` with `kCGMouseEventClickState`/`kCGMouseEventButtonNumber`/`kCGMouseEventDeltaX`/`kCGKeyboardEventAutorepeat`, `CGSessionCopyCurrentDictionary`, `TISCopyCurrentKeyboardLayoutInputSource`, `IsSecureEventInputEnabled`) are the ones the 2b plan verified in the SDK headers or that the working spike used; their live behaviour (scroll sign and speed, Caps Lock, typing into the lock screen from the worker, F-keys) is exactly what gate B measures. Risks are listed per task and again in "Gaps and risks".

## Review Focus

1. **A held key or button must never survive the end of a connection.** Disconnect, the broker's Stop, SIGTERM (`requestStop`), loss of control, and a plain destructor all release everything, buttons first, newest key first, with modifier flags shrinking correctly. A stuck Command on the console Mac is the worst failure of this plan. (Task 12 `releaseAllReleasesKeysNewestFirstWithShrinkingFlags`, Task 13 `releaseAllReleasesButtonsBeforeKeys`, Task 14 `destroyingTheSinkReleasesEverything`, Task 17 `disconnectStopSigtermAndControlLossReleaseWhatIsHeld`; live B8, B9.)
2. **A click is never delivered before the move that precedes it.** Motion is coalesced for speed; if coalescing reorders a move behind the click that follows it, every click lands in the wrong place. (Task 14 `aClickIsNeverAheadOfItsMove`, `aBurstOfMovesIsOneEvent`; live B2.)
3. **At the lock screen on a non-U.S. layout nothing is typed, and a key already held is still released.** The password must never be typed on the wrong layout, and a refusal must not leave a modifier down. (Task 12 `lockedScreenOnANonUsLayoutRefusesPressesButNotReleases`, Task 14 `refusalsAreLoggedOnceInAWhileWithoutTheKey`; live B12.)
4. **Garbage in never reaches the Mac.** A scancode that maps to nothing, a keysym of 0, a huge or NaN coordinate, a wheel delta of INT_MAX, a press of a button that is already down, a key with no Mac equivalent (R19): dropped or clamped, never posted, never a crash. (Task 11 completeness test, Task 12 `keysWithoutAMacEquivalentAreRefusedNotPosted`, Task 13 `nonsenseWheelIsClampedAndANonFinitePositionIsRefused`, `aDuplicatePressAndAStrayReleaseAreSilent`.)
5. **No key, character or password in any log line.** The refusal and lock-screen lines are fixed phrases with a count. (Task 14 `logLinesNeverContainTheInput`, Task 17 `nothingTypedAppearsInAnyLogLine`; live B11 greps the real logs for a distinctive wrong password.)

## File structure

Created:

- `server/mac/MacKeyCodes.def`: one X-macro list of the macOS virtual key codes this plan uses (name without the `kVK_` prefix, value).
- `server/mac/MacKeymap.h/.cpp`: the `Key` enum from the list, `Flag` constants (CGEventFlags bits written out), `Media` constants (the NX_KEYTYPE_* numbers), `forEvdev`, `deliberatelyUnmapped`, `usKeyForCharacter`, `keyForControlKeysym`, `characterForKeysym`. Qt Core only (builds on Linux).
- `server/mac/InputPlanner.h/.cpp`: `PlannedEvent`, `InputContext`, `Refusal`, `Plan`, `InputPlannerOptions`, `InputPlanner`. Qt Core and Gui types only (builds on Linux).
- `server/mac/EventPoster.h`: `EventPoster`, the interface that posts one `PlannedEvent`.
- `server/mac/InputEnvironment.h`: `InputEnvironment` (lock state, layout, secure input), `isUsLayoutId`.
- `server/mac/PlannedInputSink.h/.cpp`: the `InputSink` (planner + coalescing + refusal log). Qt Core (builds on Linux).
- `server/mac/CGEventMapping.h`: header-only CoreGraphics enum choices (no posting).
- `server/mac/CGEventPoster.h/.mm`: the only code that calls `CGEventCreate*` and `CGEventPost`.
- `server/mac/MacInputEnvironment.h/.mm`: the only code that reads the session dictionary, the keyboard layout and secure-input state.
- Tests: `autotests/MacKeymapTest.cpp`, `autotests/MacKeyCodesSdkTest.cpp` (Mac only), `autotests/MacInputPlannerTest.cpp`, `autotests/MacPlannedInputSinkTest.cpp`, `autotests/MacCGEventMappingTest.cpp` (Mac only), `autotests/MacWorkerInputTest.cpp` and `autotests/MacWorkerPermissionWatchTest.cpp` (Mac only, `gpu` label).

Modified:

- `server/mac/CMakeLists.txt` (sources, new `KRdpMacInput` library, worker link), `server/mac/workermain.cpp` (real input behind `--source capture`), `server/mac/MacWorker.h/.cpp` (the Accessibility recheck, Task 16b), `autotests/MacTests.cmake`, `autotests/CMakeLists.txt` (three Linux unit tests), `autotests/TestLabels.cmake`.
- Outside the worktree (Task 20): `/home/westers/dev/farside/HANDOFF-CODEX.md`, evidence folder `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/`.

## Rulings (made while writing this plan; Steve may reverse any)

- **R1 Modifiers (spec 4.5, as the task asked: recorded, not asked):** Windows/Super to Command, Alt to Option, Ctrl to Control, left and right each. So Ctrl+C from Hal is Control-C on the Mac, and Win+C is Command-C. One table (Task 11), one place to change.
- **R2 Real posting only with `--source capture` (the default).** A worker started with `--source testpattern` (the tests, a hand-started check) keeps the counting `LoggingInput`; it never posts. NOTE the option's default is `capture` and `worker.agent.plist.in` passes no `--source`: a worker started without it (launchd, by hand) posts real input, which is what gate B wants. Cost if wrong: none.
- **R3 Relative pointer input is dropped** with one throttled log line ("Input dropped"); the Mac does not advertise it.
- **R4 Typing text (keysym events, scancode 0).** An ASCII character on a U.S./ABC layout becomes real key taps (with Shift keys for shifted characters): this is the path the spike proved at the lock screen. Any other character is posted as a Unicode string when unlocked, and refused when locked. Control keysyms (Return, BackSpace, Tab, Escape, Delete) are key taps on any layout.
- **R5 Caps Lock is posted as a key press by default** (`InputPlannerOptions::capsLockAsFlag = false`). Whether macOS toggles on a posted Caps Lock key is unproven: live B5 decides, and the alternative (the planner toggles an `AlphaShift` flag on later events and posts no key) is built and tested so a switch is one line.
- **R6 What is mapped and what is not (Decision D4: Steve said "support them").** Mapped: everything in the Task 11 table, including the stand-ins of R15 to R18. Still dropped with the "Key input dropped" line (R19): Help, Stop, browser/mail/search/homepage/refresh keys, F21 to F24. The exact list is `kUnmapped` in Task 11. Mac F13 to F20 are mapped.
- **R15 Media keys are NX system-defined events, not key codes.** Volume up/down, mute, play/pause, next, previous (and brightness down/up, which WinPR cannot produce) are posted as an `NSEvent` of type `NSEventTypeSystemDefined`, subtype 8, `data1 = (NX_KEYTYPE_* << 16) | (0xA00 down or 0xB00 up)`, converted with `-CGEvent` and posted to the HID tap (the method every media-key tool on macOS uses). The planner produces a `MediaKey` event; only `CGEventPoster.mm` knows NSEvent. A held media key repeats as a fresh down (volume held keeps changing). Media keys are not typed characters, so the lock-screen layout refusal (R12) does not apply to them. Cost if wrong: the keys do nothing (macOS accepts the event and ignores it); the rest is unaffected. Confirmable only live (G-B7).
- **R16 NumLock to keypad Clear; ScrollLock to F14; PrintScreen to F13; Pause to F15.** A Mac keyboard has no such keys; these are the conventional stand-ins (Clear is the Mac's NumLock position, F13 to F15 sit where PrintScreen, ScrollLock and Pause sit on a PC board). They share a Mac key with the real F13/F14/F15 on purpose (the uniqueness test lists them). The server sends NumLock and ScrollLock presses to sync lock state, so Clear and F14 are also pressed at connect time if the client's lock state needs it; that is harmless but visible as one stray key tap. Cost if wrong: change a table row.
- **R17 Menu to the Mac contextual-menu key code (`kVK_ContextualMenu`, 0x6E).** It exists in the SDK header (verified on the Mac); whether an app reacts is up to the app. Alternative if G-B7 shows nothing happens anywhere: post Control-click at the pointer (a pointer feature, not done). Cost if wrong: Menu does nothing.
- **R18 JIS keys WinPR can produce:** Ro (evdev 89) to `kVK_JIS_Underscore` (0x5E), Katakana (90) to `kVK_JIS_Kana` (0x68), the keypad comma of JIS/Brazilian keypads (121, `KEY_KPCOMMA`) to `kVK_JIS_KeypadComma` (0x5F). The Yen key yields evdev 0 in WinPR and never reaches the wire. Only a JIS keyboard on the client can confirm them live; the key numbers are checked against the SDK by `MacKeyCodesSdkTest`.
- **R19 Not supported** (dropped with the "Key input dropped" line): KEY_HELP 138, KEY_STOPCD 166 (macOS has no stop media key), mail 155, bookmarks 156, back 158, forward 159, homepage 172, refresh 173, search 217, F21 to F24 (191 to 194). Each is a table row if Steve wants one.
- **R20 Media keys and the non-U.S. lock-screen refusal:** exempt (R15).
- **R21 Accessibility is rechecked every 3 s while a session runs (Decision D5, Task 16b).** Only Accessibility is rechecked here; a lost Screen Recording permission already surfaces through the capture failure path. The recheck reuses `denyPermissions`; the client sees the session end and the next connection is refused with the permission message. Cost if wrong: one more timer in the worker.
- **R22 Merge (Decision D6):** local fast-forward of `macos-server` into `master` after gate B and the Sol gate pass; never a push.
- **R7 Click count** cycles 1, 2, 3, 1 for the same button within 500 ms and 4 points of the previous press.
- **R8 Scroll** is posted in pixels: 40 px per 120 wire units, the fractional remainder carried to the next event, at most 20 notches per record. Wire vertical positive means "down" and wire horizontal positive means "right"; CGEvent wheel values are the opposite, so the planner negates both (one rule, tested). The live check B4 can only flip this one rule.
- **R9 Pointer events carry the modifier flags held at that moment** (Command-click, Shift-drag).
- **R10 Motion is coalesced per event-loop turn** (a burst in one socket read becomes one move); every other event flushes the pending move first, in order.
- **R11 Tap pacing:** a typed-character tap posts its events 10, 20 and 10 ms apart (blocking the worker's main thread for at most about 40 ms per character), copied from the spike's timing that worked at the lock screen. Real key events from the client are not paced.
- **R12 Only presses are refused** at a locked non-U.S. layout: the release of a key already held always passes.
- **R13 No `SecondaryFn`/`NumericPad` flags** are set on arrows or keypad keys (Hammerspoon-style posting without them works for arrows; setting `Fn` risks Fn+Arrow being read as Home/End).
- **R14 Display wake is not part of this plan** (plan 3). Live tests hold the display awake as in gate A (`caffeinate -d -u -t 3600`, started by Steve).

## Decisions (Steve, 2026-12-10: all six settled; the plan is written for them)

**D1. Scroll direction: APPROVED.** The Mac scrolls like the client's wheel (wheel down moves the content up), whatever the Mac's "Natural scrolling" setting is. Live B4 confirms the sign and records whether posted events honour the system setting.

**D2. Order of the lock-screen live steps: APPROVED.** First a harmless probe with a throw-away string (`aaa` then three Backspaces, Task 18), then a deliberately wrong distinctive password (B11), then the real password (B10). Steve types every one of them on the client; no agent sees any.

**D3. Non-ASCII text at the lock screen on a U.S. layout is refused: APPROVED.** Plain ASCII passwords work.

**D4. Special keys: APPROVED, "support them" (Steve asked why they were left out; after the explanation he answered "support them").** In scope for 2b-ii: media keys (volume up, volume down, mute, play/pause, next, previous; brightness down/up are mapped too but WinPR cannot produce them, so they cannot be sent from the Hal client), the JIS keys WinPR can produce (Ro, Katakana, keypad comma), and NumLock, ScrollLock, PrintScreen, Pause and Menu. Each stand-in is a Ruling (R6, R15 to R19) that Steve may reverse; the media path is new code (NX system-defined events through `NSEvent`, Task 15) and only gate B (G-B7) can confirm that it works. Not supported (R19, nothing on a Mac to map to): Help, Stop, browser/mail/search/homepage/refresh keys, F21 to F24.

**D5. Accessibility switched off while a client is connected: APPROVED BY RECOMMENDATION (Steve asked for an explanation; the controller recommended adding the check).** New Task 16b: the worker asks the existing `Permissions` interface about Accessibility every 3 s while a session runs and, when it is gone, ends the session through the refusal path 2b-i built (`permission-missing: accessibility`, Ruling R21). No new wire record.

**D6. After gate B: "merge if all goes well".** If gate B and the Sol gate pass, Task 20 Step 9 fast-forwards `macos-server` into `master` locally (no push, no tag; the branch and worktree stay). If the lock-screen investigation (Task 18) fails, stop there and report; the pointer-and-typing work stays unmerged until Steve says whether "Console is the physical display in any state" may ship with a documented lock-screen typing limitation.

---

### Task 11: Mac key codes and the evdev keymap

**Built and tested:** Hal (pure unit test with WinPR) and Mac (same test, plus a check of every number against the SDK). **Untested after it:** posting anything.

**Files:**
- Create: `server/mac/MacKeyCodes.def`
- Create: `server/mac/MacKeymap.h`
- Create: `server/mac/MacKeymap.cpp`
- Create: `autotests/MacKeymapTest.cpp`
- Create: `autotests/MacKeyCodesSdkTest.cpp`
- Modify: `server/mac/CMakeLists.txt` (one line)
- Modify: `autotests/MacTests.cmake`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: nothing from earlier tasks. WinPR (`winpr/input.h`) in the test only.
- Produces (all in `namespace KRdp::MacKeymap`):
  - `namespace Key { enum : quint16 { ANSI_A = 0x00, ... } }` (names exactly as in `MacKeyCodes.def`, for example `Key::ANSI_A`, `Key::Return`, `Key::Shift`, `Key::LeftArrow`).
  - `namespace Flag { inline constexpr quint64 AlphaShift, Shift, Control, Alternate, Command; }` (CGEventFlags bits: 0x10000, 0x20000, 0x40000, 0x80000, 0x100000).
  - `namespace Media { inline constexpr quint8 SoundUp = 0, SoundDown = 1, BrightnessUp = 2, BrightnessDown = 3, Mute = 7, Play = 16, Next = 17, Previous = 18, None = 0xFF; }` (the `NX_KEYTYPE_*` numbers of `IOKit/hidsystem/ev_keymap.h`, checked by `MacKeyCodesSdkTest`).
  - `struct MacKey { quint16 code = 0; quint64 modifier = 0; quint8 media = Media::None; bool isMedia() const; };` (`modifier` is the `Flag` bit a modifier key sets while held; 0 for every other key, Caps Lock included; `media` is not `None` for a system key such as volume, and then `code` is unused).
  - `struct UsCharacter { quint16 code = 0; bool shift = false; };`
  - `std::optional<MacKey> forEvdev(quint32 evdev);` `bool deliberatelyUnmapped(quint32 evdev);` `QList<quint32> mappedEvdev();` `QList<quint32> unmappedEvdev();` (both lists sorted ascending)
  - `std::optional<UsCharacter> usKeyForCharacter(char32_t character);` (printable ASCII 0x20 to 0x7E on a U.S. layout; none otherwise)
  - `std::optional<MacKey> keyForControlKeysym(quint32 keysym);` (X keysyms 0xFF08 BackSpace to `Key::Delete`, 0xFF09 Tab, 0xFF0D Return, 0xFF1B Escape, 0xFFFF Delete to `Key::ForwardDelete`)
  - `std::optional<char32_t> characterForKeysym(quint32 keysym);` (0x20 to 0x7E and 0xA0 to 0xFF as themselves; `0x01000000 | c` as `c` for a valid scalar value of at least 0xA0; none for everything else; the inverse of `Platform::keysymForCharacter`)

- [ ] **Step 1: Write the key list**

Create `server/mac/MacKeyCodes.def` exactly (this is the one list; the enum, and the SDK test, are generated from it):

```
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// macOS virtual key codes (Carbon Events.h kVK_<name>), the ones the evdev table and the U.S. typing table use.
// Included with MACKEY defined; MacKeyCodesSdkTest compares every line with the SDK.
MACKEY(ANSI_A, 0x00)
MACKEY(ANSI_S, 0x01)
MACKEY(ANSI_D, 0x02)
MACKEY(ANSI_F, 0x03)
MACKEY(ANSI_H, 0x04)
MACKEY(ANSI_G, 0x05)
MACKEY(ANSI_Z, 0x06)
MACKEY(ANSI_X, 0x07)
MACKEY(ANSI_C, 0x08)
MACKEY(ANSI_V, 0x09)
MACKEY(ISO_Section, 0x0A)
MACKEY(ANSI_B, 0x0B)
MACKEY(ANSI_Q, 0x0C)
MACKEY(ANSI_W, 0x0D)
MACKEY(ANSI_E, 0x0E)
MACKEY(ANSI_R, 0x0F)
MACKEY(ANSI_Y, 0x10)
MACKEY(ANSI_T, 0x11)
MACKEY(ANSI_1, 0x12)
MACKEY(ANSI_2, 0x13)
MACKEY(ANSI_3, 0x14)
MACKEY(ANSI_4, 0x15)
MACKEY(ANSI_6, 0x16)
MACKEY(ANSI_5, 0x17)
MACKEY(ANSI_Equal, 0x18)
MACKEY(ANSI_9, 0x19)
MACKEY(ANSI_7, 0x1A)
MACKEY(ANSI_Minus, 0x1B)
MACKEY(ANSI_8, 0x1C)
MACKEY(ANSI_0, 0x1D)
MACKEY(ANSI_RightBracket, 0x1E)
MACKEY(ANSI_O, 0x1F)
MACKEY(ANSI_U, 0x20)
MACKEY(ANSI_LeftBracket, 0x21)
MACKEY(ANSI_I, 0x22)
MACKEY(ANSI_P, 0x23)
MACKEY(Return, 0x24)
MACKEY(ANSI_L, 0x25)
MACKEY(ANSI_J, 0x26)
MACKEY(ANSI_Quote, 0x27)
MACKEY(ANSI_K, 0x28)
MACKEY(ANSI_Semicolon, 0x29)
MACKEY(ANSI_Backslash, 0x2A)
MACKEY(ANSI_Comma, 0x2B)
MACKEY(ANSI_Slash, 0x2C)
MACKEY(ANSI_N, 0x2D)
MACKEY(ANSI_M, 0x2E)
MACKEY(ANSI_Period, 0x2F)
MACKEY(Tab, 0x30)
MACKEY(Space, 0x31)
MACKEY(ANSI_Grave, 0x32)
MACKEY(Delete, 0x33)
MACKEY(Escape, 0x35)
MACKEY(RightCommand, 0x36)
MACKEY(Command, 0x37)
MACKEY(Shift, 0x38)
MACKEY(CapsLock, 0x39)
MACKEY(Option, 0x3A)
MACKEY(Control, 0x3B)
MACKEY(RightShift, 0x3C)
MACKEY(RightOption, 0x3D)
MACKEY(RightControl, 0x3E)
MACKEY(F17, 0x40)
MACKEY(ANSI_KeypadDecimal, 0x41)
MACKEY(ANSI_KeypadMultiply, 0x43)
MACKEY(ANSI_KeypadPlus, 0x45)
MACKEY(ANSI_KeypadClear, 0x47)
MACKEY(ANSI_KeypadDivide, 0x4B)
MACKEY(ANSI_KeypadEnter, 0x4C)
MACKEY(ANSI_KeypadMinus, 0x4E)
MACKEY(F18, 0x4F)
MACKEY(F19, 0x50)
MACKEY(ANSI_Keypad0, 0x52)
MACKEY(ANSI_Keypad1, 0x53)
MACKEY(ANSI_Keypad2, 0x54)
MACKEY(ANSI_Keypad3, 0x55)
MACKEY(ANSI_Keypad4, 0x56)
MACKEY(ANSI_Keypad5, 0x57)
MACKEY(ANSI_Keypad6, 0x58)
MACKEY(ANSI_Keypad7, 0x59)
MACKEY(F20, 0x5A)
MACKEY(ANSI_Keypad8, 0x5B)
MACKEY(ANSI_Keypad9, 0x5C)
MACKEY(JIS_Underscore, 0x5E)
MACKEY(JIS_KeypadComma, 0x5F)
MACKEY(F5, 0x60)
MACKEY(F6, 0x61)
MACKEY(F7, 0x62)
MACKEY(F3, 0x63)
MACKEY(F8, 0x64)
MACKEY(F9, 0x65)
MACKEY(F11, 0x67)
MACKEY(JIS_Kana, 0x68)
MACKEY(F13, 0x69)
MACKEY(F16, 0x6A)
MACKEY(F14, 0x6B)
MACKEY(F10, 0x6D)
MACKEY(ContextualMenu, 0x6E)
MACKEY(F12, 0x6F)
MACKEY(F15, 0x71)
MACKEY(Help, 0x72)
MACKEY(Home, 0x73)
MACKEY(PageUp, 0x74)
MACKEY(ForwardDelete, 0x75)
MACKEY(F4, 0x76)
MACKEY(End, 0x77)
MACKEY(F2, 0x78)
MACKEY(PageDown, 0x79)
MACKEY(F1, 0x7A)
MACKEY(LeftArrow, 0x7B)
MACKEY(RightArrow, 0x7C)
MACKEY(DownArrow, 0x7D)
MACKEY(UpArrow, 0x7E)
```

- [ ] **Step 2: Write the header**

Create `server/mac/MacKeymap.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QList>
#include <QtGlobal>

#include <optional>

/**
 * The key tables of the Mac worker, plain data and no Apple header, so they are unit tested on Hal as well as on the Mac.
 * Input arrives from the broker as evdev key numbers (the kernel's KEY_* values; InputHandler turns RDP scancodes into
 * them with WinPR) or, for text the client could not express as a scancode, as X keysyms.
 */
namespace KRdp::MacKeymap
{
/** macOS virtual key codes (Carbon kVK_*) without the prefix. MacKeyCodes.def is the one list. */
namespace Key
{
enum : quint16 {
#define MACKEY(name, value) name = value,
#include "MacKeyCodes.def"
#undef MACKEY
};
}

/** CGEventFlags bits (kCGEventFlagMask*), written out so no Apple header is needed. */
namespace Flag
{
inline constexpr quint64 AlphaShift = 0x00010000;
inline constexpr quint64 Shift = 0x00020000;
inline constexpr quint64 Control = 0x00040000;
inline constexpr quint64 Alternate = 0x00080000;
inline constexpr quint64 Command = 0x00100000;
}

/** NX_KEYTYPE_* (IOKit/hidsystem/ev_keymap.h): the system keys macOS takes as system-defined events, not as key codes (Ruling R15). */
namespace Media
{
inline constexpr quint8 SoundUp = 0;
inline constexpr quint8 SoundDown = 1;
inline constexpr quint8 BrightnessUp = 2;
inline constexpr quint8 BrightnessDown = 3;
inline constexpr quint8 Mute = 7;
inline constexpr quint8 Play = 16;
inline constexpr quint8 Next = 17;
inline constexpr quint8 Previous = 18;
inline constexpr quint8 None = 0xFF; ///< not a system key
}

struct MacKey {
    quint16 code = 0;
    quint64 modifier = 0; ///< the Flag bit this key holds while down; 0 for every key that is not Shift/Control/Option/Command
    quint8 media = Media::None; ///< a system key (Media::*): then `code` is unused
    bool isMedia() const { return media != Media::None; }
};

struct UsCharacter {
    quint16 code = 0;
    bool shift = false;
};

/** The Mac key for a Linux evdev key number (Ctrl to Control, Alt to Option, Super to Command); none when it has no equivalent. */
std::optional<MacKey> forEvdev(quint32 evdev);
/** True for an evdev number the table leaves out on purpose (Ruling R19): Help, Stop, browser/mail/search keys, F21 to F24. */
bool deliberatelyUnmapped(quint32 evdev);
QList<quint32> mappedEvdev(); ///< ascending
QList<quint32> unmappedEvdev(); ///< ascending

/** The key and Shift state that type \a character on a U.S. layout (printable ASCII 0x20 to 0x7E); none otherwise. */
std::optional<UsCharacter> usKeyForCharacter(char32_t character);
/** BackSpace, Tab, Return, Escape and Delete keysyms as Mac keys; none for any other keysym. */
std::optional<MacKey> keyForControlKeysym(quint32 keysym);
/** The character a keysym stands for (Latin-1 keysyms are themselves, 0x01000000 | c is c); none for function keysyms and invalid values. */
std::optional<char32_t> characterForKeysym(quint32 keysym);
}
```

- [ ] **Step 3: Write the failing test**

Create `autotests/MacKeymapTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSet>
#include <QTest>

#include <algorithm>

#include <winpr/input.h>

#include "MacKeymap.h"

using namespace KRdp;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;
namespace Media = KRdp::MacKeymap::Media;

namespace
{
/** The same arithmetic as InputHandler::keyboardEvent: RDP scancode (+ extended bit) to the kernel evdev number. */
quint32 evdevFor(unsigned scancode, bool extended)
{
    auto virtualCode = GetVirtualKeyCodeFromVirtualScanCode(extended ? (scancode | KBDEXT) : scancode, 4);
    virtualCode = extended ? (virtualCode | KBDEXT) : virtualCode;
    return GetKeycodeFromVirtualKeyCode(virtualCode, WINPR_KEYCODE_TYPE_EVDEV);
}

quint16 codeOf(quint32 evdev)
{
    const auto key = MacKeymap::forEvdev(evdev);
    return key ? key->code : quint16(0xFFFF);
}
}

class MacKeymapTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theTablesAreSortedDisjointAndEveryTargetIsUsedOnce()
    {
        const QList<quint32> mapped = MacKeymap::mappedEvdev();
        const QList<quint32> unmapped = MacKeymap::unmappedEvdev();
        QVERIFY(mapped.size() > 100);
        QVERIFY(std::is_sorted(mapped.cbegin(), mapped.cend()));
        QVERIFY(std::is_sorted(unmapped.cbegin(), unmapped.cend()));
        QCOMPARE(QSet<quint32>(mapped.cbegin(), mapped.cend()).size(), mapped.size()); // no evdev number twice
        QCOMPARE(QSet<quint32>(unmapped.cbegin(), unmapped.cend()).size(), unmapped.size());
        QSet<quint32> targets;
        const QSet<quint32> aliases{70, 99, 119}; // ScrollLock, PrintScreen, Pause share F14, F13, F15 with the real F keys on purpose (Ruling R16)
        for (const quint32 evdev : mapped) {
            QVERIFY(!MacKeymap::deliberatelyUnmapped(evdev));
            const auto key = MacKeymap::forEvdev(evdev);
            QVERIFY(key);
            if (aliases.contains(evdev)) continue;
            const quint32 identity = key->isMedia() ? (0x10000u | key->media) : key->code; // a system key has no key code of its own
            QVERIFY2(!targets.contains(identity), qPrintable(QStringLiteral("two evdev numbers map to the same Mac key, second is %1").arg(evdev)));
            targets.insert(identity);
        }
        for (const quint32 evdev : unmapped) QVERIFY(!MacKeymap::forEvdev(evdev));
    }

    void lettersDigitsAndTheMainBlockMatchTheMacCodes()
    {
        QCOMPARE(codeOf(30), quint16(Key::ANSI_A)); // KEY_A
        QCOMPARE(codeOf(16), quint16(Key::ANSI_Q));
        QCOMPARE(codeOf(44), quint16(Key::ANSI_Z));
        QCOMPARE(codeOf(2), quint16(Key::ANSI_1));
        QCOMPARE(codeOf(11), quint16(Key::ANSI_0));
        QCOMPARE(codeOf(57), quint16(Key::Space));
        QCOMPARE(codeOf(28), quint16(Key::Return));
        QCOMPARE(codeOf(14), quint16(Key::Delete)); // Backspace
        QCOMPARE(codeOf(1), quint16(Key::Escape));
        QCOMPARE(codeOf(15), quint16(Key::Tab));
        QCOMPARE(codeOf(41), quint16(Key::ANSI_Grave));
        QCOMPARE(codeOf(43), quint16(Key::ANSI_Backslash));
        QCOMPARE(codeOf(86), quint16(Key::ISO_Section));
        QCOMPARE(codeOf(58), quint16(Key::CapsLock));
    }

    void modifiersMapToTheMacModifiersAndCarryTheirFlag()
    {
        struct Row {
            quint32 evdev;
            quint16 code;
            quint64 flag;
        };
        const Row rows[] = {
            {29, Key::Control, Flag::Control},   {97, Key::RightControl, Flag::Control},
            {42, Key::Shift, Flag::Shift},       {54, Key::RightShift, Flag::Shift},
            {56, Key::Option, Flag::Alternate},  {100, Key::RightOption, Flag::Alternate},
            {125, Key::Command, Flag::Command},  {126, Key::RightCommand, Flag::Command},
        };
        QSet<quint32> modifierKeys;
        for (const Row &row : rows) {
            const auto key = MacKeymap::forEvdev(row.evdev);
            QVERIFY(key);
            QCOMPARE(key->code, row.code);
            QCOMPARE(key->modifier, row.flag);
            modifierKeys.insert(row.evdev);
        }
        for (const quint32 evdev : MacKeymap::mappedEvdev()) {
            if (!modifierKeys.contains(evdev)) QCOMPARE(MacKeymap::forEvdev(evdev)->modifier, quint64(0)); // Caps Lock included
        }
    }

    void navigationKeypadAndFunctionKeys()
    {
        QCOMPARE(codeOf(103), quint16(Key::UpArrow));
        QCOMPARE(codeOf(108), quint16(Key::DownArrow));
        QCOMPARE(codeOf(105), quint16(Key::LeftArrow));
        QCOMPARE(codeOf(106), quint16(Key::RightArrow));
        QCOMPARE(codeOf(102), quint16(Key::Home));
        QCOMPARE(codeOf(107), quint16(Key::End));
        QCOMPARE(codeOf(104), quint16(Key::PageUp));
        QCOMPARE(codeOf(109), quint16(Key::PageDown));
        QCOMPARE(codeOf(111), quint16(Key::ForwardDelete));
        QCOMPARE(codeOf(110), quint16(Key::Help)); // Insert: the Mac keyboard has Help in that place
        QCOMPARE(codeOf(82), quint16(Key::ANSI_Keypad0));
        QCOMPARE(codeOf(79), quint16(Key::ANSI_Keypad1));
        QCOMPARE(codeOf(75), quint16(Key::ANSI_Keypad4));
        QCOMPARE(codeOf(73), quint16(Key::ANSI_Keypad9));
        QCOMPARE(codeOf(83), quint16(Key::ANSI_KeypadDecimal));
        QCOMPARE(codeOf(96), quint16(Key::ANSI_KeypadEnter));
        QCOMPARE(codeOf(98), quint16(Key::ANSI_KeypadDivide));
        QCOMPARE(codeOf(55), quint16(Key::ANSI_KeypadMultiply));
        QCOMPARE(codeOf(74), quint16(Key::ANSI_KeypadMinus));
        QCOMPARE(codeOf(78), quint16(Key::ANSI_KeypadPlus));
        QCOMPARE(codeOf(59), quint16(Key::F1));
        QCOMPARE(codeOf(68), quint16(Key::F10));
        QCOMPARE(codeOf(87), quint16(Key::F11));
        QCOMPARE(codeOf(88), quint16(Key::F12));
        QCOMPARE(codeOf(183), quint16(Key::F13));
        QCOMPARE(codeOf(190), quint16(Key::F20));
    }

    // Decision D4: the keys a PC has and a Mac has not. Each stand-in is a Ruling (R16 to R18); a wrong one is one table row.
    void lockKeysMenuAndJisKeysUseTheirStandIns()
    {
        QCOMPARE(codeOf(69), quint16(Key::ANSI_KeypadClear)); // NumLock
        QCOMPARE(codeOf(70), quint16(Key::F14)); // ScrollLock
        QCOMPARE(codeOf(99), quint16(Key::F13)); // PrintScreen
        QCOMPARE(codeOf(119), quint16(Key::F15)); // Pause
        QCOMPARE(codeOf(139), quint16(Key::ContextualMenu)); // Menu
        QCOMPARE(codeOf(89), quint16(Key::JIS_Underscore)); // Ro
        QCOMPARE(codeOf(90), quint16(Key::JIS_Kana)); // Katakana
        QCOMPARE(codeOf(121), quint16(Key::JIS_KeypadComma)); // keypad comma
        for (const quint32 evdev : {69u, 70u, 99u, 119u, 139u, 89u, 90u, 121u}) {
            QVERIFY(!MacKeymap::forEvdev(evdev)->isMedia());
            QVERIFY(!MacKeymap::deliberatelyUnmapped(evdev));
        }
    }

    void mediaKeysMapToSystemKeyTypesAndStopStaysUnmapped()
    {
        struct Row {
            quint32 evdev;
            quint8 media;
        };
        const Row rows[] = {{113, Media::Mute}, {114, Media::SoundDown}, {115, Media::SoundUp}, {163, Media::Next},
                            {164, Media::Play}, {165, Media::Previous}, {224, Media::BrightnessDown}, {225, Media::BrightnessUp}};
        for (const Row &row : rows) {
            const auto key = MacKeymap::forEvdev(row.evdev);
            QVERIFY2(key, qPrintable(QString::number(row.evdev)));
            QVERIFY(key->isMedia());
            QCOMPARE(key->media, row.media);
            QCOMPARE(key->modifier, quint64(0));
        }
        QVERIFY(!MacKeymap::forEvdev(30)->isMedia());
        QVERIFY(!MacKeymap::forEvdev(166)); // Stop: macOS has no system key for it (Ruling R19)
        QVERIFY(MacKeymap::deliberatelyUnmapped(166));
    }

    // The kernel numbers the table is keyed by are what WinPR really produces (the 2b plan believed this; here it is checked).
    void winprProducesTheKernelNumbersTheTableAssumes()
    {
        QCOMPARE(evdevFor(0x1E, false), 30u); // A
        QCOMPARE(evdevFor(0x1D, false), 29u); // left Ctrl
        QCOMPARE(evdevFor(0x1D, true), 97u); // right Ctrl
        QCOMPARE(evdevFor(0x5B, true), 125u); // left Windows
        QCOMPARE(evdevFor(0x5C, true), 126u); // right Windows
        QCOMPARE(evdevFor(0x38, true), 100u); // right Alt (AltGr)
        QCOMPARE(evdevFor(0x4B, true), 105u); // Left arrow
        QCOMPARE(evdevFor(0x4B, false), 75u); // keypad 4
        QCOMPARE(evdevFor(0x1C, true), 96u); // keypad Enter
        QCOMPARE(evdevFor(0x3B, false), 59u); // F1
    }

    // Every key an RDP client can send is either in the table or on the deliberate list: nothing falls through unseen.
    void everyKeyWinprCanProduceIsMappedOrDeliberatelyUnmapped()
    {
        int seen = 0;
        for (const bool extended : {false, true}) {
            for (unsigned scancode = 1; scancode < 0x80; ++scancode) {
                const quint32 evdev = evdevFor(scancode, extended);
                if (evdev == 0) continue; // no Linux key either: the server drops it before the wire
                ++seen;
                const bool mapped = MacKeymap::forEvdev(evdev).has_value();
                const bool unmapped = MacKeymap::deliberatelyUnmapped(evdev);
                QVERIFY2(mapped != unmapped, qPrintable(QStringLiteral("evdev %1 (scancode 0x%2%3) is %4")
                                                           .arg(evdev).arg(scancode, 0, 16).arg(QString::fromLatin1(extended ? " extended" : ""))
                                                           .arg(QString::fromLatin1(mapped ? "both mapped and unmapped" : "neither mapped nor listed as unmapped"))));
            }
        }
        QVERIFY(seen > 120);
    }

    void usCharactersTypeWithAndWithoutShift()
    {
        const auto a = MacKeymap::usKeyForCharacter(U'a');
        QVERIFY(a);
        QCOMPARE(a->code, quint16(Key::ANSI_A));
        QVERIFY(!a->shift);
        const auto bigA = MacKeymap::usKeyForCharacter(U'A');
        QCOMPARE(bigA->code, quint16(Key::ANSI_A));
        QVERIFY(bigA->shift);
        QCOMPARE(MacKeymap::usKeyForCharacter(U'1')->code, quint16(Key::ANSI_1));
        QVERIFY(!MacKeymap::usKeyForCharacter(U'1')->shift);
        QCOMPARE(MacKeymap::usKeyForCharacter(U'!')->code, quint16(Key::ANSI_1));
        QVERIFY(MacKeymap::usKeyForCharacter(U'!')->shift);
        QCOMPARE(MacKeymap::usKeyForCharacter(U'_')->code, quint16(Key::ANSI_Minus));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'{')->code, quint16(Key::ANSI_LeftBracket));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'|')->code, quint16(Key::ANSI_Backslash));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'"')->code, quint16(Key::ANSI_Quote));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'~')->code, quint16(Key::ANSI_Grave));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'?')->code, quint16(Key::ANSI_Slash));
        QCOMPARE(MacKeymap::usKeyForCharacter(U' ')->code, quint16(Key::Space));
        QVERIFY(!MacKeymap::usKeyForCharacter(U' ')->shift);
        // Every printable ASCII character has a key, nothing else does.
        for (char32_t c = 0x20; c <= 0x7E; ++c) QVERIFY2(MacKeymap::usKeyForCharacter(c), qPrintable(QString::number(quint32(c))));
        QVERIFY(!MacKeymap::usKeyForCharacter(U'\0'));
        QVERIFY(!MacKeymap::usKeyForCharacter(U'\n'));
        QVERIFY(!MacKeymap::usKeyForCharacter(0x7F));
        QVERIFY(!MacKeymap::usKeyForCharacter(0xE9)); // e with acute: no U.S. key
        QVERIFY(!MacKeymap::usKeyForCharacter(0x20AC));
    }

    void keysymsBecomeCharactersOrControlKeys()
    {
        QCOMPARE(*MacKeymap::characterForKeysym(0x41), char32_t(U'A'));
        QCOMPARE(*MacKeymap::characterForKeysym(0xE9), char32_t(0xE9));
        QCOMPARE(*MacKeymap::characterForKeysym(0x010020AC), char32_t(0x20AC)); // euro sign
        QCOMPARE(*MacKeymap::characterForKeysym(0x0101F600), char32_t(0x1F600)); // beyond the BMP
        QVERIFY(!MacKeymap::characterForKeysym(0));
        QVERIFY(!MacKeymap::characterForKeysym(0x1F)); // control
        QVERIFY(!MacKeymap::characterForKeysym(0x80)); // C1 control
        QVERIFY(!MacKeymap::characterForKeysym(0xFF0D)); // Return is a key, not a character
        QVERIFY(!MacKeymap::characterForKeysym(0x0100D800)); // a surrogate
        QVERIFY(!MacKeymap::characterForKeysym(0x01110000)); // beyond Unicode
        QVERIFY(!MacKeymap::characterForKeysym(0xFFFFFFFF));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF08)->code, quint16(Key::Delete));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF09)->code, quint16(Key::Tab));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF0D)->code, quint16(Key::Return));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF1B)->code, quint16(Key::Escape));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFFFF)->code, quint16(Key::ForwardDelete));
        QVERIFY(!MacKeymap::keyForControlKeysym(0x41));
        QVERIFY(!MacKeymap::keyForControlKeysym(0xFF51)); // Left arrow keysym: not text
    }
};

QTEST_GUILESS_MAIN(MacKeymapTest)
#include "MacKeymapTest.moc"
```

The test compares `modifier` fields as `quint64` and codes as `quint16`; `Row.code` is initialised from an unscoped enum constant, which converts to `quint16` without narrowing because every value is below 0x100.

- [ ] **Step 4: Register the test on Linux and on the Mac; run it to see it fail**

On Linux, `autotests/CMakeLists.txt`: after the line `add_test(NAME ConsoleInputStateTest COMMAND ConsoleInputStateTest)` (it occurs exactly once) insert:

```cmake

# macOS input: the keymap, the planner and the sink are plain C++, so their tests also run here (the CGEvent code is in server/mac/*.mm).
add_executable(MacKeymapTest MacKeymapTest.cpp ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp)
target_include_directories(MacKeymapTest PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/server ${CMAKE_SOURCE_DIR}/server/mac)
target_include_directories(MacKeymapTest SYSTEM PRIVATE ${FreeRDP_INCLUDE_DIR} ${WinPR_INCLUDE_DIR})
target_link_libraries(MacKeymapTest PRIVATE Qt6::Test Qt6::Core freerdp winpr)
add_test(NAME MacKeymapTest COMMAND MacKeymapTest)
set_tests_properties(MacKeymapTest PROPERTIES TIMEOUT 60)
```

On the Mac, `autotests/MacTests.cmake`: append at the end of the file:

```cmake

# macOS input (2b-ii). The pure tests compile their sources directly; the SDK test compares MacKeyCodes.def with Carbon.
krdp_mac_test(MacKeymapTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp LINK freerdp winpr)
krdp_mac_test(MacKeyCodesSdkTest LINK "-framework Carbon" "-framework ApplicationServices" "-framework IOKit")
```

`autotests/TestLabels.cmake`: in the `unit` list, replace `MacCaptureErrorClassTest MacPermissionsTest MacOwnerGateTest` (occurs once) with `MacCaptureErrorClassTest MacPermissionsTest MacOwnerGateTest MacKeymapTest MacKeyCodesSdkTest`.

Create `autotests/MacKeyCodesSdkTest.cpp` (Mac only, no posting; it only compares numbers):

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h> // kVK_*
#include <IOKit/hidsystem/ev_keymap.h> // NX_KEYTYPE_*

#include "MacKeymap.h"

using namespace KRdp;

class MacKeyCodesSdkTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MacKeyCodes.def was written by hand from the Carbon list: every line must equal the SDK's constant of the same name.
    void everyKeyCodeEqualsTheSdkConstant()
    {
#define MACKEY(name, value) QCOMPARE(quint16(MacKeymap::Key::name), quint16(kVK_##name)); QCOMPARE(quint16(value), quint16(kVK_##name));
#include "MacKeyCodes.def"
#undef MACKEY
    }

    void theFlagBitsEqualTheSdkMasks()
    {
        QCOMPARE(MacKeymap::Flag::AlphaShift, quint64(kCGEventFlagMaskAlphaShift));
        QCOMPARE(MacKeymap::Flag::Shift, quint64(kCGEventFlagMaskShift));
        QCOMPARE(MacKeymap::Flag::Control, quint64(kCGEventFlagMaskControl));
        QCOMPARE(MacKeymap::Flag::Alternate, quint64(kCGEventFlagMaskAlternate));
        QCOMPARE(MacKeymap::Flag::Command, quint64(kCGEventFlagMaskCommand));
    }

    // The media keys are posted by these numbers (Ruling R15): a wrong one would change the wrong thing, such as brightness for volume.
    void theMediaKeyTypesEqualTheSdkValues()
    {
        QCOMPARE(int(MacKeymap::Media::SoundUp), int(NX_KEYTYPE_SOUND_UP));
        QCOMPARE(int(MacKeymap::Media::SoundDown), int(NX_KEYTYPE_SOUND_DOWN));
        QCOMPARE(int(MacKeymap::Media::BrightnessUp), int(NX_KEYTYPE_BRIGHTNESS_UP));
        QCOMPARE(int(MacKeymap::Media::BrightnessDown), int(NX_KEYTYPE_BRIGHTNESS_DOWN));
        QCOMPARE(int(MacKeymap::Media::Mute), int(NX_KEYTYPE_MUTE));
        QCOMPARE(int(MacKeymap::Media::Play), int(NX_KEYTYPE_PLAY));
        QCOMPARE(int(MacKeymap::Media::Next), int(NX_KEYTYPE_NEXT));
        QCOMPARE(int(MacKeymap::Media::Previous), int(NX_KEYTYPE_PREVIOUS));
    }
};

QTEST_GUILESS_MAIN(MacKeyCodesSdkTest)
#include "MacKeyCodesSdkTest.moc"
```

Run on Hal (configure and build as in "Common commands", then one test): `ctest --test-dir $W/build -R '^MacKeymapTest$' --output-on-failure` with the environment of the Linux block.
Expected: the build FAILS with "MacKeymap.cpp: No such file" (the source is not written yet). That is the red.

- [ ] **Step 5: Write the implementation**

Create `server/mac/MacKeymap.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacKeymap.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace KRdp::MacKeymap
{
namespace
{
struct Entry {
    quint32 evdev;
    quint16 code;
    quint64 modifier;
    quint8 media = Media::None; ///< a system key: `code` is unused
};

// Sorted by evdev number (the kernel's KEY_*). Ctrl to Control, Alt to Option, Super to Command (Ruling R1).
constexpr Entry kTable[] = {
    {1, Key::Escape, 0},
    {2, Key::ANSI_1, 0},
    {3, Key::ANSI_2, 0},
    {4, Key::ANSI_3, 0},
    {5, Key::ANSI_4, 0},
    {6, Key::ANSI_5, 0},
    {7, Key::ANSI_6, 0},
    {8, Key::ANSI_7, 0},
    {9, Key::ANSI_8, 0},
    {10, Key::ANSI_9, 0},
    {11, Key::ANSI_0, 0},
    {12, Key::ANSI_Minus, 0},
    {13, Key::ANSI_Equal, 0},
    {14, Key::Delete, 0},
    {15, Key::Tab, 0},
    {16, Key::ANSI_Q, 0},
    {17, Key::ANSI_W, 0},
    {18, Key::ANSI_E, 0},
    {19, Key::ANSI_R, 0},
    {20, Key::ANSI_T, 0},
    {21, Key::ANSI_Y, 0},
    {22, Key::ANSI_U, 0},
    {23, Key::ANSI_I, 0},
    {24, Key::ANSI_O, 0},
    {25, Key::ANSI_P, 0},
    {26, Key::ANSI_LeftBracket, 0},
    {27, Key::ANSI_RightBracket, 0},
    {28, Key::Return, 0},
    {29, Key::Control, Flag::Control},
    {30, Key::ANSI_A, 0},
    {31, Key::ANSI_S, 0},
    {32, Key::ANSI_D, 0},
    {33, Key::ANSI_F, 0},
    {34, Key::ANSI_G, 0},
    {35, Key::ANSI_H, 0},
    {36, Key::ANSI_J, 0},
    {37, Key::ANSI_K, 0},
    {38, Key::ANSI_L, 0},
    {39, Key::ANSI_Semicolon, 0},
    {40, Key::ANSI_Quote, 0},
    {41, Key::ANSI_Grave, 0},
    {42, Key::Shift, Flag::Shift},
    {43, Key::ANSI_Backslash, 0},
    {44, Key::ANSI_Z, 0},
    {45, Key::ANSI_X, 0},
    {46, Key::ANSI_C, 0},
    {47, Key::ANSI_V, 0},
    {48, Key::ANSI_B, 0},
    {49, Key::ANSI_N, 0},
    {50, Key::ANSI_M, 0},
    {51, Key::ANSI_Comma, 0},
    {52, Key::ANSI_Period, 0},
    {53, Key::ANSI_Slash, 0},
    {54, Key::RightShift, Flag::Shift},
    {55, Key::ANSI_KeypadMultiply, 0},
    {56, Key::Option, Flag::Alternate},
    {57, Key::Space, 0},
    {58, Key::CapsLock, 0},
    {59, Key::F1, 0},
    {60, Key::F2, 0},
    {61, Key::F3, 0},
    {62, Key::F4, 0},
    {63, Key::F5, 0},
    {64, Key::F6, 0},
    {65, Key::F7, 0},
    {66, Key::F8, 0},
    {67, Key::F9, 0},
    {68, Key::F10, 0},
    {69, Key::ANSI_KeypadClear, 0}, // NumLock (Ruling R16)
    {70, Key::F14, 0}, // ScrollLock (R16)
    {71, Key::ANSI_Keypad7, 0},
    {72, Key::ANSI_Keypad8, 0},
    {73, Key::ANSI_Keypad9, 0},
    {74, Key::ANSI_KeypadMinus, 0},
    {75, Key::ANSI_Keypad4, 0},
    {76, Key::ANSI_Keypad5, 0},
    {77, Key::ANSI_Keypad6, 0},
    {78, Key::ANSI_KeypadPlus, 0},
    {79, Key::ANSI_Keypad1, 0},
    {80, Key::ANSI_Keypad2, 0},
    {81, Key::ANSI_Keypad3, 0},
    {82, Key::ANSI_Keypad0, 0},
    {83, Key::ANSI_KeypadDecimal, 0},
    {86, Key::ISO_Section, 0},
    {87, Key::F11, 0},
    {88, Key::F12, 0},
    {89, Key::JIS_Underscore, 0}, // Ro (R18)
    {90, Key::JIS_Kana, 0}, // Katakana (R18)
    {96, Key::ANSI_KeypadEnter, 0},
    {97, Key::RightControl, Flag::Control},
    {98, Key::ANSI_KeypadDivide, 0},
    {99, Key::F13, 0}, // PrintScreen (R16)
    {100, Key::RightOption, Flag::Alternate},
    {102, Key::Home, 0},
    {103, Key::UpArrow, 0},
    {104, Key::PageUp, 0},
    {105, Key::LeftArrow, 0},
    {106, Key::RightArrow, 0},
    {107, Key::End, 0},
    {108, Key::DownArrow, 0},
    {109, Key::PageDown, 0},
    {110, Key::Help, 0}, // Insert: the Mac keyboard has Help in that place
    {111, Key::ForwardDelete, 0},
    {113, 0, 0, Media::Mute}, // system keys (Ruling R15)
    {114, 0, 0, Media::SoundDown},
    {115, 0, 0, Media::SoundUp},
    {119, Key::F15, 0}, // Pause (R16)
    {121, Key::JIS_KeypadComma, 0}, // keypad comma (R18)
    {125, Key::Command, Flag::Command},
    {126, Key::RightCommand, Flag::Command},
    {139, Key::ContextualMenu, 0}, // Menu (R17)
    {163, 0, 0, Media::Next},
    {164, 0, 0, Media::Play},
    {165, 0, 0, Media::Previous},
    {183, Key::F13, 0},
    {184, Key::F14, 0},
    {185, Key::F15, 0},
    {186, Key::F16, 0},
    {187, Key::F17, 0},
    {188, Key::F18, 0},
    {189, Key::F19, 0},
    {190, Key::F20, 0},
    {224, 0, 0, Media::BrightnessDown}, // WinPR cannot produce these two; a client that sends the kernel numbers can
    {225, 0, 0, Media::BrightnessUp},
};

// Sorted. Ruling R19 (what macOS has no key for): Help 138, mail 155, bookmarks 156, back 158, forward 159, Stop 166 (no NX stop key),
// homepage 172, refresh 173, F21 to F24 191 to 194, search 217.
constexpr quint32 kUnmapped[] = {138, 155, 156, 158, 159, 166, 172, 173, 191, 192, 193, 194, 217};

// The U.S. typing tables, from the spike (evidence/2026-12-08-macos-spike/server-probe/keymap.h) where they unlocked the Mac.
constexpr char kPlainChars[] = "abcdefghijklmnopqrstuvwxyz1234567890-=[]\\;',./` ";
constexpr char kShiftChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()_+{}|:\"<>?~"; // no shifted space
constexpr quint16 kUsCodes[] = {
    Key::ANSI_A, Key::ANSI_B, Key::ANSI_C, Key::ANSI_D, Key::ANSI_E, Key::ANSI_F, Key::ANSI_G, Key::ANSI_H, Key::ANSI_I,
    Key::ANSI_J, Key::ANSI_K, Key::ANSI_L, Key::ANSI_M, Key::ANSI_N, Key::ANSI_O, Key::ANSI_P, Key::ANSI_Q, Key::ANSI_R,
    Key::ANSI_S, Key::ANSI_T, Key::ANSI_U, Key::ANSI_V, Key::ANSI_W, Key::ANSI_X, Key::ANSI_Y, Key::ANSI_Z,
    Key::ANSI_1, Key::ANSI_2, Key::ANSI_3, Key::ANSI_4, Key::ANSI_5, Key::ANSI_6, Key::ANSI_7, Key::ANSI_8, Key::ANSI_9,
    Key::ANSI_0, Key::ANSI_Minus, Key::ANSI_Equal, Key::ANSI_LeftBracket, Key::ANSI_RightBracket, Key::ANSI_Backslash,
    Key::ANSI_Semicolon, Key::ANSI_Quote, Key::ANSI_Comma, Key::ANSI_Period, Key::ANSI_Slash, Key::ANSI_Grave, Key::Space};
static_assert(sizeof(kPlainChars) - 1 == std::size(kUsCodes), "plain character table and key table differ in size");
static_assert(sizeof(kShiftChars) - 1 == std::size(kUsCodes) - 1, "shifted character table and key table differ in size");
}

std::optional<MacKey> forEvdev(quint32 evdev)
{
    const auto it = std::lower_bound(std::begin(kTable), std::end(kTable), evdev, [](const Entry &entry, quint32 value) { return entry.evdev < value; });
    if (it == std::end(kTable) || it->evdev != evdev) return std::nullopt;
    return MacKey{it->code, it->modifier, it->media};
}

bool deliberatelyUnmapped(quint32 evdev)
{
    return std::binary_search(std::begin(kUnmapped), std::end(kUnmapped), evdev);
}

QList<quint32> mappedEvdev()
{
    QList<quint32> result;
    for (const Entry &entry : kTable) result.append(entry.evdev);
    return result;
}

QList<quint32> unmappedEvdev()
{
    return QList<quint32>(std::begin(kUnmapped), std::end(kUnmapped));
}

std::optional<UsCharacter> usKeyForCharacter(char32_t character)
{
    if (character < 0x20 || character > 0x7E) return std::nullopt; // also keeps strchr from matching the terminator
    const char c = char(character);
    if (const char *p = std::strchr(kPlainChars, c)) return UsCharacter{kUsCodes[p - kPlainChars], false};
    if (const char *p = std::strchr(kShiftChars, c)) return UsCharacter{kUsCodes[p - kShiftChars], true};
    return std::nullopt;
}

std::optional<MacKey> keyForControlKeysym(quint32 keysym)
{
    switch (keysym) {
    case 0xFF08: return MacKey{Key::Delete, 0}; // BackSpace
    case 0xFF09: return MacKey{Key::Tab, 0};
    case 0xFF0D: return MacKey{Key::Return, 0};
    case 0xFF1B: return MacKey{Key::Escape, 0};
    case 0xFFFF: return MacKey{Key::ForwardDelete, 0}; // Delete
    default: return std::nullopt;
    }
}

std::optional<char32_t> characterForKeysym(quint32 keysym)
{
    if ((keysym >= 0x20 && keysym <= 0x7E) || (keysym >= 0xA0 && keysym <= 0xFF)) return char32_t(keysym);
    if ((keysym & 0xFF000000u) == 0x01000000u) {
        const quint32 c = keysym & 0x00FFFFFFu;
        if (c >= 0xA0 && c <= 0x10FFFF && !(c >= 0xD800 && c <= 0xDFFF)) return char32_t(c);
    }
    return std::nullopt;
}
}
```

Add the source to the Mac worker library: in `server/mac/CMakeLists.txt` replace `target_sources(KRdpMacWorker PRIVATE VtEncoder.cpp TestPatternSource.cpp CaptureSupervisor.cpp Permissions.cpp)` (once) with `target_sources(KRdpMacWorker PRIVATE VtEncoder.cpp TestPatternSource.cpp CaptureSupervisor.cpp Permissions.cpp MacKeymap.cpp)`.

- [ ] **Step 6: Run the test on Hal to verify it passes**

Run the Linux block's configure and build, then `ctest --test-dir $W/build -R '^MacKeymapTest$' --output-on-failure` (environment as in the Linux block).
Expected: `Totals: 12 passed, 0 failed` (10 test functions plus the `initTestCase` and `cleanupTestCase` QtTest counts). If `everyKeyWinprCanProduceIsMappedOrDeliberatelyUnmapped` names an evdev number, the table and the WinPR set differ: add the number to the table or to `kUnmapped` (keeping both sorted) after deciding which with Ruling R6; do not loosen the test.

- [ ] **Step 7: Run the Linux sets, the boundary check and the Mac build**

Run "the Linux sets". Expected: unit 170/170 (169 plus this test), loopback 15/15, `platform boundary: clean`. Then sync and build on the Mac (helper `build` and `test`, or the unsigned block) and run `-R '^(MacKeymapTest|MacKeyCodesSdkTest)$'`. Expected: both pass; if `MacKeyCodesSdkTest` fails on a line, the compiler message names the macro line: correct `MacKeyCodes.def` to the SDK value and re-run (the SDK is the truth).

- [ ] **Step 8: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/MacKeyCodes.def server/mac/MacKeymap.h server/mac/MacKeymap.cpp server/mac/CMakeLists.txt \
  autotests/MacKeymapTest.cpp autotests/MacKeyCodesSdkTest.cpp autotests/MacTests.cmake autotests/CMakeLists.txt autotests/TestLabels.cmake
git commit -m "mac input: key table from evdev to macOS key codes, U.S. typing table, keysym helpers" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacKeymapTest` 10/10 on Hal and on the Mac; [ ] `MacKeyCodesSdkTest` 3/3 on the Mac (key codes, flag bits, media key types); [ ] Linux unit 170/170, loopback 15/15, boundary clean; [ ] committed; [ ] no background task left running; [ ] nothing outside the worktree and `~/dev/farside-spike/` touched.

**[Jev] step (optional, bounded judgment):** after Step 6, the table rows for the keypad, navigation and F13 to F20 keys may be spot-checked against the Carbon header by classification: for each of the 20 rows "is the Mac key named in this row the one the evdev name describes? yes/no" with the evidence being the row and the SDK constant's name. The SDK test already proves the numbers; this checks the meaning (for example that evdev 110 Insert going to Help is intended). Jev does not change the table; any "no" is reported to the controller.

---

### Task 12: The input planner, keyboard half

**Built and tested:** Hal and Mac (pure unit test). **Untested after it:** anything involving a pointer, posting, or real macOS state.

**Files:**
- Create: `server/mac/InputPlanner.h`
- Create: `server/mac/InputPlanner.cpp`
- Create: `autotests/MacInputPlannerTest.cpp`
- Modify: `server/mac/CMakeLists.txt` (one source), `autotests/MacTests.cmake`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 11's `MacKeymap::{forEvdev, usKeyForCharacter, keyForControlKeysym, characterForKeysym, Key, Flag, MacKey, UsCharacter}`; `ConsoleWorkerWire::Input` (fields `type`, `eventType`, `position`, `button`, `buttons`, `angleDelta`, `nativeScanCode` (an evdev number, 0 for text), `nativeVirtualKey` (the X keysym for text events), `text`); `KRdp::Evdev::KeyCapsLock` from `src/EvdevCodes.h`.
- Produces (namespace `KRdp`; Tasks 13, 14, 15 and 17 rely on every name and field):

```cpp
struct PlannedEvent {
    enum class Kind : quint8 { Key, Text, MouseMove, MouseDrag, MouseButton, Scroll, MediaKey };
    Kind kind = Kind::Key;
    quint64 flags = 0;          // CGEventFlags to set (modifiers held, after this event)
    // Key
    quint16 keyCode = 0;        // macOS virtual key code
    bool down = false;          // Key and MouseButton
    bool autorepeat = false;    // Key: a repeat of a key already down
    quint8 pauseAfterMs = 0;    // the poster waits this long after posting (typed-character taps)
    // Text
    QString text;               // one character, posted as a Unicode string
    // Pointer (global points)
    QPointF point;
    QPointF delta;              // MouseMove/MouseDrag: movement since the previous pointer event
    quint8 button = 0;          // MouseDrag/MouseButton: 0 left, 1 right, 2 middle, 3 back, 4 forward
    int clickState = 1;         // MouseButton: 1 single, 2 double, 3 triple
    // Scroll (pixels, CGEvent sign: positive vertical scrolls the content down)
    qint32 scrollX = 0;
    qint32 scrollY = 0;
    quint8 mediaKey = 0;        // MediaKey: NX_KEYTYPE_* (MacKeymap::Media), with `down`
    bool operator==(const PlannedEvent &) const = default;
};
struct InputContext { bool locked = false; bool usLayout = true; };
enum class Refusal : quint8 { None, UnsupportedInput, UnmappedKey, LockedNonUsLayout, LockedUnicodeText };
struct Plan { QList<PlannedEvent> events; Refusal refusal = Refusal::None; };
struct InputPlannerOptions {
    bool capsLockAsFlag = false;   // Ruling R5
    qint64 doubleClickMs = 500;    // Ruling R7
    double doubleClickDistance = 4.0;
    double pixelsPerNotch = 40.0;  // Ruling R8
};
class InputPlanner {
public:
    InputPlanner();
    explicit InputPlanner(const InputPlannerOptions &options);
    Plan plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context);
    QList<PlannedEvent> releaseAll();   // key releases, newest first; forgets everything held
    bool holdsAnything() const;
};
```

  `position` is the point in global points that `MacWorker::inject` computed; the planner never reads `input.position`. `nowMs` is any monotonic millisecond clock the caller owns (a fake in tests).

- [ ] **Step 1: Write the failing test**

Create `autotests/MacInputPlannerTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "InputPlanner.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;

namespace Media = KRdp::MacKeymap::Media;

namespace
{
Wire::Input key(quint32 evdev, bool down)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Key;
    input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
    input.nativeScanCode = evdev;
    return input;
}

/** A text key as InputHandler::unicodeKeyboardEvent sends it: no scancode, the X keysym in nativeVirtualKey. */
Wire::Input keysym(quint32 symbol, bool down = true)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Key;
    input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
    input.nativeScanCode = 0;
    input.nativeVirtualKey = symbol;
    return input;
}

constexpr InputContext Unlocked{false, true};
constexpr InputContext UnlockedOtherLayout{false, false};
constexpr InputContext LockedUs{true, true};
constexpr InputContext LockedOther{true, false};

Plan press(InputPlanner &planner, quint32 evdev, const InputContext &context = Unlocked)
{
    return planner.plan(key(evdev, true), QPointF(), 0, context);
}
Plan release(InputPlanner &planner, quint32 evdev, const InputContext &context = Unlocked)
{
    return planner.plan(key(evdev, false), QPointF(), 0, context);
}
}

class MacInputPlannerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aPressedKeyIsPostedWithItsMacCodeAndReleased()
    {
        InputPlanner planner;
        const Plan down = press(planner, 30); // KEY_A
        QVERIFY(down.refusal == Refusal::None);
        QCOMPARE(down.events.size(), 1);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::Key);
        QCOMPARE(down.events[0].keyCode, quint16(Key::ANSI_A));
        QVERIFY(down.events[0].down);
        QVERIFY(!down.events[0].autorepeat);
        QCOMPARE(down.events[0].flags, quint64(0));
        QCOMPARE(down.events[0].pauseAfterMs, quint8(0));
        QVERIFY(planner.holdsAnything());
        const Plan up = release(planner, 30);
        QCOMPARE(up.events.size(), 1);
        QCOMPARE(up.events[0].keyCode, quint16(Key::ANSI_A));
        QVERIFY(!up.events[0].down);
        QVERIFY(!planner.holdsAnything());
    }

    void modifiersAreHeldAsFlagsOnTheKeysAfterThem()
    {
        InputPlanner planner;
        const Plan win = press(planner, 125); // left Windows becomes Command
        QCOMPARE(win.events[0].keyCode, quint16(Key::Command));
        QCOMPARE(win.events[0].flags, Flag::Command); // the event that presses a modifier already carries its flag
        const Plan c = press(planner, 46); // KEY_C
        QCOMPARE(c.events[0].keyCode, quint16(Key::ANSI_C));
        QCOMPARE(c.events[0].flags, Flag::Command);
        QCOMPARE(release(planner, 46).events[0].flags, Flag::Command);
        const Plan winUp = release(planner, 125);
        QCOMPARE(winUp.events[0].keyCode, quint16(Key::Command));
        QCOMPARE(winUp.events[0].flags, quint64(0)); // and the release has already dropped it

        press(planner, 29); // Ctrl
        press(planner, 56); // Alt
        QCOMPARE(press(planner, 30).events[0].flags, Flag::Control | Flag::Alternate);
    }

    void aRepeatedPressIsAnAutoRepeatAndARepeatedModifierIsSwallowed()
    {
        InputPlanner planner;
        press(planner, 30);
        const Plan repeat = press(planner, 30);
        QCOMPARE(repeat.events.size(), 1);
        QVERIFY(repeat.events[0].down);
        QVERIFY(repeat.events[0].autorepeat);
        press(planner, 42); // Shift
        const Plan shiftAgain = press(planner, 42);
        QVERIFY(shiftAgain.events.isEmpty());
        QVERIFY(shiftAgain.refusal == Refusal::None);
        // Still one release for each key, and nothing is left afterwards.
        QCOMPARE(release(planner, 30).events.size(), 1);
        QCOMPARE(release(planner, 42).events.size(), 1);
        QVERIFY(!planner.holdsAnything());
    }

    void aReleaseOfAKeyThatWasNeverPressedIsSilent()
    {
        InputPlanner planner;
        const Plan up = release(planner, 30);
        QVERIFY(up.events.isEmpty());
        QVERIFY(up.refusal == Refusal::None);
    }

    void keysWithoutAMacEquivalentAreRefusedNotPosted()
    {
        InputPlanner planner;
        for (const quint32 evdev : {138u, 155u, 166u, 191u, 217u, 4000u, 0xFFFFFFFFu}) { // Help, mail, Stop, F21, search: no Mac key (R19)
            const Plan plan = press(planner, evdev);
            QVERIFY2(plan.events.isEmpty(), qPrintable(QString::number(evdev)));
            QVERIFY(plan.refusal == Refusal::UnmappedKey);
        }
        QVERIFY(!planner.holdsAnything());
        // No scancode and no keysym at all.
        QVERIFY(planner.plan(keysym(0), QPointF(), 0, Unlocked).refusal == Refusal::UnmappedKey);
        // A key event of a type that is neither press nor release.
        Wire::Input odd = key(30, true);
        odd.eventType = QEvent::None;
        const Plan oddPlan = planner.plan(odd, QPointF(), 0, Unlocked);
        QVERIFY(oddPlan.events.isEmpty());
        QVERIFY(oddPlan.refusal == Refusal::UnsupportedInput);
    }

    void capsLockIsPostedAsAKeyByDefault()
    {
        InputPlanner planner;
        const Plan down = press(planner, 58);
        QCOMPARE(down.events[0].keyCode, quint16(Key::CapsLock));
        QCOMPARE(down.events[0].flags, quint64(0));
        QCOMPARE(release(planner, 58).events[0].keyCode, quint16(Key::CapsLock));
    }

    void capsLockCanInsteadBeAFlagOnLaterEvents()
    {
        InputPlannerOptions options;
        options.capsLockAsFlag = true;
        InputPlanner planner(options);
        QVERIFY(press(planner, 58).events.isEmpty()); // no key is posted
        QVERIFY(release(planner, 58).events.isEmpty());
        QVERIFY(!planner.holdsAnything());
        QCOMPARE(press(planner, 30).events[0].flags, Flag::AlphaShift);
        release(planner, 30);
        press(planner, 58); // a second press turns it off again
        release(planner, 58);
        QCOMPARE(press(planner, 30).events[0].flags, quint64(0));
        // A key that repeats while Caps Lock is held toggles only once.
        press(planner, 58);
        press(planner, 58);
        release(planner, 58);
        release(planner, 30);
        QCOMPARE(press(planner, 30).events[0].flags, Flag::AlphaShift);
    }

    void asciiTextOnAUsLayoutIsTypedAsKeyTapsWithShiftWhenNeeded()
    {
        InputPlanner planner;
        const Plan lower = planner.plan(keysym('a'), QPointF(), 0, Unlocked);
        QCOMPARE(lower.events.size(), 2);
        QCOMPARE(lower.events[0].keyCode, quint16(Key::ANSI_A));
        QVERIFY(lower.events[0].down);
        QCOMPARE(lower.events[0].flags, quint64(0));
        QCOMPARE(lower.events[0].pauseAfterMs, quint8(20));
        QCOMPARE(lower.events[1].keyCode, quint16(Key::ANSI_A));
        QVERIFY(!lower.events[1].down);
        QCOMPARE(lower.events[1].pauseAfterMs, quint8(10));

        const Plan upper = planner.plan(keysym('A'), QPointF(), 0, Unlocked);
        QCOMPARE(upper.events.size(), 4);
        QCOMPARE(upper.events[0].keyCode, quint16(Key::Shift));
        QVERIFY(upper.events[0].down);
        QCOMPARE(upper.events[0].flags, Flag::Shift);
        QCOMPARE(upper.events[1].keyCode, quint16(Key::ANSI_A));
        QVERIFY(upper.events[1].down);
        QCOMPARE(upper.events[1].flags, Flag::Shift);
        QCOMPARE(upper.events[2].keyCode, quint16(Key::ANSI_A));
        QVERIFY(!upper.events[2].down);
        QCOMPARE(upper.events[2].flags, Flag::Shift);
        QCOMPARE(upper.events[3].keyCode, quint16(Key::Shift));
        QVERIFY(!upper.events[3].down);
        QCOMPARE(upper.events[3].flags, quint64(0));
        QVERIFY(!planner.holdsAnything()); // a tap holds nothing: its release is already in the plan

        const Plan bang = planner.plan(keysym('!'), QPointF(), 0, Unlocked);
        QCOMPARE(bang.events[1].keyCode, quint16(Key::ANSI_1));
        QCOMPARE(bang.events[1].flags, Flag::Shift);
    }

    void controlKeysymsAreKeyTapsOnAnyLayout()
    {
        InputPlanner planner;
        const Plan enter = planner.plan(keysym(0xFF0D), QPointF(), 0, UnlockedOtherLayout);
        QCOMPARE(enter.events.size(), 2);
        QCOMPARE(enter.events[0].keyCode, quint16(Key::Return));
        QCOMPARE(planner.plan(keysym(0xFF08), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::Delete));
        QCOMPARE(planner.plan(keysym(0xFF1B), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::Escape));
        QCOMPARE(planner.plan(keysym(0xFF09), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::Tab));
        QCOMPARE(planner.plan(keysym(0xFFFF), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::ForwardDelete));
    }

    void textThatHasNoUsKeyIsPostedAsAUnicodeStringWhenUnlocked()
    {
        InputPlanner planner;
        const Plan accent = planner.plan(keysym(0xE9), QPointF(), 0, Unlocked); // e with acute
        QCOMPARE(accent.events.size(), 1);
        QVERIFY(accent.events[0].kind == PlannedEvent::Kind::Text);
        QCOMPARE(accent.events[0].text, QString::fromUcs4(U"é"));
        const Plan euro = planner.plan(keysym(0x010020AC), QPointF(), 0, Unlocked);
        QCOMPARE(euro.events[0].text, QString::fromUcs4(U"€"));
        const Plan beyondBmp = planner.plan(keysym(0x0101F600), QPointF(), 0, Unlocked);
        QCOMPARE(beyondBmp.events[0].text.size(), 2); // a surrogate pair is one character
        // On a layout that is not U.S., even ASCII is typed as the character, not as a U.S. key.
        const Plan other = planner.plan(keysym('a'), QPointF(), 0, UnlockedOtherLayout);
        QVERIFY(other.events[0].kind == PlannedEvent::Kind::Text);
        QCOMPARE(other.events[0].text, QStringLiteral("a"));
    }

    void aTextReleaseAndAnUnknownKeysymCarryNothing()
    {
        InputPlanner planner;
        const Plan up = planner.plan(keysym('a', false), QPointF(), 0, Unlocked);
        QVERIFY(up.events.isEmpty());
        QVERIFY(up.refusal == Refusal::None);
        const Plan function = planner.plan(keysym(0xFF51), QPointF(), 0, Unlocked); // Left keysym: not text
        QVERIFY(function.events.isEmpty());
        QVERIFY(function.refusal == Refusal::UnmappedKey);
    }

    void lockedScreenOnANonUsLayoutRefusesPressesButNotReleases()
    {
        InputPlanner planner;
        press(planner, 30, Unlocked); // held before the lock screen came up
        press(planner, 125, Unlocked);
        const Plan refused = press(planner, 31, LockedOther);
        QVERIFY(refused.events.isEmpty());
        QVERIFY(refused.refusal == Refusal::LockedNonUsLayout);
        QVERIFY(planner.plan(keysym('a'), QPointF(), 0, LockedOther).refusal == Refusal::LockedNonUsLayout);
        QVERIFY(planner.plan(keysym(0xFF0D), QPointF(), 0, LockedOther).refusal == Refusal::LockedNonUsLayout);
        // The key that is already down is still released, and so is the modifier.
        QCOMPARE(release(planner, 30, LockedOther).events.size(), 1);
        QCOMPARE(release(planner, 125, LockedOther).events.size(), 1);
        // The refused key left nothing behind, and its release is silent.
        QVERIFY(!planner.holdsAnything());
        QVERIFY(release(planner, 31, LockedOther).events.isEmpty());
        // A repeat of a key that is already down is not a new press: it goes through.
        press(planner, 30, Unlocked);
        QCOMPARE(press(planner, 30, LockedOther).events.size(), 1);
    }

    void lockedScreenOnAUsLayoutTypesAsciiAndRefusesUnicode()
    {
        InputPlanner planner;
        QCOMPARE(press(planner, 30, LockedUs).events.size(), 1);
        release(planner, 30, LockedUs);
        QCOMPARE(planner.plan(keysym('Q'), QPointF(), 0, LockedUs).events.size(), 4);
        const Plan unicode = planner.plan(keysym(0xE9), QPointF(), 0, LockedUs);
        QVERIFY(unicode.events.isEmpty());
        QVERIFY(unicode.refusal == Refusal::LockedUnicodeText);
        QCOMPARE(planner.plan(keysym(0xFF0D), QPointF(), 0, LockedUs).events.size(), 2); // Return
    }

    void releaseAllReleasesKeysNewestFirstWithShrinkingFlags()
    {
        InputPlanner planner;
        press(planner, 29); // Ctrl
        press(planner, 42); // Shift
        press(planner, 30); // A
        const QList<PlannedEvent> released = planner.releaseAll();
        QCOMPARE(released.size(), 3);
        QCOMPARE(released[0].keyCode, quint16(Key::ANSI_A));
        QCOMPARE(released[0].flags, Flag::Control | Flag::Shift);
        QCOMPARE(released[1].keyCode, quint16(Key::Shift));
        QCOMPARE(released[1].flags, Flag::Control);
        QCOMPARE(released[2].keyCode, quint16(Key::Control));
        QCOMPARE(released[2].flags, quint64(0));
        for (const PlannedEvent &event : released) QVERIFY(!event.down);
        QVERIFY(!planner.holdsAnything());
        QVERIFY(planner.releaseAll().isEmpty()); // idempotent
        // After a release the same key can be pressed again as a fresh press, not as a repeat.
        QVERIFY(!press(planner, 30).events[0].autorepeat);
    }

    void lockKeysMenuAndJisKeysAreTypedAsTheirStandIns()
    {
        InputPlanner planner;
        const struct {
            quint32 evdev;
            quint16 code;
        } rows[] = {{69, Key::ANSI_KeypadClear}, {70, Key::F14}, {99, Key::F13}, {119, Key::F15}, {139, Key::ContextualMenu},
                    {89, Key::JIS_Underscore}, {90, Key::JIS_Kana}, {121, Key::JIS_KeypadComma}};
        for (const auto &row : rows) {
            const Plan down = press(planner, row.evdev);
            QVERIFY(down.refusal == Refusal::None);
            QCOMPARE(down.events.size(), 1);
            QVERIFY(down.events[0].kind == PlannedEvent::Kind::Key);
            QCOMPARE(down.events[0].keyCode, row.code);
            QCOMPARE(down.events[0].flags, quint64(0));
            QCOMPARE(release(planner, row.evdev).events[0].keyCode, row.code);
        }
        QVERIFY(!planner.holdsAnything());
    }

    void mediaKeysArePostedAsSystemKeysAndARepeatIsAFreshPress()
    {
        InputPlanner planner;
        const Plan down = press(planner, 114); // volume down
        QCOMPARE(down.events.size(), 1);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::MediaKey);
        QCOMPARE(down.events[0].mediaKey, Media::SoundDown);
        QVERIFY(down.events[0].down);
        QVERIFY(planner.holdsAnything());
        const Plan repeat = press(planner, 114); // the client repeats the held key
        QCOMPARE(repeat.events.size(), 1);
        QVERIFY(repeat.events[0].kind == PlannedEvent::Kind::MediaKey);
        QVERIFY(repeat.events[0].down);
        QVERIFY(!repeat.events[0].autorepeat);
        const Plan up = release(planner, 114);
        QCOMPARE(up.events.size(), 1);
        QVERIFY(up.events[0].kind == PlannedEvent::Kind::MediaKey);
        QCOMPARE(up.events[0].mediaKey, Media::SoundDown);
        QVERIFY(!up.events[0].down);
        QVERIFY(!planner.holdsAnything());
        QCOMPARE(press(planner, 113).events[0].mediaKey, Media::Mute);
        QCOMPARE(press(planner, 164).events[0].mediaKey, Media::Play);
    }

    void mediaKeysIgnoreTheNonUsLockRefusalButTypingKeysDoNot()
    {
        InputPlanner planner;
        QCOMPARE(press(planner, 115, LockedOther).events.size(), 1); // volume up (Ruling R20)
        QVERIFY(press(planner, 30, LockedOther).refusal == Refusal::LockedNonUsLayout);
        QCOMPARE(release(planner, 115, LockedOther).events.size(), 1);
    }

    void releaseAllReleasesAHeldMediaKeyAsASystemKey()
    {
        InputPlanner planner;
        press(planner, 29); // Control
        press(planner, 164); // play/pause
        const QList<PlannedEvent> released = planner.releaseAll();
        QCOMPARE(released.size(), 2);
        QVERIFY(released[0].kind == PlannedEvent::Kind::MediaKey);
        QCOMPARE(released[0].mediaKey, Media::Play);
        QVERIFY(!released[0].down);
        QCOMPARE(released[0].flags, Flag::Control);
        QCOMPARE(released[1].keyCode, quint16(Key::Control));
        QVERIFY(!planner.holdsAnything());
    }

    void relativePointerInputIsRefused()
    {
        InputPlanner planner;
        Wire::Input input;
        input.type = Wire::Input::Type::RelativePointer;
        input.eventType = QEvent::MouseMove;
        const Plan plan = planner.plan(input, QPointF(1, 1), 0, Unlocked);
        QVERIFY(plan.events.isEmpty());
        QVERIFY(plan.refusal == Refusal::UnsupportedInput);
    }
};

QTEST_GUILESS_MAIN(MacInputPlannerTest)
#include "MacInputPlannerTest.moc"
```

- [ ] **Step 2: Register the test; run it to see it fail**

`autotests/CMakeLists.txt`: directly after the `MacKeymapTest` block added in Task 11 (it ends with `set_tests_properties(MacKeymapTest PROPERTIES TIMEOUT 60)`, which occurs once) insert:

```cmake

add_executable(MacInputPlannerTest MacInputPlannerTest.cpp ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp ${CMAKE_SOURCE_DIR}/server/mac/InputPlanner.cpp)
target_include_directories(MacInputPlannerTest PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/server ${CMAKE_SOURCE_DIR}/server/mac)
target_link_libraries(MacInputPlannerTest PRIVATE Qt6::Test Qt6::Core Qt6::Gui)
add_test(NAME MacInputPlannerTest COMMAND MacInputPlannerTest)
set_tests_properties(MacInputPlannerTest PROPERTIES TIMEOUT 60)
```

`autotests/MacTests.cmake`: append `krdp_mac_test(MacInputPlannerTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp ${CMAKE_SOURCE_DIR}/server/mac/InputPlanner.cpp LINK Qt6::Gui)`.

`autotests/TestLabels.cmake`: replace `MacOwnerGateTest MacKeymapTest MacKeyCodesSdkTest` (occurs once after Task 11) with `MacOwnerGateTest MacKeymapTest MacKeyCodesSdkTest MacInputPlannerTest`.

Build on Hal. Expected: FAIL to compile ("InputPlanner.h: No such file").

- [ ] **Step 3: Write the header**

Create `server/mac/InputPlanner.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QList>
#include <QPointF>
#include <QString>

#include "ConsoleWorkerWire.h"
#include "MacKeymap.h"

namespace KRdp
{
/** One thing to post to the Mac. Plain data: the planner makes them, the poster (CGEvent, or a recorder in tests) posts them. */
struct PlannedEvent {
    enum class Kind : quint8 {
        Key, ///< a key down or up (keyCode, down, autorepeat)
        Text, ///< one character as a Unicode string, posted as a down and an up
        MouseMove, ///< pointer moved with no button held
        MouseDrag, ///< pointer moved with `button` held
        MouseButton, ///< `button` goes down or up
        Scroll, ///< pixels
        MediaKey, ///< a system key (volume, play, ...): an NX system-defined event, with mediaKey and down (Ruling R15)
    };
    Kind kind = Kind::Key;
    quint64 flags = 0; ///< CGEventFlags to set: the modifiers held after this event
    quint16 keyCode = 0; ///< Key: macOS virtual key code
    bool down = false; ///< Key and MouseButton
    bool autorepeat = false; ///< Key: the client repeats a key that is already down
    quint8 pauseAfterMs = 0; ///< the poster waits this long after posting (typed-character taps)
    QString text; ///< Text
    QPointF point; ///< pointer events: global points
    QPointF delta; ///< MouseMove/MouseDrag: movement since the previous pointer event
    quint8 button = 0; ///< MouseDrag/MouseButton: 0 left, 1 right, 2 middle, 3 back, 4 forward
    int clickState = 1; ///< MouseButton: 1 single, 2 double, 3 triple click
    qint32 scrollX = 0; ///< Scroll: pixels, CGEvent sign
    qint32 scrollY = 0; ///< Scroll: pixels, CGEvent sign (positive scrolls the content down)
    quint8 mediaKey = 0; ///< MediaKey: NX_KEYTYPE_* (MacKeymap::Media)
    bool operator==(const PlannedEvent &) const = default;
};

/** What the Mac is doing right now, read by the sink for every key event. */
struct InputContext {
    bool locked = false; ///< the lock screen is up
    bool usLayout = true; ///< the current keyboard layout is U.S. or ABC
};

/** Why an input produced no event (the sink logs it, never with the input itself). */
enum class Refusal : quint8 {
    None,
    UnsupportedInput, ///< relative pointer, an unknown event type, a button the Mac has no number for, a position that is not a number
    UnmappedKey, ///< a key the table has no Mac key for, or a keysym that is no character
    LockedNonUsLayout, ///< a key press while the Mac is locked and the layout is not U.S. (Decision D4 of plan 2b)
    LockedUnicodeText, ///< text with no U.S. key while the Mac is locked
};

struct Plan {
    QList<PlannedEvent> events;
    Refusal refusal = Refusal::None;
};

struct InputPlannerOptions {
    bool capsLockAsFlag = false; ///< Ruling R5: false posts Caps Lock as a key
    qint64 doubleClickMs = 500; ///< Ruling R7
    double doubleClickDistance = 4.0; ///< points
    double pixelsPerNotch = 40.0; ///< Ruling R8: pixels scrolled for one 120-unit wheel notch
};

/**
 * Turns the client's input into events for the Mac and remembers what is held, so a release can always be made up.
 * Pure: no Apple header, no clock of its own, no log. Not thread safe (the worker uses it on its main thread).
 */
class InputPlanner
{
public:
    InputPlanner();
    explicit InputPlanner(const InputPlannerOptions &options);

    /**
     * \a position is where a Mouse or Wheel input is, in the screen's global points (MacWorker::inject computed it); keys ignore it.
     * \a nowMs is a monotonic millisecond clock (click counting); \a context is read by the caller once per key event.
     */
    Plan plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context);

    /** Everything still held, released: keys newest first with the modifier flags shrinking. Forgets it all. */
    QList<PlannedEvent> releaseAll();
    bool holdsAnything() const;

private:
    struct HeldKey {
        quint32 evdev;
        quint16 code;
        quint64 modifier;
        quint8 media; ///< MacKeymap::Media::None for an ordinary key
    };

    Plan planKey(const ConsoleWorkerWire::Input &input, const InputContext &context);
    Plan planText(const ConsoleWorkerWire::Input &input, const InputContext &context);
    QList<PlannedEvent> tap(const MacKeymap::UsCharacter &character) const;
    quint64 heldFlags() const;
    PlannedEvent eventFor(const HeldKey &key, bool down) const; ///< the event of a held key (ordinary or system key), flags as held right now

    InputPlannerOptions m_options;
    QList<HeldKey> m_keys; ///< in press order
    bool m_capsOn = false; ///< capsLockAsFlag: the flag state
    bool m_capsDown = false; ///< capsLockAsFlag: the key is down (a repeat must not toggle again)
};
}
```

- [ ] **Step 4: Write the implementation**

Create `server/mac/InputPlanner.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "InputPlanner.h"

#include <algorithm>

#include "EvdevCodes.h"

namespace KRdp
{
namespace
{
using Type = ConsoleWorkerWire::Input::Type;

// Typed characters are posted with the pauses that worked at the lock screen in the spike (Ruling R11).
constexpr quint8 TapDownPauseMs = 20;
constexpr quint8 TapPauseMs = 10;

Plan planOf(QList<PlannedEvent> events)
{
    Plan plan;
    plan.events = std::move(events);
    return plan;
}

Plan refuse(Refusal refusal)
{
    Plan plan;
    plan.refusal = refusal;
    return plan;
}

PlannedEvent keyEvent(quint16 code, bool down, quint64 flags, quint8 pauseAfterMs = 0)
{
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Key;
    event.keyCode = code;
    event.down = down;
    event.flags = flags;
    event.pauseAfterMs = pauseAfterMs;
    return event;
}
}

InputPlanner::InputPlanner() = default;

InputPlanner::InputPlanner(const InputPlannerOptions &options)
    : m_options(options)
{
}

Plan InputPlanner::plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context)
{
    Q_UNUSED(position)
    Q_UNUSED(nowMs)
    switch (input.type) {
    case Type::Key:
        return input.nativeScanCode != 0 ? planKey(input, context) : planText(input, context);
    case Type::Mouse:
    case Type::Wheel:
    case Type::RelativePointer:
        break; // pointer input is planned from the next task on; relative pointer is never supported (Ruling R3)
    }
    return refuse(Refusal::UnsupportedInput);
}

quint64 InputPlanner::heldFlags() const
{
    quint64 flags = m_capsOn ? MacKeymap::Flag::AlphaShift : 0;
    for (const HeldKey &held : m_keys) flags |= held.modifier;
    return flags;
}

Plan InputPlanner::planKey(const ConsoleWorkerWire::Input &input, const InputContext &context)
{
    if (input.eventType != QEvent::KeyPress && input.eventType != QEvent::KeyRelease) return refuse(Refusal::UnsupportedInput);
    const bool down = input.eventType == QEvent::KeyPress;
    const quint32 evdev = input.nativeScanCode;
    const auto held = std::find_if(m_keys.begin(), m_keys.end(), [evdev](const HeldKey &key) { return key.evdev == evdev; });

    if (evdev == Evdev::KeyCapsLock && m_options.capsLockAsFlag) {
        if (down && !m_capsDown) m_capsOn = !m_capsOn;
        m_capsDown = down;
        return {};
    }
    if (!down) {
        if (held == m_keys.end()) return {}; // a release of a key this planner never pressed (refused, or pressed before control began)
        const HeldKey gone = *held;
        m_keys.erase(held);
        return planOf({eventFor(gone, false)}); // flags after the removal: a released modifier has already dropped its bit
    }
    const auto mapped = MacKeymap::forEvdev(evdev);
    if (!mapped) return refuse(Refusal::UnmappedKey);
    if (held != m_keys.end()) { // the client repeats a key it holds
        if (mapped->modifier != 0) return {}; // a held modifier repeating changes nothing
        PlannedEvent repeat = eventFor(*held, true);
        repeat.autorepeat = !mapped->isMedia(); // a held volume key is a fresh press each time (Ruling R15)
        return planOf({repeat});
    }
    if (context.locked && !context.usLayout && !mapped->isMedia()) return refuse(Refusal::LockedNonUsLayout); // R20: media keys are not typing
    m_keys.append({evdev, mapped->code, mapped->modifier, mapped->media});
    return planOf({eventFor(m_keys.last(), true)}); // heldFlags() already includes this key's own modifier bit
}

PlannedEvent InputPlanner::eventFor(const HeldKey &key, bool down) const
{
    if (key.media == MacKeymap::Media::None) return keyEvent(key.code, down, heldFlags());
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::MediaKey;
    event.mediaKey = key.media;
    event.down = down;
    event.flags = heldFlags();
    return event;
}

QList<PlannedEvent> InputPlanner::tap(const MacKeymap::UsCharacter &character) const
{
    const quint64 base = heldFlags();
    const quint64 flags = character.shift ? (base | MacKeymap::Flag::Shift) : base;
    QList<PlannedEvent> events;
    if (character.shift) events.append(keyEvent(MacKeymap::Key::Shift, true, flags, TapPauseMs));
    events.append(keyEvent(character.code, true, flags, TapDownPauseMs));
    events.append(keyEvent(character.code, false, flags, TapPauseMs));
    if (character.shift) events.append(keyEvent(MacKeymap::Key::Shift, false, base));
    return events;
}

Plan InputPlanner::planText(const ConsoleWorkerWire::Input &input, const InputContext &context)
{
    if (input.eventType == QEvent::KeyRelease) return {}; // text is a tap: its press already carried everything
    if (input.eventType != QEvent::KeyPress) return refuse(Refusal::UnsupportedInput);
    const quint32 symbol = input.nativeVirtualKey;
    if (const auto control = MacKeymap::keyForControlKeysym(symbol)) {
        if (context.locked && !context.usLayout) return refuse(Refusal::LockedNonUsLayout);
        return planOf(tap({control->code, false}));
    }
    const auto character = MacKeymap::characterForKeysym(symbol);
    if (!character) return refuse(Refusal::UnmappedKey);
    if (context.locked && !context.usLayout) return refuse(Refusal::LockedNonUsLayout);
    if (context.usLayout) {
        if (const auto usKey = MacKeymap::usKeyForCharacter(*character)) return planOf(tap(*usKey)); // Ruling R4
    }
    if (context.locked) return refuse(Refusal::LockedUnicodeText); // a Unicode string into the secure field is unproven
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Text;
    event.down = true;
    event.flags = heldFlags();
    event.text = QString::fromUcs4(&*character, 1);
    return planOf({event});
}

QList<PlannedEvent> InputPlanner::releaseAll()
{
    QList<PlannedEvent> events;
    while (!m_keys.isEmpty()) {
        const HeldKey held = m_keys.takeLast();
        events.append(eventFor(held, false)); // flags after the removal: a released modifier drops its bit
    }
    m_capsDown = false;
    return events;
}

bool InputPlanner::holdsAnything() const
{
    return !m_keys.isEmpty();
}
}
```

Add the source to the Mac worker library: in `server/mac/CMakeLists.txt` replace `CaptureSupervisor.cpp Permissions.cpp MacKeymap.cpp)` (occurs once after Task 11) with `CaptureSupervisor.cpp Permissions.cpp MacKeymap.cpp InputPlanner.cpp)`.

- [ ] **Step 5: Run the tests on Hal to verify they pass**

Rebuild and run `ctest --test-dir $W/build -R '^MacInputPlannerTest$' --output-on-failure` (Linux environment).
Expected: `Totals: 21 passed, 0 failed` (19 test functions + 2). A failure of `modifiersAreHeldAsFlagsOnTheKeysAfterThem` on the Command flag value means `heldFlags()` is not computed after the append (check the order in `planKey`).

- [ ] **Step 6: Run the Linux sets, the boundary check and the Mac test**

"The Linux sets": unit 171/171, loopback 15/15, boundary clean. Sync to the Mac, build, run `-R '^MacInputPlannerTest$'` (helper `test` or the unsigned block). Expected: pass.

- [ ] **Step 7: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/InputPlanner.h server/mac/InputPlanner.cpp server/mac/CMakeLists.txt \
  autotests/MacInputPlannerTest.cpp autotests/MacTests.cmake autotests/CMakeLists.txt autotests/TestLabels.cmake
git commit -m "mac input: planner for keys, modifier flags, typed text and the lock-screen policy" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacInputPlannerTest` 19/19 on Hal and the Mac; [ ] Linux unit 171/171, loopback 15/15, boundary clean; [ ] committed; [ ] no background task left running.

---

### Task 13: The input planner, pointer half

**Built and tested:** Hal and Mac (pure unit test). **Untested after it:** the real sign and speed of scrolling, real click counting by apps (live B3, B4).

**Files:**
- Modify: `server/mac/InputPlanner.h`, `server/mac/InputPlanner.cpp`
- Modify: `autotests/MacInputPlannerTest.cpp`

**Interfaces:**
- Consumes: Task 12's `InputPlanner`, `PlannedEvent`, `Plan`, `Refusal`, `InputPlannerOptions` (exactly as defined there); `ConsoleWorkerWire::Input` with `type` Mouse (`eventType` `MouseMove`, `MouseButtonPress`, `MouseButtonRelease`; `button` a `Qt::MouseButton`) or Wheel (`eventType` `QEvent::Wheel`, `angleDelta` where positive y means "scroll down" and positive x means "scroll right", 120 units per notch).
- Produces: `InputPlanner::plan` now plans Mouse and Wheel: `MouseMove`/`MouseDrag` events carry `point` and `delta`; `MouseButton` events carry `button` (0 left, 1 right, 2 middle, 3 back, 4 forward), `down`, `clickState`; `Scroll` events carry `scrollX`, `scrollY` (CGEvent sign: the planner negates the wire values) and `point`. `releaseAll()` now returns button releases first, then key releases; `holdsAnything()` includes buttons. Every pointer event carries the held modifier flags in `flags`.

- [ ] **Step 1: Write the failing tests**

In `autotests/MacInputPlannerTest.cpp` add these helpers inside the anonymous namespace, directly after the definition of `release` (anchor: the line `Plan release(InputPlanner &planner, quint32 evdev, const InputContext &context = Unlocked)` through its closing brace; insert after that closing brace):

```cpp

Wire::Input mouse(QEvent::Type type, Qt::MouseButton button = Qt::NoButton)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Mouse;
    input.eventType = type;
    input.button = button;
    return input;
}

Wire::Input wheel(int x, int y)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Wheel;
    input.eventType = QEvent::Wheel;
    input.angleDelta = QPoint(x, y);
    return input;
}

Plan move(InputPlanner &planner, double x, double y, qint64 now = 0)
{
    return planner.plan(mouse(QEvent::MouseMove), QPointF(x, y), now, Unlocked);
}
Plan buttonDown(InputPlanner &planner, Qt::MouseButton button, double x, double y, qint64 now = 0)
{
    return planner.plan(mouse(QEvent::MouseButtonPress, button), QPointF(x, y), now, Unlocked);
}
Plan buttonUp(InputPlanner &planner, Qt::MouseButton button, double x, double y, qint64 now = 0)
{
    return planner.plan(mouse(QEvent::MouseButtonRelease, button), QPointF(x, y), now, Unlocked);
}
```

Then replace `};\n\nQTEST_GUILESS_MAIN(MacInputPlannerTest)` (the closing of the class and the main line, which occur once together) with the following slots followed by that same closing text:

```cpp

    void aMoveWithNoButtonIsAMouseMoveWithItsDelta()
    {
        InputPlanner planner;
        const Plan first = move(planner, 100, 50);
        QCOMPARE(first.events.size(), 1);
        QVERIFY(first.events[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(first.events[0].point, QPointF(100, 50));
        QCOMPARE(first.events[0].delta, QPointF(0, 0)); // nothing to measure against yet
        const Plan second = move(planner, 103, 48);
        QCOMPARE(second.events[0].delta, QPointF(3, -2));
        QVERIFY(second.refusal == Refusal::None);
    }

    void aPressAtANewPlaceMovesThereFirstAndAMoveWithTheButtonHeldIsADrag()
    {
        InputPlanner planner;
        const Plan down = buttonDown(planner, Qt::LeftButton, 10, 10);
        QCOMPARE(down.events.size(), 2);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::MouseMove); // the pointer is not there yet
        QCOMPARE(down.events[0].point, QPointF(10, 10));
        QVERIFY(down.events[1].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(down.events[1].down);
        QCOMPARE(down.events[1].button, quint8(0));
        QCOMPARE(down.events[1].clickState, 1);
        QCOMPARE(down.events[1].point, QPointF(10, 10));
        const Plan drag = move(planner, 20, 30);
        QVERIFY(drag.events[0].kind == PlannedEvent::Kind::MouseDrag);
        QCOMPARE(drag.events[0].button, quint8(0));
        QCOMPARE(drag.events[0].delta, QPointF(10, 20));
        // The release is at the last position: no extra move.
        const Plan up = buttonUp(planner, Qt::LeftButton, 20, 30);
        QCOMPARE(up.events.size(), 1);
        QVERIFY(up.events[0].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(!up.events[0].down);
        // Afterwards moves are plain moves again.
        QVERIFY(move(planner, 21, 31).events[0].kind == PlannedEvent::Kind::MouseMove);
        // A press where the pointer already is needs no move.
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 21, 31).events.size(), 1);
    }

    void aReleaseAwayFromTheLastMoveDragsThereFirst()
    {
        InputPlanner planner;
        buttonDown(planner, Qt::LeftButton, 10, 10);
        const Plan up = buttonUp(planner, Qt::LeftButton, 40, 40);
        QCOMPARE(up.events.size(), 2);
        QVERIFY(up.events[0].kind == PlannedEvent::Kind::MouseDrag);
        QCOMPARE(up.events[0].point, QPointF(40, 40));
        QVERIFY(up.events[1].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(!up.events[1].down);
    }

    void everyButtonTheMacKnowsHasItsNumber()
    {
        InputPlanner planner;
        const struct {
            Qt::MouseButton qt;
            quint8 number;
        } rows[] = {{Qt::LeftButton, 0}, {Qt::RightButton, 1}, {Qt::MiddleButton, 2}, {Qt::BackButton, 3}, {Qt::ForwardButton, 4}};
        for (const auto &row : rows) {
            const Plan down = buttonDown(planner, row.qt, 5, 5);
            QCOMPARE(down.events.last().button, row.number);
            QVERIFY(buttonUp(planner, row.qt, 5, 5).events.last().button == row.number);
        }
        const Plan other = buttonDown(planner, Qt::ExtraButton5, 5, 5);
        QVERIFY(other.events.isEmpty());
        QVERIFY(other.refusal == Refusal::UnsupportedInput);
        QVERIFY(buttonDown(planner, Qt::NoButton, 5, 5).refusal == Refusal::UnsupportedInput);
        // Moving with a right button held drags the right button.
        buttonDown(planner, Qt::RightButton, 5, 5);
        QCOMPARE(move(planner, 9, 9).events[0].button, quint8(1));
    }

    void clicksInARowCountUpToThreeThenStartOver()
    {
        InputPlanner planner;
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 100, 0).events.last().clickState, 1);
        buttonUp(planner, Qt::LeftButton, 100, 100, 50);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 101, 100, 300).events.last().clickState, 2); // within 500 ms and 4 points
        buttonUp(planner, Qt::LeftButton, 101, 100, 350);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 101, 550).events.last().clickState, 3);
        buttonUp(planner, Qt::LeftButton, 100, 101, 600);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 100, 800).events.last().clickState, 1); // a fourth click starts over
        buttonUp(planner, Qt::LeftButton, 100, 100, 850);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 100, 1400).events.last().clickState, 1); // 600 ms later: too slow
        buttonUp(planner, Qt::LeftButton, 100, 100, 1450);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 140, 100, 1500).events.last().clickState, 1); // too far
        buttonUp(planner, Qt::LeftButton, 140, 100, 1550);
        QCOMPARE(buttonDown(planner, Qt::RightButton, 140, 100, 1600).events.last().clickState, 1); // another button
    }

    void theReleaseKeepsTheClickStateOfItsPress()
    {
        InputPlanner planner;
        buttonDown(planner, Qt::LeftButton, 100, 100, 0);
        buttonUp(planner, Qt::LeftButton, 100, 100, 10);
        buttonDown(planner, Qt::LeftButton, 100, 100, 100);
        QCOMPARE(buttonUp(planner, Qt::LeftButton, 100, 100, 110).events.last().clickState, 2);
    }

    void aDuplicatePressAndAStrayReleaseAreSilent()
    {
        InputPlanner planner;
        const Plan stray = buttonUp(planner, Qt::LeftButton, 5, 5);
        QVERIFY(stray.events.isEmpty());
        QVERIFY(stray.refusal == Refusal::None);
        buttonDown(planner, Qt::LeftButton, 5, 5);
        const Plan duplicate = buttonDown(planner, Qt::LeftButton, 5, 5);
        QVERIFY(duplicate.events.isEmpty());
        QVERIFY(duplicate.refusal == Refusal::None);
        QCOMPARE(buttonUp(planner, Qt::LeftButton, 5, 5).events.size(), 1);
        QVERIFY(!planner.holdsAnything());
    }

    void pointerEventsCarryTheModifiersThatAreHeld()
    {
        InputPlanner planner;
        press(planner, 125); // Windows key: Command
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 5, 5).events.last().flags, Flag::Command);
        QCOMPARE(move(planner, 6, 6).events[0].flags, Flag::Command);
        QCOMPARE(buttonUp(planner, Qt::LeftButton, 6, 6).events.last().flags, Flag::Command);
        release(planner, 125);
        QCOMPARE(move(planner, 7, 7).events[0].flags, quint64(0));
    }

    void wheelPixelsAreScaledAndTheSignIsFlippedForTheMac()
    {
        InputPlanner planner;
        const Plan down = planner.plan(wheel(0, 120), QPointF(50, 60), 0, Unlocked); // the client scrolled down one notch
        QCOMPARE(down.events.size(), 1);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::Scroll);
        QCOMPARE(down.events[0].scrollY, -40); // CGEvent: negative scrolls the content up, which is what scrolling down does
        QCOMPARE(down.events[0].scrollX, 0);
        QCOMPARE(down.events[0].point, QPointF(50, 60));
        QCOMPARE(planner.plan(wheel(0, -240), QPointF(), 0, Unlocked).events[0].scrollY, 80);
        QCOMPARE(planner.plan(wheel(120, 0), QPointF(), 0, Unlocked).events[0].scrollX, -40); // right
        QCOMPARE(planner.plan(wheel(-120, 0), QPointF(), 0, Unlocked).events[0].scrollX, 40);
        const Plan both = planner.plan(wheel(120, 120), QPointF(), 0, Unlocked);
        QCOMPARE(both.events[0].scrollX, -40);
        QCOMPARE(both.events[0].scrollY, -40);
    }

    void smallWheelStepsAccumulateInsteadOfBeingLost()
    {
        InputPlannerOptions options;
        options.pixelsPerNotch = 60.0; // one wire unit is exactly half a pixel
        InputPlanner planner(options);
        QVERIFY(planner.plan(wheel(0, 1), QPointF(), 0, Unlocked).events.isEmpty());
        const Plan second = planner.plan(wheel(0, 1), QPointF(), 0, Unlocked);
        QCOMPARE(second.events.size(), 1);
        QCOMPARE(second.events[0].scrollY, -1);
        QVERIFY(planner.plan(wheel(0, 1), QPointF(), 0, Unlocked).events.isEmpty()); // the remainder starts again at half
    }

    void wheelEventsCarryHeldModifiers()
    {
        InputPlanner planner;
        press(planner, 29); // Ctrl: zoom in many apps
        QCOMPARE(planner.plan(wheel(0, 120), QPointF(), 0, Unlocked).events[0].flags, Flag::Control);
    }

    void nonsenseWheelIsClampedAndANonFinitePositionIsRefused()
    {
        InputPlanner planner;
        const Plan huge = planner.plan(wheel(INT_MIN, INT_MAX), QPointF(), 0, Unlocked);
        QCOMPARE(huge.events[0].scrollY, -800); // at most 20 notches of 40 pixels in one record
        QCOMPARE(huge.events[0].scrollX, 800);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        for (const QPointF &where : {QPointF(nan, 1), QPointF(1, inf), QPointF(-inf, nan)}) {
            const Plan plan = planner.plan(mouse(QEvent::MouseMove), where, 0, Unlocked);
            QVERIFY(plan.events.isEmpty());
            QVERIFY(plan.refusal == Refusal::UnsupportedInput);
        }
        // Nothing was remembered from the refused ones: the next move has no delta.
        QCOMPARE(move(planner, 5, 5).events[0].delta, QPointF(0, 0));
        // A mouse input with an event type that is none of move, press or release.
        QVERIFY(planner.plan(mouse(QEvent::MouseButtonDblClick, Qt::LeftButton), QPointF(1, 1), 0, Unlocked).refusal == Refusal::UnsupportedInput);
        Wire::Input notAWheel = wheel(0, 120);
        notAWheel.eventType = QEvent::MouseMove;
        QVERIFY(planner.plan(notAWheel, QPointF(), 0, Unlocked).refusal == Refusal::UnsupportedInput);
    }

    void releaseAllReleasesButtonsBeforeKeys()
    {
        InputPlanner planner;
        press(planner, 125); // Command
        buttonDown(planner, Qt::LeftButton, 30, 40);
        buttonDown(planner, Qt::RightButton, 30, 40);
        QVERIFY(planner.holdsAnything());
        const QList<PlannedEvent> released = planner.releaseAll();
        QCOMPARE(released.size(), 3);
        QVERIFY(released[0].kind == PlannedEvent::Kind::MouseButton); // newest button first
        QCOMPARE(released[0].button, quint8(1));
        QCOMPARE(released[0].flags, Flag::Command); // still modified: the key is released after the buttons
        QCOMPARE(released[0].point, QPointF(30, 40));
        QVERIFY(!released[0].down);
        QCOMPARE(released[1].button, quint8(0));
        QVERIFY(released[2].kind == PlannedEvent::Kind::Key);
        QCOMPARE(released[2].keyCode, quint16(Key::Command));
        QVERIFY(!planner.holdsAnything());
        QVERIFY(planner.releaseAll().isEmpty());
        // A new press after the release is a fresh press.
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 30, 40, 5000).events.last().clickState, 1);
    }
```

The first line of the replacement text must be a blank line then `    void aMoveWithNoButtonIsAMouseMoveWithItsDelta()`, and the text ends with the original closing: `};\n\nQTEST_GUILESS_MAIN(MacInputPlannerTest)`. The test needs `#include <climits>` and `#include <limits>` at the top of the file: add them after `#include <QTest>`.

- [ ] **Step 2: Run to verify the new tests fail**

Rebuild on Hal, `ctest -R '^MacInputPlannerTest$' --output-on-failure`. Expected: the 19 earlier slots pass, the new ones FAIL (for example `aMoveWithNoButtonIsAMouseMoveWithItsDelta`: `events.size() 0`, because Task 12's `plan` refuses pointer input).

- [ ] **Step 3: Extend the header**

In `server/mac/InputPlanner.h`:

(a) Replace the line `    Plan planText(const ConsoleWorkerWire::Input &input, const InputContext &context);` (occurs once) with:

```cpp
    Plan planText(const ConsoleWorkerWire::Input &input, const InputContext &context);
    Plan planMouse(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs);
    Plan planWheel(const ConsoleWorkerWire::Input &input, const QPointF &position);
    PlannedEvent pointerMove(const QPointF &position);
    int nextClickState(quint8 button, const QPointF &position, qint64 nowMs);
```

(b) Replace the two lines
```
    bool m_capsOn = false; ///< capsLockAsFlag: the flag state
    bool m_capsDown = false; ///< capsLockAsFlag: the key is down (a repeat must not toggle again)
```
(they occur once, together) with:

```cpp
    bool m_capsOn = false; ///< capsLockAsFlag: the flag state
    bool m_capsDown = false; ///< capsLockAsFlag: the key is down (a repeat must not toggle again)
    struct HeldButton {
        quint8 button;
        int clickState;
    };
    QList<HeldButton> m_buttons; ///< in press order
    QPointF m_position; ///< the last pointer position posted
    bool m_positionKnown = false;
    qint64 m_lastClickMs = 0;
    QPointF m_lastClickPoint;
    quint8 m_lastClickButton = 0;
    int m_lastClickCount = 0; ///< 0: no click yet
    double m_scrollRemainderX = 0; ///< pixels not yet posted
    double m_scrollRemainderY = 0;
```

- [ ] **Step 4: Implement**

In `server/mac/InputPlanner.cpp`:

(a) Add includes: replace `#include <algorithm>\n\n#include "EvdevCodes.h"` with `#include <algorithm>\n#include <cmath>\n\n#include "EvdevCodes.h"`.

(b) Add to the anonymous namespace, after the `keyEvent` function (replace the text `    event.pauseAfterMs = pauseAfterMs;\n    return event;\n}\n}` (once) with the same plus the new code):

```cpp
    event.pauseAfterMs = pauseAfterMs;
    return event;
}

constexpr int MaxWheelUnits = 2400; // 20 notches in one record: more is a broken or hostile client

/** The Mac's number for a pointer button: 0 left, 1 right, 2 middle, 3 back, 4 forward. */
std::optional<quint8> macButton(Qt::MouseButton button)
{
    switch (button) {
    case Qt::LeftButton: return 0;
    case Qt::RightButton: return 1;
    case Qt::MiddleButton: return 2;
    case Qt::BackButton: return 3;
    case Qt::ForwardButton: return 4;
    default: return std::nullopt;
    }
}
}
```

(c) Replace the `plan()` function (the whole function, from `Plan InputPlanner::plan(` to its closing brace before `quint64 InputPlanner::heldFlags() const`) with:

```cpp
Plan InputPlanner::plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context)
{
    switch (input.type) {
    case Type::Key:
        return input.nativeScanCode != 0 ? planKey(input, context) : planText(input, context);
    case Type::Mouse:
        return planMouse(input, position, nowMs);
    case Type::Wheel:
        return planWheel(input, position);
    case Type::RelativePointer:
        break; // the Mac does not advertise relative pointer input (Ruling R3)
    }
    return refuse(Refusal::UnsupportedInput);
}
```

(d) Add before `QList<PlannedEvent> InputPlanner::releaseAll()`:

```cpp
PlannedEvent InputPlanner::pointerMove(const QPointF &position)
{
    PlannedEvent event;
    event.flags = heldFlags();
    event.point = position;
    event.delta = m_positionKnown ? position - m_position : QPointF();
    if (m_buttons.isEmpty()) {
        event.kind = PlannedEvent::Kind::MouseMove;
    } else {
        event.kind = PlannedEvent::Kind::MouseDrag;
        event.button = m_buttons.last().button;
    }
    m_position = position;
    m_positionKnown = true;
    return event;
}

int InputPlanner::nextClickState(quint8 button, const QPointF &position, qint64 nowMs)
{
    const QPointF away = position - m_lastClickPoint;
    const bool again = m_lastClickCount > 0 && button == m_lastClickButton && nowMs - m_lastClickMs <= m_options.doubleClickMs
        && std::hypot(away.x(), away.y()) <= m_options.doubleClickDistance;
    const int count = again ? m_lastClickCount % 3 + 1 : 1; // 1, 2, 3, then 1 again
    m_lastClickButton = button;
    m_lastClickPoint = position;
    m_lastClickMs = nowMs;
    m_lastClickCount = count;
    return count;
}

Plan InputPlanner::planMouse(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs)
{
    if (!std::isfinite(position.x()) || !std::isfinite(position.y())) return refuse(Refusal::UnsupportedInput);
    if (input.eventType == QEvent::MouseMove) return planOf({pointerMove(position)});
    if (input.eventType != QEvent::MouseButtonPress && input.eventType != QEvent::MouseButtonRelease) return refuse(Refusal::UnsupportedInput);
    const auto button = macButton(input.button);
    if (!button) return refuse(Refusal::UnsupportedInput);
    const bool down = input.eventType == QEvent::MouseButtonPress;
    const auto held = std::find_if(m_buttons.begin(), m_buttons.end(), [&](const HeldButton &candidate) { return candidate.button == *button; });
    if (down == (held != m_buttons.end())) return {}; // a press of a button that is down, or a release of one that is not

    QList<PlannedEvent> events;
    if (!m_positionKnown || position != m_position) events.append(pointerMove(position)); // a drag while the button is still held at a release
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::MouseButton;
    event.flags = heldFlags();
    event.point = position;
    event.button = *button;
    event.down = down;
    if (down) {
        event.clickState = nextClickState(*button, position, nowMs);
        m_buttons.append({*button, event.clickState});
    } else {
        event.clickState = held->clickState;
        m_buttons.erase(held);
    }
    events.append(event);
    return planOf(events);
}

Plan InputPlanner::planWheel(const ConsoleWorkerWire::Input &input, const QPointF &position)
{
    if (input.eventType != QEvent::Wheel) return refuse(Refusal::UnsupportedInput);
    // The wire says positive y is down and positive x is right; CGEvent says the opposite for both (Ruling R8).
    // Multiply before dividing: 120 units are exactly pixelsPerNotch pixels, with no rounding error from 1/3.
    m_scrollRemainderX -= double(qBound(-MaxWheelUnits, input.angleDelta.x(), MaxWheelUnits)) * m_options.pixelsPerNotch / 120.0;
    m_scrollRemainderY -= double(qBound(-MaxWheelUnits, input.angleDelta.y(), MaxWheelUnits)) * m_options.pixelsPerNotch / 120.0;
    const int x = int(std::trunc(m_scrollRemainderX));
    const int y = int(std::trunc(m_scrollRemainderY));
    m_scrollRemainderX -= x;
    m_scrollRemainderY -= y;
    if (x == 0 && y == 0) return {};
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Scroll;
    event.flags = heldFlags();
    event.point = position;
    event.scrollX = x;
    event.scrollY = y;
    return planOf({event});
}
```

(e) Replace `releaseAll()` and `holdsAnything()` (both whole functions) with:

```cpp
QList<PlannedEvent> InputPlanner::releaseAll()
{
    QList<PlannedEvent> events;
    // Buttons first: a modifier that is still held must not turn a button release into a modified one at the end.
    while (!m_buttons.isEmpty()) {
        const HeldButton held = m_buttons.takeLast();
        PlannedEvent event;
        event.kind = PlannedEvent::Kind::MouseButton;
        event.flags = heldFlags();
        event.point = m_position;
        event.button = held.button;
        event.clickState = held.clickState;
        events.append(event);
    }
    while (!m_keys.isEmpty()) {
        const HeldKey held = m_keys.takeLast();
        events.append(eventFor(held, false)); // flags after the removal: a released modifier drops its bit
    }
    m_capsDown = false;
    return events;
}

bool InputPlanner::holdsAnything() const
{
    return !m_keys.isEmpty() || !m_buttons.isEmpty();
}
```

`QPointF != QPointF` and `operator==` are provided by Qt; `std::hypot` is in `<cmath>`; the test file includes `<climits>`/`<limits>`.

- [ ] **Step 5: Run to verify all pass**

Rebuild, `ctest -R '^MacInputPlannerTest$' --output-on-failure` on Hal. Expected: `Totals: 34 passed, 0 failed` (32 test functions: 19 + 13; + 2). If `clicksInARowCountUpToThreeThenStartOver` fails at the third click, check `m_lastClickMs` is updated on every press, not only on a counted one.

- [ ] **Step 6: Linux sets, boundary, Mac**

Linux sets: unit 171/171 (no new test file; the same test grew), loopback 15/15, boundary clean. Sync and run `-R '^MacInputPlannerTest$'` on the Mac. Expected: pass.

- [ ] **Step 7: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/InputPlanner.h server/mac/InputPlanner.cpp autotests/MacInputPlannerTest.cpp
git commit -m "mac input: planner for pointer moves, drags, buttons, click counts and scrolling" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacInputPlannerTest` 32/32 on Hal and the Mac; [ ] Linux unit 171/171, loopback 15/15, boundary clean; [ ] committed; [ ] no background task left running.

---

### Task 14: The input sink: coalescing, ordering, refusal log

**Built and tested:** Hal and Mac (pure unit test with a recording poster and a fake environment). **Untested after it:** posting through CGEvent (Task 15), the real lock and layout state (Task 16).

**Files:**
- Create: `server/mac/EventPoster.h`
- Create: `server/mac/InputEnvironment.h`
- Create: `server/mac/PlannedInputSink.h`
- Create: `server/mac/PlannedInputSink.cpp`
- Create: `autotests/MacPlannedInputSinkTest.cpp`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Tasks 12 and 13: `InputPlanner`, `InputPlannerOptions`, `PlannedEvent`, `Plan`, `Refusal`, `InputContext` exactly as defined there; `InputSink` (`server/mac/InputSink.h`: `inject(const ConsoleWorkerWire::Input &, const QPointF &)`, `releaseAll()`).
- Produces (namespace `KRdp`):

```cpp
class EventPoster {                       // EventPoster.h
public:
    virtual ~EventPoster() = default;
    virtual void post(const PlannedEvent &event) = 0;   // honours event.pauseAfterMs after posting
};
class InputEnvironment {                  // InputEnvironment.h
public:
    virtual ~InputEnvironment() = default;
    virtual InputContext context() const = 0;           // lock state and layout, read for every key event
    virtual bool secureInputEnabled() const = 0;        // for the log line only
};
inline bool isUsLayoutId(const QString &inputSourceId); // "com.apple.keylayout.US" or "com.apple.keylayout.ABC"
class PlannedInputSink final : public QObject, public InputSink {   // PlannedInputSink.h
public:
    using Clock = std::function<qint64()>;              // monotonic milliseconds; default: a QElapsedTimer
    PlannedInputSink(std::unique_ptr<EventPoster> poster, std::shared_ptr<const InputEnvironment> environment,
                     const InputPlannerOptions &options = {}, Clock clock = {});
    ~PlannedInputSink() override;                       // releases everything held
    void inject(const ConsoleWorkerWire::Input &input, const QPointF &position) override;
    void releaseAll() override;
    static constexpr qint64 RefusalLogIntervalMs = 2000;
};
```

  Behaviour contract: the environment is read only for key input; a pointer move is held back until the end of the current event-loop turn and merged with the moves that follow it (same kind, button and flags: the last point wins and the deltas add up); every other event first posts the pending move, so order is kept; a refusal is logged with a fixed phrase, `secure input on|off` and a count, at most once per 2 s per kind; the first posted key press of a lock period logs one line `Keyboard input while the Mac is locked; secure input on|off`; no line ever contains an event's key, character or code.

- [ ] **Step 1: Write the interfaces**

Create `server/mac/EventPoster.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "InputPlanner.h"

namespace KRdp
{
/** Posts one planned event to the machine. The real one is CGEventPoster.mm; tests use a recorder and never post. */
class EventPoster
{
public:
    virtual ~EventPoster() = default;
    /** Posts \a event, then waits event.pauseAfterMs milliseconds (typed-character taps need real time between their events). */
    virtual void post(const PlannedEvent &event) = 0;
};
}
```

Create `server/mac/InputEnvironment.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include "InputPlanner.h"

namespace KRdp
{
/** What the sink needs to know about the Mac for each key. The real one is MacInputEnvironment.mm; tests use a fake. */
class InputEnvironment
{
public:
    virtual ~InputEnvironment() = default;
    /** Whether the lock screen is up and whether the keyboard layout is U.S./ABC. An unknown layout is reported as not U.S. */
    virtual InputContext context() const = 0;
    /** macOS "secure event input" (a password field has focus). Only for the log line. */
    virtual bool secureInputEnabled() const = 0;
};

/** The two layouts on which a U.S. key position types the U.S. character (the spike unlocked the Mac on U.S.). */
inline bool isUsLayoutId(const QString &inputSourceId)
{
    return inputSourceId == QLatin1String("com.apple.keylayout.US") || inputSourceId == QLatin1String("com.apple.keylayout.ABC");
}
}
```

Create `server/mac/PlannedInputSink.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QElapsedTimer>
#include <QObject>

#include <functional>
#include <memory>
#include <optional>

#include "EventPoster.h"
#include "InputEnvironment.h"
#include "InputPlanner.h"
#include "InputSink.h"

namespace KRdp
{
/**
 * The Mac worker's InputSink: plans each input, posts the events through an EventPoster, merges bursts of pointer motion
 * (one event per turn of the event loop), and logs what it refused without ever logging the input. Main thread only.
 */
class PlannedInputSink final : public QObject, public InputSink
{
public:
    using Clock = std::function<qint64()>;

    PlannedInputSink(std::unique_ptr<EventPoster> poster, std::shared_ptr<const InputEnvironment> environment,
                     const InputPlannerOptions &options = {}, Clock clock = {});
    ~PlannedInputSink() override;

    void inject(const ConsoleWorkerWire::Input &input, const QPointF &position) override;
    /** Posts the pending move, then releases every button and key still down. */
    void releaseAll() override;

    static constexpr qint64 RefusalLogIntervalMs = 2000;

private:
    struct Throttle {
        qint64 lastMs = 0;
        bool logged = false;
        int count = 0; ///< refusals since the last line
    };

    void queueMove(const PlannedEvent &event);
    void flushMove();
    void noteRefusal(Refusal refusal, qint64 now);
    void noteLockedTyping(const InputContext &context, bool posted);
    QString secureText() const;

    std::unique_ptr<EventPoster> m_poster;
    std::shared_ptr<const InputEnvironment> m_environment;
    InputPlanner m_planner;
    QElapsedTimer m_elapsed;
    Clock m_clock;
    std::optional<PlannedEvent> m_pendingMove;
    bool m_flushQueued = false;
    bool m_lockedNoted = false;
    Throttle m_throttle[5]; ///< indexed by Refusal
};
}
```

- [ ] **Step 2: Write the failing test**

Create `autotests/MacPlannedInputSinkTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QRegularExpression>
#include <QTest>

#include <memory>

#include "PlannedInputSink.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;

namespace
{
class RecordingPoster final : public EventPoster
{
public:
    explicit RecordingPoster(QList<PlannedEvent> &log)
        : m_log(log)
    {
    }
    void post(const PlannedEvent &event) override { m_log.append(event); }

private:
    QList<PlannedEvent> &m_log;
};

class FakeEnvironment final : public InputEnvironment
{
public:
    InputContext current;
    bool secure = false;
    mutable int reads = 0;
    InputContext context() const override
    {
        ++reads;
        return current;
    }
    bool secureInputEnabled() const override { return secure; }
};

// Every message Qt would log while a test runs.
QStringList g_messages;
QtMessageHandler g_previousHandler = nullptr;
void captureMessage(QtMsgType, const QMessageLogContext &, const QString &message)
{
    g_messages.append(message);
}
struct LogCapture {
    LogCapture()
    {
        g_messages.clear();
        g_previousHandler = qInstallMessageHandler(captureMessage);
    }
    ~LogCapture() { qInstallMessageHandler(g_previousHandler); }
};

/** The sink under test with a fake clock; `log` is declared first so it outlives the sink, which releases into it on destruction. */
struct Rig {
    QList<PlannedEvent> log;
    std::shared_ptr<FakeEnvironment> environment = std::make_shared<FakeEnvironment>();
    qint64 now = 0;
    std::unique_ptr<PlannedInputSink> sink;

    Rig()
        : sink(std::make_unique<PlannedInputSink>(std::make_unique<RecordingPoster>(log), environment, InputPlannerOptions{}, [this] { return now; }))
    {
    }
    void key(quint32 evdev, bool down)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
        input.nativeScanCode = evdev;
        sink->inject(input, QPointF());
    }
    void text(quint32 keysym)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = QEvent::KeyPress;
        input.nativeVirtualKey = keysym;
        sink->inject(input, QPointF());
    }
    void mouse(QEvent::Type type, double x, double y, Qt::MouseButton button = Qt::NoButton)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Mouse;
        input.eventType = type;
        input.button = button;
        sink->inject(input, QPointF(x, y));
    }
    void move(double x, double y) { mouse(QEvent::MouseMove, x, y); }
};
}

class MacPlannedInputSinkTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void keysArePostedInOrderWithTheModifierFlags()
    {
        Rig rig;
        rig.key(125, true); // Windows key: Command
        rig.key(46, true); // C
        rig.key(46, false);
        rig.key(125, false);
        QCOMPARE(rig.log.size(), 4);
        QCOMPARE(rig.log[0].keyCode, quint16(Key::Command));
        QCOMPARE(rig.log[1].keyCode, quint16(Key::ANSI_C));
        QCOMPARE(rig.log[1].flags, Flag::Command);
        QVERIFY(!rig.log[2].down);
        QCOMPARE(rig.log[3].keyCode, quint16(Key::Command));
        QCOMPARE(rig.log[3].flags, quint64(0));
    }

    void aBurstOfMovesIsOneEvent()
    {
        Rig rig;
        for (int i = 0; i < 50; ++i) rig.move(i, i);
        QCOMPARE(rig.log.size(), 0); // held back until the event loop turns
        QTRY_COMPARE(rig.log.size(), 1);
        QVERIFY(rig.log[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(rig.log[0].point, QPointF(49, 49)); // the last point wins
        QCOMPARE(rig.log[0].delta, QPointF(49, 49)); // and the movement adds up
        QTest::qWait(30);
        QCOMPARE(rig.log.size(), 1); // nothing more arrives later
    }

    void aClickIsNeverAheadOfItsMove()
    {
        Rig rig;
        rig.move(10, 10);
        rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
        // No event loop has run: the move must already be out, in front of the press.
        QCOMPARE(rig.log.size(), 2);
        QVERIFY(rig.log[0].kind == PlannedEvent::Kind::MouseMove);
        QVERIFY(rig.log[1].kind == PlannedEvent::Kind::MouseButton);
        QTest::qWait(30);
        QCOMPARE(rig.log.size(), 2);
        // A press at a place the pointer has not been: the planner's own move comes first as well.
        Rig second;
        second.mouse(QEvent::MouseButtonPress, 50, 60, Qt::LeftButton);
        QCOMPARE(second.log.size(), 2);
        QVERIFY(second.log[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(second.log[0].point, QPointF(50, 60));
    }

    void movesAfterAnEventStayAfterIt()
    {
        Rig rig;
        rig.move(1, 1);
        rig.mouse(QEvent::MouseButtonPress, 1, 1, Qt::LeftButton);
        rig.move(5, 5); // a drag now: not merged into the plain move that was already posted
        rig.mouse(QEvent::MouseButtonRelease, 5, 5, Qt::LeftButton);
        rig.move(9, 9);
        QTRY_COMPARE(rig.log.size(), 5);
        QVERIFY(rig.log[0].kind == PlannedEvent::Kind::MouseMove);
        QVERIFY(rig.log[1].kind == PlannedEvent::Kind::MouseButton && rig.log[1].down);
        QVERIFY(rig.log[2].kind == PlannedEvent::Kind::MouseDrag);
        QVERIFY(rig.log[3].kind == PlannedEvent::Kind::MouseButton && !rig.log[3].down);
        QVERIFY(rig.log[4].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(rig.log[4].point, QPointF(9, 9));
    }

    void keysAndPointerInputDoNotMixTheirReads()
    {
        Rig rig;
        rig.move(1, 1);
        QCOMPARE(rig.environment->reads, 0); // the Mac's state is read for keys only
        rig.key(30, true);
        QCOMPARE(rig.environment->reads, 1);
    }

    void releaseAllFlushesTheMoveThenReleasesButtonsThenKeys()
    {
        Rig rig;
        rig.key(29, true); // Control
        rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
        rig.move(20, 20); // pending, a drag
        const qsizetype before = rig.log.size();
        rig.sink->releaseAll();
        QCOMPARE(rig.log.size(), before + 3);
        QVERIFY(rig.log[before].kind == PlannedEvent::Kind::MouseDrag); // the pending move first
        QVERIFY(rig.log[before + 1].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(!rig.log[before + 1].down);
        QCOMPARE(rig.log[before + 2].keyCode, quint16(Key::Control));
        QVERIFY(!rig.log[before + 2].down);
        QCOMPARE(rig.log[before + 2].flags, quint64(0));
        rig.sink->releaseAll();
        QCOMPARE(rig.log.size(), before + 3); // nothing left to release
        QTest::qWait(30);
        QCOMPARE(rig.log.size(), before + 3); // and the flush that was queued finds nothing
    }

    void destroyingTheSinkReleasesEverything()
    {
        QList<PlannedEvent> log;
        {
            auto environment = std::make_shared<FakeEnvironment>();
            PlannedInputSink sink(std::make_unique<RecordingPoster>(log), environment);
            Wire::Input input;
            input.type = Wire::Input::Type::Key;
            input.eventType = QEvent::KeyPress;
            input.nativeScanCode = 125;
            sink.inject(input, QPointF());
            QCOMPARE(log.size(), 1);
        }
        QCOMPARE(log.size(), 2);
        QCOMPARE(log[1].keyCode, quint16(Key::Command));
        QVERIFY(!log[1].down);
    }

    void aReleaseOfAHeldKeyStillGoesThroughAtTheLockScreenOnANonUsLayout()
    {
        LogCapture capture;
        Rig rig;
        rig.key(125, true);
        rig.environment->current = InputContext{true, false};
        rig.key(30, true); // refused
        rig.key(125, false); // passes
        QCOMPARE(rig.log.size(), 2);
        QVERIFY(!rig.log[1].down);
        QCOMPARE(rig.log[1].keyCode, quint16(Key::Command));
    }

    void refusalsAreLoggedOnceInAWhileWithoutTheKey()
    {
        LogCapture capture;
        Rig rig;
        rig.environment->current = InputContext{true, false};
        rig.key(30, true);
        rig.key(31, true);
        rig.now = 1000;
        rig.key(32, true);
        QCOMPARE(rig.log.size(), 0);
        QCOMPARE(g_messages.size(), 1); // the first at once; the next two are counted
        rig.now = 2500;
        rig.key(33, true);
        QCOMPARE(g_messages.size(), 2);
        QVERIFY2(g_messages[1].contains(QStringLiteral("3 event(s) since the last line")), qPrintable(g_messages[1]));
        QVERIFY(g_messages[0].contains(QStringLiteral("1 event(s) since the last line")));
        // Another kind of refusal has its own counter.
        rig.environment->current = InputContext{false, true};
        rig.key(4000, true); // no Mac key
        QCOMPARE(g_messages.size(), 3);
        QVERIFY(g_messages[2].startsWith(QStringLiteral("Key input dropped")));
    }

    void logLinesNeverContainTheInput()
    {
        LogCapture capture;
        Rig rig;
        const QRegularExpression refusal(QStringLiteral("^(Key input refused|Text input refused|Key input dropped|Input dropped): [A-Za-z. ]+; "
                                                        "secure input (on|off); [0-9]+ event\\(s\\) since the last line$"));
        const QRegularExpression typing(QStringLiteral("^Keyboard input while the Mac is locked; secure input (on|off)$"));
        const auto step = [&] { rig.now += 3000; }; // past the throttle: every refusal below makes a line
        rig.environment->current = InputContext{true, false};
        rig.text(0xDF); // sharp s
        step();
        rig.key(0x1E, true);
        step();
        rig.environment->current = InputContext{true, true};
        rig.text(0xDF); // Unicode text at the lock screen on a U.S. layout
        step();
        rig.key(30, true); // typed: posts, and notes it once
        rig.environment->current = InputContext{false, true};
        rig.key(4000, true);
        step();
        Wire::Input relative;
        relative.type = Wire::Input::Type::RelativePointer;
        relative.eventType = QEvent::MouseMove;
        rig.sink->inject(relative, QPointF(3, 4));
        QVERIFY(g_messages.size() >= 5);
        for (const QString &message : std::as_const(g_messages)) {
            QVERIFY2(refusal.match(message).hasMatch() || typing.match(message).hasMatch(), qPrintable(message));
            QVERIFY(!message.contains(QChar(0xDF)));
        }
    }

    void typingAtTheLockScreenIsNotedOncePerLock()
    {
        LogCapture capture;
        Rig rig;
        rig.environment->secure = true;
        rig.environment->current = InputContext{true, true};
        rig.text('a');
        rig.text('b');
        QCOMPARE(g_messages.size(), 1);
        QCOMPARE(g_messages[0], QStringLiteral("Keyboard input while the Mac is locked; secure input on"));
        rig.environment->current = InputContext{false, true};
        rig.text('c'); // unlocked again
        rig.environment->current = InputContext{true, true};
        rig.environment->secure = false;
        rig.text('d');
        QCOMPARE(g_messages.size(), 2);
        QCOMPARE(g_messages[1], QStringLiteral("Keyboard input while the Mac is locked; secure input off"));
    }

    void aMediaKeyIsPostedAsASystemKeyAndReleasedWhenTheSinkGoes()
    {
        QList<PlannedEvent> log;
        {
            PlannedInputSink sink(std::make_unique<RecordingPoster>(log), std::make_shared<FakeEnvironment>());
            Wire::Input input;
            input.type = Wire::Input::Type::Key;
            input.eventType = QEvent::KeyPress;
            input.nativeScanCode = 114; // volume down
            sink.inject(input, QPointF());
            QCOMPARE(log.size(), 1);
            QVERIFY(log[0].kind == PlannedEvent::Kind::MediaKey);
            QCOMPARE(log[0].mediaKey, MacKeymap::Media::SoundDown);
            QVERIFY(log[0].down);
        }
        QCOMPARE(log.size(), 2); // a held system key is let go too
        QVERIFY(log[1].kind == PlannedEvent::Kind::MediaKey);
        QVERIFY(!log[1].down);
    }

    void onlyTheTwoUsLayoutsAreUs()
    {
        QVERIFY(isUsLayoutId(QStringLiteral("com.apple.keylayout.US")));
        QVERIFY(isUsLayoutId(QStringLiteral("com.apple.keylayout.ABC")));
        QVERIFY(!isUsLayoutId(QStringLiteral("com.apple.keylayout.USInternational-PC")));
        QVERIFY(!isUsLayoutId(QStringLiteral("com.apple.keylayout.German")));
        QVERIFY(!isUsLayoutId(QString()));
    }
};

QTEST_GUILESS_MAIN(MacPlannedInputSinkTest)
#include "MacPlannedInputSinkTest.moc"
```

- [ ] **Step 3: Register the test; run it to see it fail**

`autotests/CMakeLists.txt`: after the `set_tests_properties(MacInputPlannerTest PROPERTIES TIMEOUT 60)` line (once) insert:

```cmake

add_executable(MacPlannedInputSinkTest MacPlannedInputSinkTest.cpp ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp
    ${CMAKE_SOURCE_DIR}/server/mac/InputPlanner.cpp ${CMAKE_SOURCE_DIR}/server/mac/PlannedInputSink.cpp)
target_include_directories(MacPlannedInputSinkTest PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/server ${CMAKE_SOURCE_DIR}/server/mac)
target_link_libraries(MacPlannedInputSinkTest PRIVATE Qt6::Test Qt6::Core Qt6::Gui)
add_test(NAME MacPlannedInputSinkTest COMMAND MacPlannedInputSinkTest)
set_tests_properties(MacPlannedInputSinkTest PROPERTIES TIMEOUT 60)
```

`autotests/MacTests.cmake`: append `krdp_mac_test(MacPlannedInputSinkTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp ${CMAKE_SOURCE_DIR}/server/mac/InputPlanner.cpp ${CMAKE_SOURCE_DIR}/server/mac/PlannedInputSink.cpp LINK Qt6::Gui)`.

`autotests/TestLabels.cmake`: replace `MacKeymapTest MacKeyCodesSdkTest MacInputPlannerTest` (once) with `MacKeymapTest MacKeyCodesSdkTest MacInputPlannerTest MacPlannedInputSinkTest`.

Build on Hal. Expected: FAIL to compile (`PlannedInputSink.cpp: No such file`).

- [ ] **Step 4: Write the implementation**

Create `server/mac/PlannedInputSink.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "PlannedInputSink.h"

#include <QDebug>

#include <utility>

namespace KRdp
{
namespace
{
using Type = ConsoleWorkerWire::Input::Type;

// Fixed phrases only: nothing here, or in any argument of a log call in this file, may come from the input.
const char *refusalText(Refusal refusal)
{
    switch (refusal) {
    case Refusal::LockedNonUsLayout:
        return "Key input refused: the Mac is locked and its keyboard layout is not U.S.";
    case Refusal::LockedUnicodeText:
        return "Text input refused: the Mac is locked and only U.S. keyboard keys are typed there";
    case Refusal::UnmappedKey:
        return "Key input dropped: the Mac has no equivalent key";
    case Refusal::UnsupportedInput:
    case Refusal::None:
        break;
    }
    return "Input dropped: this host does not support it";
}

bool isMove(const PlannedEvent &event)
{
    return event.kind == PlannedEvent::Kind::MouseMove || event.kind == PlannedEvent::Kind::MouseDrag;
}
}

PlannedInputSink::PlannedInputSink(std::unique_ptr<EventPoster> poster, std::shared_ptr<const InputEnvironment> environment,
                                   const InputPlannerOptions &options, Clock clock)
    : m_poster(std::move(poster))
    , m_environment(std::move(environment))
    , m_planner(options)
    , m_clock(std::move(clock))
{
    m_elapsed.start();
    if (!m_clock) m_clock = [this] { return m_elapsed.elapsed(); };
}

PlannedInputSink::~PlannedInputSink()
{
    releaseAll(); // nothing stays pressed on this Mac because the worker went away
}

QString PlannedInputSink::secureText() const
{
    return m_environment->secureInputEnabled() ? QStringLiteral("on") : QStringLiteral("off");
}

void PlannedInputSink::inject(const ConsoleWorkerWire::Input &input, const QPointF &position)
{
    const bool keyPress = input.type == Type::Key && input.eventType == QEvent::KeyPress;
    // The Mac's state is read for keys only: it costs a system call and only keys depend on it.
    const InputContext context = input.type == Type::Key ? m_environment->context() : InputContext{};
    const qint64 now = m_clock();
    const Plan plan = m_planner.plan(input, position, now, context);
    if (plan.refusal != Refusal::None) noteRefusal(plan.refusal, now);
    if (keyPress) noteLockedTyping(context, !plan.events.isEmpty());
    for (const PlannedEvent &event : plan.events) {
        if (isMove(event)) {
            queueMove(event);
        } else {
            flushMove(); // whatever comes next must not overtake the move before it
            m_poster->post(event);
        }
    }
}

void PlannedInputSink::queueMove(const PlannedEvent &event)
{
    if (m_pendingMove && m_pendingMove->kind == event.kind && m_pendingMove->button == event.button && m_pendingMove->flags == event.flags) {
        m_pendingMove->point = event.point;
        m_pendingMove->delta += event.delta;
    } else {
        flushMove();
        m_pendingMove = event;
    }
    if (!m_flushQueued) {
        m_flushQueued = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_flushQueued = false;
                flushMove();
            },
            Qt::QueuedConnection);
    }
}

void PlannedInputSink::flushMove()
{
    if (!m_pendingMove) return;
    const PlannedEvent move = *std::exchange(m_pendingMove, std::nullopt);
    m_poster->post(move);
}

void PlannedInputSink::releaseAll()
{
    flushMove();
    for (const PlannedEvent &event : m_planner.releaseAll()) m_poster->post(event);
}

void PlannedInputSink::noteRefusal(Refusal refusal, qint64 now)
{
    Throttle &throttle = m_throttle[int(refusal)];
    ++throttle.count;
    if (throttle.logged && now - throttle.lastMs < RefusalLogIntervalMs) return;
    qWarning().noquote() << QStringLiteral("%1; secure input %2; %3 event(s) since the last line")
                                .arg(QString::fromLatin1(refusalText(refusal)), secureText())
                                .arg(throttle.count);
    throttle.count = 0;
    throttle.lastMs = now;
    throttle.logged = true;
}

void PlannedInputSink::noteLockedTyping(const InputContext &context, bool posted)
{
    if (!context.locked) {
        m_lockedNoted = false; // the next lock period gets its own line
        return;
    }
    if (!posted || m_lockedNoted) return;
    m_lockedNoted = true;
    qInfo().noquote() << QStringLiteral("Keyboard input while the Mac is locked; secure input %1").arg(secureText());
}
}
```

Add the source to the Mac worker library: in `server/mac/CMakeLists.txt` replace `Permissions.cpp MacKeymap.cpp InputPlanner.cpp)` (once) with `Permissions.cpp MacKeymap.cpp InputPlanner.cpp PlannedInputSink.cpp)`.

- [ ] **Step 5: Run to verify the tests pass**

Rebuild on Hal; `ctest -R '^MacPlannedInputSinkTest$' --output-on-failure` (Linux environment).
Expected: `Totals: 15 passed, 0 failed` (13 test functions + 2). If `aBurstOfMovesIsOneEvent` shows `log.size()` 50, the move is being posted at once; if `aClickIsNeverAheadOfItsMove` shows the press first, `flushMove()` is missing before `post`.

- [ ] **Step 6: Linux sets, boundary, Mac**

"The Linux sets": unit 172/172, loopback 15/15, boundary clean. Sync, build and run `-R '^MacPlannedInputSinkTest$'` on the Mac. Expected: pass.

- [ ] **Step 7: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/EventPoster.h server/mac/InputEnvironment.h server/mac/PlannedInputSink.h server/mac/PlannedInputSink.cpp \
  server/mac/CMakeLists.txt autotests/MacPlannedInputSinkTest.cpp autotests/MacTests.cmake autotests/CMakeLists.txt autotests/TestLabels.cmake
git commit -m "mac input: sink with motion coalescing, ordered posting, release on destruction and a log without the input" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacPlannedInputSinkTest` 13/13 on Hal and the Mac; [ ] Linux unit 172/172, loopback 15/15, boundary clean; [ ] committed; [ ] no background task left running.

---

### Task 15: The CGEvent poster

**Built and tested:** Mac (compile, link, a mapping unit test that posts nothing). **Untested after it:** every real post: this is the first code that could move the Mac's pointer, so nothing here runs until Task 18 and only Steve starts it.

**Files:**
- Create: `server/mac/CGEventMapping.h`
- Create: `server/mac/CGEventPoster.h`
- Create: `server/mac/CGEventPoster.mm`
- Create: `autotests/MacCGEventMappingTest.cpp`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 12/13 `PlannedEvent` (all fields), Task 14 `EventPoster`.
- Produces: `std::unique_ptr<EventPoster> KRdp::makeCGEventPoster();` (declared in `CGEventPoster.h`; the returned poster posts through a `kCGEventSourceStateHIDSystemState` source to `kCGHIDEventTap`, as the spike did); header-only helpers in `KRdp::CGEventMapping`: `CGEventType mouseDown(quint8 button)`, `mouseUp(quint8)`, `mouseDrag(quint8)`, `CGMouseButton createButton(quint8 button)`, `bool needsButtonNumber(quint8 button)` (button numbers 0 left, 1 right, 2 and above "other"), and for media keys (Ruling R15) `MediaEventSubtype` (8), `mediaState(bool down)` (0xA00 down, 0xB00 up) and `mediaData1(quint8 nxKey, bool down)` (`(nxKey << 16) | state`); a CMake library `KRdpMacInput` that Task 16 links into the worker.

- [ ] **Step 1: Write the failing mapping test**

Create `autotests/MacCGEventMappingTest.cpp` (it only looks at enum values; it never creates or posts an event):

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "CGEventMapping.h"

using namespace KRdp;

class MacCGEventMappingTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // A wrong drag type for one button would make dragging with that button silently do nothing.
    void leftRightAndOtherButtonsUseTheirOwnEventTypes()
    {
        QCOMPARE(int(CGEventMapping::mouseDown(0)), int(kCGEventLeftMouseDown));
        QCOMPARE(int(CGEventMapping::mouseUp(0)), int(kCGEventLeftMouseUp));
        QCOMPARE(int(CGEventMapping::mouseDrag(0)), int(kCGEventLeftMouseDragged));
        QCOMPARE(int(CGEventMapping::mouseDown(1)), int(kCGEventRightMouseDown));
        QCOMPARE(int(CGEventMapping::mouseUp(1)), int(kCGEventRightMouseUp));
        QCOMPARE(int(CGEventMapping::mouseDrag(1)), int(kCGEventRightMouseDragged));
        for (quint8 button : {quint8(2), quint8(3), quint8(4)}) {
            QCOMPARE(int(CGEventMapping::mouseDown(button)), int(kCGEventOtherMouseDown));
            QCOMPARE(int(CGEventMapping::mouseUp(button)), int(kCGEventOtherMouseUp));
            QCOMPARE(int(CGEventMapping::mouseDrag(button)), int(kCGEventOtherMouseDragged));
        }
    }

    void theCreateButtonArgumentAndTheButtonNumberFieldFollowTheButton()
    {
        QCOMPARE(int(CGEventMapping::createButton(0)), int(kCGMouseButtonLeft));
        QCOMPARE(int(CGEventMapping::createButton(1)), int(kCGMouseButtonRight));
        QCOMPARE(int(CGEventMapping::createButton(2)), int(kCGMouseButtonCenter));
        QCOMPARE(int(CGEventMapping::createButton(3)), int(kCGMouseButtonCenter)); // the real number goes in kCGMouseEventButtonNumber
        QVERIFY(!CGEventMapping::needsButtonNumber(0));
        QVERIFY(!CGEventMapping::needsButtonNumber(1));
        QVERIFY(CGEventMapping::needsButtonNumber(2));
        QVERIFY(CGEventMapping::needsButtonNumber(4));
    }

    // The words of a media key event (Ruling R15), the part that does not need AppKit. Whether macOS accepts the event is live only (G-B7).
    void aMediaKeyEventCarriesTheKeyTypeAndTheState()
    {
        QCOMPARE(CGEventMapping::MediaEventSubtype, short(8));
        QCOMPARE(CGEventMapping::mediaState(true), qint64(0xA00));
        QCOMPARE(CGEventMapping::mediaState(false), qint64(0xB00));
        QCOMPARE(CGEventMapping::mediaData1(7, true), qint64(0x70A00)); // mute, down
        QCOMPARE(CGEventMapping::mediaData1(0, false), qint64(0xB00)); // volume up, up
        QCOMPARE(CGEventMapping::mediaData1(16, true), qint64(0x100A00)); // play, down
    }
};

QTEST_GUILESS_MAIN(MacCGEventMappingTest)
#include "MacCGEventMappingTest.moc"
```

`autotests/MacTests.cmake`: append `krdp_mac_test(MacCGEventMappingTest LINK "-framework CoreGraphics")`. `autotests/TestLabels.cmake`: replace `MacInputPlannerTest MacPlannedInputSinkTest` (once) with `MacInputPlannerTest MacPlannedInputSinkTest MacCGEventMappingTest`.

Sync to the Mac and build. Expected: FAIL to compile (`CGEventMapping.h: No such file`).

- [ ] **Step 2: Write the mapping header**

Create `server/mac/CGEventMapping.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <CoreGraphics/CoreGraphics.h>

#include <QtGlobal>

namespace KRdp::CGEventMapping
{
// Button numbers are the planner's: 0 left, 1 right, 2 middle, 3 back, 4 forward.
inline CGEventType mouseDown(quint8 button)
{
    return button == 0 ? kCGEventLeftMouseDown : button == 1 ? kCGEventRightMouseDown : kCGEventOtherMouseDown;
}
inline CGEventType mouseUp(quint8 button)
{
    return button == 0 ? kCGEventLeftMouseUp : button == 1 ? kCGEventRightMouseUp : kCGEventOtherMouseUp;
}
inline CGEventType mouseDrag(quint8 button)
{
    return button == 0 ? kCGEventLeftMouseDragged : button == 1 ? kCGEventRightMouseDragged : kCGEventOtherMouseDragged;
}
/** The button argument of CGEventCreateMouseEvent (it knows three); a higher number is also set as kCGMouseEventButtonNumber. */
inline CGMouseButton createButton(quint8 button)
{
    return button == 0 ? kCGMouseButtonLeft : button == 1 ? kCGMouseButtonRight : kCGMouseButtonCenter;
}
inline bool needsButtonNumber(quint8 button)
{
    return button >= 2;
}

// Media keys are system-defined events (NX_SUBTYPE_AUX_CONTROL_BUTTONS = 8), not key codes. data1 holds the NX_KEYTYPE_* in its
// high half and the state in its low half; the same state value is also the event's modifier-flag word (Ruling R15).
inline constexpr short MediaEventSubtype = 8;
inline constexpr qint64 mediaState(bool down)
{
    return down ? 0xA00 : 0xB00;
}
inline constexpr qint64 mediaData1(quint8 nxKey, bool down)
{
    return (qint64(nxKey) << 16) | mediaState(down);
}
}
```

- [ ] **Step 3: Write the poster**

Create `server/mac/CGEventPoster.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "EventPoster.h"

namespace KRdp
{
/**
 * The poster that really drives this Mac: CGEvent through a HID-system-state source to the HID event tap (what the spike's
 * unlock probe used at the lock screen). Needs the Accessibility permission; without it macOS discards the events silently.
 * The only code in the server that creates or posts a CGEvent.
 */
std::unique_ptr<EventPoster> makeCGEventPoster();
}
```

Create `server/mac/CGEventPoster.mm`:

```objc++
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CGEventPoster.h"

#import <AppKit/AppKit.h> // NSEvent: the media keys
#import <ApplicationServices/ApplicationServices.h>

#include <QDebug>
#include <QThread>

#include <utility>

#include "CGEventMapping.h"

namespace KRdp
{
namespace
{
class CGEventPoster final : public EventPoster
{
public:
    CGEventPoster()
        : m_source(CGEventSourceCreate(kCGEventSourceStateHIDSystemState))
    {
        if (!m_source) qWarning() << "Cannot create the input event source: input will not reach this Mac";
    }
    ~CGEventPoster() override
    {
        if (m_source) CFRelease(m_source);
    }

    void post(const PlannedEvent &event) override
    {
        switch (event.kind) {
        case PlannedEvent::Kind::Key:
            postKey(event);
            break;
        case PlannedEvent::Kind::Text:
            postText(event);
            break;
        case PlannedEvent::Kind::MouseMove:
            postMouse(kCGEventMouseMoved, kCGMouseButtonLeft, event);
            break;
        case PlannedEvent::Kind::MouseDrag:
            postMouse(CGEventMapping::mouseDrag(event.button), CGEventMapping::createButton(event.button), event);
            break;
        case PlannedEvent::Kind::MouseButton:
            postMouse(event.down ? CGEventMapping::mouseDown(event.button) : CGEventMapping::mouseUp(event.button),
                      CGEventMapping::createButton(event.button), event);
            break;
        case PlannedEvent::Kind::Scroll:
            postScroll(event);
            break;
        case PlannedEvent::Kind::MediaKey:
            postMedia(event);
            break;
        }
        if (event.pauseAfterMs != 0) QThread::msleep(event.pauseAfterMs);
    }

private:
    /** Sets the flags, posts and releases \a created; false (and one log line per worker) when it could not be created. */
    bool finish(CGEventRef created, quint64 flags)
    {
        if (!created) {
            if (!std::exchange(m_createFailureLogged, true)) qWarning() << "macOS refused to create an input event";
            return false;
        }
        CGEventSetFlags(created, CGEventFlags(flags));
        CGEventPost(kCGHIDEventTap, created);
        CFRelease(created);
        return true;
    }

    void postKey(const PlannedEvent &event)
    {
        CGEventRef created = CGEventCreateKeyboardEvent(m_source, CGKeyCode(event.keyCode), event.down);
        if (created && event.autorepeat) CGEventSetIntegerValueField(created, kCGKeyboardEventAutorepeat, 1);
        finish(created, event.flags);
    }

    // A character with no key of its own: one key event pair whose key code is ignored and whose text is the character.
    void postText(const PlannedEvent &event)
    {
        const UniChar *characters = reinterpret_cast<const UniChar *>(event.text.utf16());
        for (const bool down : {true, false}) {
            CGEventRef created = CGEventCreateKeyboardEvent(m_source, 0, down);
            if (created) CGEventKeyboardSetUnicodeString(created, UniCharCount(event.text.size()), characters);
            finish(created, event.flags);
        }
    }

    void postMouse(CGEventType type, CGMouseButton createButton, const PlannedEvent &event)
    {
        CGEventRef created = CGEventCreateMouseEvent(m_source, type, CGPointMake(event.point.x(), event.point.y()), createButton);
        if (created) {
            if (event.kind == PlannedEvent::Kind::MouseButton) CGEventSetIntegerValueField(created, kCGMouseEventClickState, event.clickState);
            if (event.kind == PlannedEvent::Kind::MouseButton || event.kind == PlannedEvent::Kind::MouseDrag) {
                if (CGEventMapping::needsButtonNumber(event.button)) CGEventSetIntegerValueField(created, kCGMouseEventButtonNumber, event.button);
            }
            if (event.kind == PlannedEvent::Kind::MouseMove || event.kind == PlannedEvent::Kind::MouseDrag) {
                CGEventSetIntegerValueField(created, kCGMouseEventDeltaX, qRound64(event.delta.x()));
                CGEventSetIntegerValueField(created, kCGMouseEventDeltaY, qRound64(event.delta.y()));
            }
        }
        finish(created, event.flags);
    }

    void postScroll(const PlannedEvent &event)
    {
        // Pixel units; wheel 1 is vertical, wheel 2 horizontal. The event is delivered where the pointer is.
        finish(CGEventCreateScrollWheelEvent2(m_source, kCGScrollEventUnitPixel, 2, event.scrollY, event.scrollX, 0), event.flags);
    }

    // Media keys (Ruling R15): a system-defined NSEvent, subtype 8, converted to a CGEvent and posted to the same HID tap.
    // Whether macOS acts on one posted by this process is proven only live (G-B7).
    void postMedia(const PlannedEvent &event)
    {
        @autoreleasepool {
            NSEvent *media = [NSEvent otherEventWithType:NSEventTypeSystemDefined
                                                location:NSZeroPoint
                                           modifierFlags:NSEventModifierFlags(quint64(CGEventMapping::mediaState(event.down)) | event.flags)
                                               timestamp:0
                                            windowNumber:0
                                                 context:nil
                                                 subtype:CGEventMapping::MediaEventSubtype
                                                   data1:NSInteger(CGEventMapping::mediaData1(event.mediaKey, event.down))
                                                   data2:-1];
            CGEventRef created = media.CGEvent; // owned by the NSEvent: never released here
            if (!created) {
                if (!std::exchange(m_createFailureLogged, true)) qWarning() << "macOS refused to create an input event";
                return;
            }
            CGEventPost(kCGHIDEventTap, created);
        }
    }

    CGEventSourceRef m_source = nullptr;
    bool m_createFailureLogged = false;
};
}

std::unique_ptr<EventPoster> makeCGEventPoster()
{
    return std::make_unique<CGEventPoster>();
}
}
```

- [ ] **Step 4: Add the library to CMake**

In `server/mac/CMakeLists.txt` replace the line `add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)` (occurs once) with:

```cmake
krdp_server_library(KRdpMacInput CGEventPoster.mm MacInputEnvironment.mm)
set_source_files_properties(CGEventPoster.mm MacInputEnvironment.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(KRdpMacInput PUBLIC KRdpMacWorker Qt6::Core
    "-framework AppKit" "-framework ApplicationServices" "-framework Carbon" "-framework CoreGraphics" "-framework Foundation")

add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)
```

(`MacInputEnvironment.mm` is written in Task 16; to keep this task's build green, create it in this step as the minimal compile unit below, and Task 16 replaces its content.)

Create `server/mac/MacInputEnvironment.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "InputEnvironment.h"

namespace KRdp
{
/** The real environment: session lock state, current keyboard layout and secure-input state of this Mac. Main thread only. */
std::shared_ptr<const InputEnvironment> makeMacInputEnvironment();
}
```

and `server/mac/MacInputEnvironment.mm` as a placeholder that Task 16 completes and that already builds:

```objc++
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacInputEnvironment.h"

namespace KRdp
{
namespace
{
// Task 15 only needs the library to link; Task 16 reads the real state.
class UnknownEnvironment final : public InputEnvironment
{
public:
    InputContext context() const override { return InputContext{true, false}; } // the safe answer: locked, not U.S.
    bool secureInputEnabled() const override { return false; }
};
}

std::shared_ptr<const InputEnvironment> makeMacInputEnvironment()
{
    return std::make_shared<UnknownEnvironment>();
}
}
```

Nothing links `KRdpMacInput` into the worker yet (Task 16 does), so no behaviour of the shipped worker changes in this task.

- [ ] **Step 5: Build and run the mapping test on the Mac**

Sync, then build and test (helper `build` then `test`, or the unsigned block with `-R '^(MacCGEventMappingTest)$'`). Expected: the whole tree builds (the new library compiles and links as a static library), `MacCGEventMappingTest` 3/3 pass, the rest of the Mac suite is unchanged (46 plus Tasks 11 to 14's tests: 50/50 before this task, 51/51 after).

- [ ] **Step 6: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/CGEventMapping.h server/mac/CGEventPoster.h server/mac/CGEventPoster.mm server/mac/MacInputEnvironment.h server/mac/MacInputEnvironment.mm \
  server/mac/CMakeLists.txt autotests/MacCGEventMappingTest.cpp autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac input: the CGEvent poster (HID tap), event type mapping, input library" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] the Mac tree builds clean (no new warning from the two new files; AppKit links into the library only); [ ] `MacCGEventMappingTest` 3/3 passes; [ ] nothing was posted: no test creates a `CGEvent`; [ ] committed; [ ] no background task left running.

---

### Task 16: The real environment and the worker wiring

**Built and tested:** Mac (read-only smoke test, build). **Untested after it:** that the real worker posts anything (Task 18).

**Files:**
- Modify (replace content): `server/mac/MacInputEnvironment.mm`
- Modify: `server/mac/workermain.cpp`, `server/mac/CMakeLists.txt`
- Create: `autotests/MacInputEnvironmentTest.cpp`
- Modify: `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 14 `InputEnvironment`, `InputContext`, `isUsLayoutId`, `PlannedInputSink`; Task 15 `makeCGEventPoster()`, `makeMacInputEnvironment()` (declaration), the `KRdpMacInput` library.
- Produces: `farside-worker --source capture` posts input through `PlannedInputSink(makeCGEventPoster(), makeMacInputEnvironment())` (Ruling R2); `--source testpattern` keeps the counting `LoggingInput`. The worker logs one line at start: `Input: events are posted to this Mac through CGEvent`.

- [ ] **Step 1: Write the smoke test**

Create `autotests/MacInputEnvironmentTest.cpp` (it reads state, posts nothing; from a plain ssh session the answers may be "not locked, unknown layout", so it asserts only that the calls return and agree with themselves):

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "MacInputEnvironment.h"

using namespace KRdp;

class MacInputEnvironmentTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // The state is only read. What it is depends on the Mac and the session this runs in, so the test pins only that
    // reading twice in a row agrees and never crashes (an ssh session has no window server: the layout may be unknown).
    void readingTheStateIsStableAndNeverPrompts()
    {
        const auto environment = makeMacInputEnvironment();
        QVERIFY(environment);
        const InputContext first = environment->context();
        const InputContext second = environment->context();
        QCOMPARE(first.locked, second.locked);
        QCOMPARE(first.usLayout, second.usLayout);
        (void)environment->secureInputEnabled();
        qInfo() << "locked" << first.locked << "usLayout" << first.usLayout; // evidence for a person; no key or text
    }
};

QTEST_GUILESS_MAIN(MacInputEnvironmentTest)
#include "MacInputEnvironmentTest.moc"
```

`autotests/MacTests.cmake`: append `krdp_mac_test(MacInputEnvironmentTest LINK KRdpMacInput)`. `autotests/TestLabels.cmake`: replace `MacPlannedInputSinkTest MacCGEventMappingTest` (once) with `MacPlannedInputSinkTest MacCGEventMappingTest MacInputEnvironmentTest`.

Sync and build: the placeholder environment already satisfies the test (it returns the same answer twice), so this test is green at once and is a guard, not a red step; the red/green of this task is Step 2 below (the real reader replaces the placeholder and the test must stay green). This test is a smoke guard, not proof: what the real reader returns at the lock screen is only shown live (Task 18 Step 6).

- [ ] **Step 2: Write the real environment**

Replace the whole content of `server/mac/MacInputEnvironment.mm` with:

```objc++
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacInputEnvironment.h"

#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h> // TISCopyCurrentKeyboardLayoutInputSource, IsSecureEventInputEnabled
#import <Foundation/Foundation.h>

namespace KRdp
{
namespace
{
class MacInputEnvironment final : public InputEnvironment
{
public:
    // The Text Input Sources calls belong on the main thread; the worker's input arrives on its main thread (the socket's
    // slot), as the spike's unlock probe did explicitly with dispatch_sync.
    InputContext context() const override
    {
        InputContext result;
        NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
        result.locked = [session[@"CGSSessionScreenIsLocked"] boolValue]; // nil (no session) reads as NO
        result.usLayout = false; // an unknown layout counts as not U.S.: the safe answer at the lock screen
        if (TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource()) {
            NSString *identifier = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
            if (identifier) result.usLayout = isUsLayoutId(QString::fromUtf8(identifier.UTF8String));
            CFRelease(source);
        }
        return result;
    }

    bool secureInputEnabled() const override { return IsSecureEventInputEnabled(); }
};
}

std::shared_ptr<const InputEnvironment> makeMacInputEnvironment()
{
    return std::make_shared<MacInputEnvironment>();
}
}
```

- [ ] **Step 3: Wire the worker**

In `server/mac/workermain.cpp`:

(a) Replace `#include "BrokerLink.h"` (once) with `#include "BrokerLink.h"\n#include "CGEventPoster.h"`, and replace `#include "MacWorker.h"` (once) with `#include "MacInputEnvironment.h"\n#include "MacWorker.h"`, and replace `#include "Permissions.h"` (once) with `#include "Permissions.h"\n#include "PlannedInputSink.h"`.

(b) Replace the comment line `/** Input arrives with the screen capture work: this build only counts it. */` (once) with `/** The test-pattern worker never posts input: it only counts it (Ruling R2 of plan 2b-ii). */`.

(c) Replace the line `    const auto attempt = [&] {` (once) with:

```cpp
    // Real input only with real capture: a test-pattern worker (the tests, old scripts) never moves this Mac's pointer.
    const auto makeInput = [useCapture]() -> std::unique_ptr<KRdp::InputSink> {
        if (!useCapture) return std::make_unique<LoggingInput>();
        qInfo() << "Input: events are posted to this Mac through CGEvent";
        return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeCGEventPoster(), KRdp::makeMacInputEnvironment());
    };
    const auto attempt = [&] {
```

(d) Replace `worker = std::make_unique<KRdp::MacWorker>(makeSource(), std::make_unique<LoggingInput>(),` (once) with `worker = std::make_unique<KRdp::MacWorker>(makeSource(), makeInput(),`.

In `server/mac/CMakeLists.txt` replace `target_link_libraries(farside-worker PRIVATE KRdpMacCapture KRdpMacWorker KRdp Qt6::Core)` (once) with `target_link_libraries(farside-worker PRIVATE KRdpMacCapture KRdpMacInput KRdpMacWorker KRdp Qt6::Core)`.

- [ ] **Step 4: Build and run the Mac suite**

Sync, build, run the whole Mac suite (helper `build` then `test`, or the unsigned block). Expected: builds clean; `MacInputEnvironmentTest` passes and prints one `locked ... usLayout ...` line; every earlier test unchanged (52/52 with this one; `MacWorkerTest` still uses its own fake input and the test pattern, so nothing posts). Run the worker binary's `--help` only if the build shows a link error; do NOT start the worker in capture mode (Steve-only).

- [ ] **Step 5: Linux sets (nothing shared changed) and boundary**

"The Linux sets": unit 172/172, loopback 15/15, boundary clean.

- [ ] **Step 6: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/MacInputEnvironment.mm server/mac/workermain.cpp server/mac/CMakeLists.txt autotests/MacInputEnvironmentTest.cpp autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac worker: real input behind --source capture, lock and layout read from the session" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] Mac suite 52/52 (46 + Tasks 11 to 16: Keymap, SdkTest, Planner, Sink, Mapping, Environment); [ ] Linux sets unchanged and green; [ ] the worker was NOT started in capture mode by any agent; [ ] committed; [ ] no background task left running.

---

### Task 16b: Accessibility revoked during a session ends the session

**Built and tested:** Mac (fake `Permissions`, hardware encoder so the `gpu` label, like `MacWorkerTest`). **Untested after it:** whether a real `AXIsProcessTrusted` turns false in a running process when the switch is turned off in System Settings (live G-B13). Decision D5 (Steve: add the check), Ruling R21.

**Files:**
- Modify: `server/mac/MacWorker.h`, `server/mac/MacWorker.cpp`
- Create: `autotests/MacWorkerPermissionWatchTest.cpp`
- Modify: `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: `Permissions` / `PermissionState` / `PermissionKind` (`server/mac/Permissions.h`, 2b-i: `check()` const, never prompts; `PermissionState{screenRecording, accessibility}`; `missingTokens()`), `MacWorker::setPermissions`, `MacWorker::denyPermissions` (private; it sends `Error` with `ConsoleWorkerWire::PermissionMissingError + ": " + tokens` and calls `finish(1)`), `MacWorker::finish` (releases every held key and button through `InputSink::releaseAll`).
- Produces: `static constexpr int MacWorker::PermissionRecheckMs = 3000;`, `void MacWorker::setPermissionRecheckInterval(int milliseconds)` (tests only, before `start()`), private `void recheckPermissions()` and `QTimer m_permissionTimer`. Behaviour: once `start()` has passed the permission gate and a `Permissions` object is set, a repeating timer calls `m_permissions->check()`; when `.accessibility` is false the worker logs `macOS no longer allows this worker: Accessibility` and calls `denyPermissions(PermissionState{true, false}.missingTokens())`, which is the same refusal path as a missing permission at connect time (the broker's `ConsoleWorkerEndpoint` turns the `permission-missing` Error into `permissionMissing`, the client is disconnected, the next connection is refused with the permission message, launchd restarts the worker). `finish()` stops the timer. Only Accessibility is rechecked (a lost Screen Recording permission already ends capture through `sourceFailed`). No wire change.

- [ ] **Step 1: Write the failing test**

Create `autotests/MacWorkerPermissionWatchTest.cpp`:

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
#include "MacWorker.h"
#include "Permissions.h"
#include "TestPatternSource.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;

namespace
{
constexpr int Interval = 100; // ms; every positive wait below is at least 30 times this, every negative wait covers 5 intervals

class FakePermissions final : public Permissions
{
public:
    PermissionState state{true, true};
    mutable int checks = 0;
    PermissionState check() const override
    {
        ++checks;
        return state;
    }
    void request(PermissionKind) override {}
};

class CountingInput final : public InputSink
{
public:
    explicit CountingInput(std::shared_ptr<int> releases)
        : m_releases(std::move(releases))
    {
    }
    void inject(const Wire::Input &, const QPointF &) override {}
    void releaseAll() override { ++*m_releases; }

private:
    std::shared_ptr<int> m_releases;
};

struct Rig {
    QTemporaryDir directory;
    QLocalSocket broker;
    Wire::Deframer deframer;
    std::shared_ptr<FakePermissions> permissions = std::make_shared<FakePermissions>();
    std::shared_ptr<int> releases = std::make_shared<int>(0);
    std::unique_ptr<MacWorker> worker;

    Rig()
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<TestPatternSource>(QSize(640, 480)), std::make_unique<CountingInput>(releases), Wire::EncoderCaps{});
        worker->setPermissions(permissions);
        worker->setPermissionRecheckInterval(Interval);
        worker->start(pair.client, 501);
    }
    /** True once the broker side has read the permission refusal for Accessibility. */
    bool sawAccessibilityRefusal()
    {
        deframer.feed(broker.readAll());
        while (const auto record = deframer.next()) {
            if (record->kind == Wire::Kind::Error && record->payload == QByteArray(Wire::PermissionMissingError.data()) + ": accessibility") return true;
        }
        return false;
    }
};
}

class MacWorkerPermissionWatchTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void revokingAccessibilityEndsTheSessionWithThePermissionRefusal()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(rig.permissions->checks >= 2); // it is being watched
        QCOMPARE(finished.size(), 0);
        rig.permissions->state.accessibility = false;
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 1); // launchd restarts the worker
        QTRY_VERIFY(rig.sawAccessibilityRefusal());
    }

    void aGrantedPermissionKeepsTheSessionAlive()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(rig.permissions->checks >= 3);
        QTest::qWait(5 * Interval);
        QCOMPARE(finished.size(), 0);
        QVERIFY(!rig.sawAccessibilityRefusal());
    }

    void revokingReleasesWhatIsHeld()
    {
        Rig rig;
        QTRY_VERIFY(rig.permissions->checks >= 1);
        QCOMPARE(*rig.releases, 0);
        rig.permissions->state.accessibility = false;
        QTRY_VERIFY_WITH_TIMEOUT(*rig.releases >= 1, 3000); // finish() releases every key and button
    }

    void aLostScreenRecordingPermissionIsNotThisChecksBusiness()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.permissions->state.screenRecording = false; // capture failure ends the session through sourceFailed, not here
        QTRY_VERIFY(rig.permissions->checks >= 3);
        QTest::qWait(5 * Interval);
        QCOMPARE(finished.size(), 0);
    }

    void theDefaultRecheckIsThreeSeconds()
    {
        QCOMPARE(MacWorker::PermissionRecheckMs, 3000);
    }
};

QTEST_GUILESS_MAIN(MacWorkerPermissionWatchTest)
#include "MacWorkerPermissionWatchTest.moc"
```

Notes: a worker whose permissions are missing at `start()` never starts the timer (it ends at once, 2b-i); this test starts with both allowed. `finished.first().first()` is the exit code. The fake counts `check()` calls on the main thread only.

`autotests/MacTests.cmake`: append `krdp_mac_test(MacWorkerPermissionWatchTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)`. `autotests/TestLabels.cmake`: replace `MacVtEncoderTest MacWorkerTest MacWorkerSeamTest` (once, in the `gpu` list) with `MacVtEncoderTest MacWorkerTest MacWorkerSeamTest MacWorkerPermissionWatchTest`.

Sync and build on the Mac. Expected: FAIL to compile (`setPermissionRecheckInterval` is not a member of `MacWorker`).

- [ ] **Step 2: Implement**

In `server/mac/MacWorker.h`:

(a) Replace `    static constexpr int MaxLostPictures = 5;` (once) with:

```cpp
    static constexpr int MaxLostPictures = 5;

    /** While a session runs, macOS is asked this often whether Accessibility is still allowed (Decision D5, Ruling R21). */
    static constexpr int PermissionRecheckMs = 3000;
    /** Tests only: a shorter recheck interval. Before start(). */
    void setPermissionRecheckInterval(int milliseconds) { m_permissionTimer.setInterval(milliseconds); }
```

(b) Replace `    void denyPermissions(const QByteArray &tokens);` (once) with `    void denyPermissions(const QByteArray &tokens);
    /** Ends the session as a missing permission at connect time does, when Accessibility has been switched off since. */
    void recheckPermissions();`.

(c) Replace `    QTimer m_heartbeat;` (once) with `    QTimer m_heartbeat;
    QTimer m_permissionTimer;`.

In `server/mac/MacWorker.cpp`:

(d) Replace the constructor line `    connect(&m_heartbeat, &QTimer::timeout, this, [this] { m_outbox.heartbeat(); });` (once) with that line followed by:

```cpp
    m_permissionTimer.setInterval(PermissionRecheckMs);
    connect(&m_permissionTimer, &QTimer::timeout, this, [this] { recheckPermissions(); });
```

(e) In `start()`, replace `    requestPicture(); // a screen that has not changed sends nothing for the new encoder to start from` (once) with:

```cpp
    if (m_permissions) m_permissionTimer.start(); // a permission switched off later ends the session (Task 16b)
    requestPicture(); // a screen that has not changed sends nothing for the new encoder to start from
```

(f) In `finish()`, replace `    m_finished = true;\n    m_heartbeat.stop();` (once together) with `    m_finished = true;\n    m_heartbeat.stop();\n    m_permissionTimer.stop();`.

(g) Add after the function `denyPermissions` (before `void MacWorker::requestPicture()`):

```cpp
void MacWorker::recheckPermissions()
{
    if (m_finished || !m_permissions) return;
    if (m_permissions->check().accessibility) return;
    // Events posted without Accessibility are discarded silently: the person at the client would type into nothing. End the
    // session on the path of a permission that was missing at connect time (2b-i); no new record, no new wording.
    qWarning().noquote() << "macOS no longer allows this worker:" << permissionName(PermissionKind::Accessibility);
    denyPermissions(PermissionState{true, false}.missingTokens());
}
```

- [ ] **Step 3: Run the test on the Mac**

Sync, build, `ctest -R '^MacWorkerPermissionWatchTest$' --output-on-failure` (short `TMPDIR`). Expected: `Totals: 7 passed, 0 failed` (5 test functions + 2). To prove the main test can fail: temporarily delete the `if (m_permissions) m_permissionTimer.start();` line, rebuild, run: `revokingAccessibilityEndsTheSession...` and `revokingReleasesWhatIsHeld` FAIL (no `finished`, no release) and `aGrantedPermissionKeepsTheSessionAlive` FAILS at `checks >= 3`; restore with `git checkout server/mac/MacWorker.cpp` and re-apply (e) only if the checkout dropped it (commit first, then do the red run on the committed file and `git checkout` it back). Record both results in the commit message body.

- [ ] **Step 4: Whole Mac suite, Linux sets, boundary**

Whole Mac suite (helper `test`): 53/53 (52 + this one), nothing else changed (`MacWorkerTest`, `MacWorkerSeamTest` still pass: they set no `Permissions`, or a fake whose `check()` stays allowed). Linux sets: nothing shared changed: unit 172/172, loopback 15/15, boundary clean.

- [ ] **Step 5: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add server/mac/MacWorker.h server/mac/MacWorker.cpp autotests/MacWorkerPermissionWatchTest.cpp autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac worker: end the session when Accessibility is switched off while it runs" \
  -m "Red/green shown: without the timer start the revoke tests fail; with it all 5 pass." \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacWorkerPermissionWatchTest` 5/5 on the Mac; [ ] the red run was seen; [ ] Mac suite 53/53; Linux sets unchanged and green; [ ] committed; [ ] no background task left running. Live check: G-B13.

---

### Task 17: Worker-level tests: the whole input path with no real posting

**Built and tested:** Mac (hardware encoder, so the `gpu` label, as `MacWorkerTest`). **Untested after it:** posting; real macOS state.

**Files:**
- Create: `autotests/MacWorkerInputTest.cpp`
- Modify: `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: `MacWorker` (`MacWorker(std::unique_ptr<FrameSource>, std::unique_ptr<InputSink>, const ConsoleWorkerWire::EncoderCaps &)`, `start(qintptr, quint32)`, `requestStop()`, signal `finished(int)`), `TestPatternSource(QSize)`, `PlannedInputSink`, `EventPoster`, `InputEnvironment` (Task 14), `ConsoleWorkerWire::{frame, ControlState, Kind::Stop, Input, Deframer, videoFrame}`, `LocalPair` (`autotests/LocalPair.h`).
- Produces: nothing new in the product; evidence that a wire record reaches a recorded `PlannedEvent`, and that every way a connection ends releases what is held.

- [ ] **Step 1: Write the tests**

Create `autotests/MacWorkerInputTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <climits>
#include <memory>

#include "ConsoleWorkerWire.h"
#include "InputEnvironment.h"
#include "LocalPair.h"
#include "MacWorker.h"
#include "PlannedInputSink.h"
#include "TestPatternSource.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;

namespace
{
using EventLog = std::shared_ptr<QList<PlannedEvent>>;

class RecordingPoster final : public EventPoster
{
public:
    explicit RecordingPoster(EventLog log)
        : m_log(std::move(log))
    {
    }
    void post(const PlannedEvent &event) override { m_log->append(event); }

private:
    EventLog m_log;
};

class FakeEnvironment final : public InputEnvironment
{
public:
    InputContext current;
    InputContext context() const override { return current; }
    bool secureInputEnabled() const override { return false; }
};

QStringList g_messages;
QtMessageHandler g_previousHandler = nullptr;
void captureMessage(QtMsgType, const QMessageLogContext &, const QString &message)
{
    g_messages.append(message);
}
struct LogCapture {
    LogCapture()
    {
        g_messages.clear();
        g_previousHandler = qInstallMessageHandler(captureMessage);
    }
    ~LogCapture() { qInstallMessageHandler(g_previousHandler); }
};

/** A worker over a real socket pair with the real sink and a recording poster; the screen is the test pattern (1:1 pixels and points). */
struct Rig {
    QTemporaryDir directory;
    QLocalSocket broker;
    Wire::Deframer deframer;
    bool pictureSeen = false;
    EventLog events = std::make_shared<QList<PlannedEvent>>();
    std::shared_ptr<FakeEnvironment> environment = std::make_shared<FakeEnvironment>();
    std::unique_ptr<MacWorker> worker;

    Rig()
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<TestPatternSource>(QSize(640, 480)),
                                             std::make_unique<PlannedInputSink>(std::make_unique<RecordingPoster>(events), environment),
                                             Wire::EncoderCaps{});
        worker->start(pair.client, 501);
    }
    /** The worker maps pointer input only once it knows the screen: wait for its first picture. */
    bool gotPicture()
    {
        deframer.feed(broker.readAll());
        while (const auto record = deframer.next()) {
            if (Wire::videoFrame(*record)) pictureSeen = true;
        }
        return pictureSeen;
    }
    void control(quint64 generation, bool active) { broker.write(Wire::frame(Wire::ControlState{generation, active})); }
    void send(const Wire::Input &input) { broker.write(Wire::frame(input)); }
    void key(quint32 evdev, bool down)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
        input.nativeScanCode = evdev;
        send(input);
    }
    void mouse(QEvent::Type type, double x, double y, Qt::MouseButton button = Qt::NoButton)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Mouse;
        input.eventType = type;
        input.position = QPointF(x, y);
        input.button = button;
        send(input);
    }
};
}

class MacWorkerInputTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void wireRecordsBecomePlannedEventsAndNeedControl()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.key(125, true); // nobody has control yet: ignored
        rig.control(1, true);
        rig.key(125, true); // Windows key
        rig.key(46, true); // C
        rig.key(46, false);
        rig.key(125, false);
        rig.mouse(QEvent::MouseMove, 200, 100);
        QTRY_COMPARE(rig.events->size(), 5);
        const QList<PlannedEvent> &events = *rig.events;
        QCOMPARE(events[0].keyCode, quint16(Key::Command));
        QCOMPARE(events[1].keyCode, quint16(Key::ANSI_C));
        QCOMPARE(events[1].flags, Flag::Command);
        QCOMPARE(events[3].flags, quint64(0));
        QVERIFY(events[4].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(events[4].point, QPointF(200, 100));
    }

    void aClickReachesTheMacAtTheMappedPlaceAfterItsMove()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.control(1, true);
        rig.mouse(QEvent::MouseButtonPress, 300, 200, Qt::LeftButton);
        rig.mouse(QEvent::MouseButtonRelease, 300, 200, Qt::LeftButton);
        QTRY_COMPARE(rig.events->size(), 3);
        QVERIFY((*rig.events)[0].kind == PlannedEvent::Kind::MouseMove);
        QVERIFY((*rig.events)[1].kind == PlannedEvent::Kind::MouseButton && (*rig.events)[1].down);
        QCOMPARE((*rig.events)[1].point, QPointF(300, 200));
        QVERIFY((*rig.events)[2].kind == PlannedEvent::Kind::MouseButton && !(*rig.events)[2].down);
    }

    // Disconnect, the broker's Stop, SIGTERM and losing control all end with the button and the key released, in that order.
    void disconnectStopSigtermAndControlLossReleaseWhatIsHeld()
    {
        enum class End { Disconnect, Stop, Sigterm, ControlLoss };
        for (const End end : {End::Disconnect, End::Stop, End::Sigterm, End::ControlLoss}) {
            Rig rig;
            QTRY_VERIFY(rig.gotPicture());
            rig.control(1, true);
            rig.key(29, true); // Control
            rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
            QTRY_COMPARE(rig.events->size(), 3); // key, move, button
            switch (end) {
            case End::Disconnect:
                rig.broker.abort();
                break;
            case End::Stop:
                rig.broker.write(Wire::frame(Wire::Kind::Stop));
                break;
            case End::Sigterm:
                rig.worker->requestStop(); // what workermain does on SIGTERM
                break;
            case End::ControlLoss:
                rig.control(2, false);
                break;
            }
            QTRY_COMPARE_WITH_TIMEOUT(rig.events->size(), 5, 5000);
            const QList<PlannedEvent> &events = *rig.events;
            QVERIFY2(events[3].kind == PlannedEvent::Kind::MouseButton && !events[3].down, qPrintable(QString::number(int(end))));
            QCOMPARE(events[3].flags, Flag::Control);
            QCOMPARE(events[4].keyCode, quint16(Key::Control));
            QVERIFY(!events[4].down);
            QCOMPARE(events[4].flags, quint64(0));
            QTest::qWait(50);
            QCOMPARE(rig.events->size(), 5); // nothing is released twice
        }
    }

    void garbageDoesNotEndTheWorkerOrReachTheMac()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.control(1, true);
        Wire::Input relative;
        relative.type = Wire::Input::Type::RelativePointer;
        relative.eventType = QEvent::MouseMove;
        relative.position = QPointF(5, 5);
        rig.send(relative);
        rig.key(0xFFFFFFFFu, true);
        rig.key(0, true); // neither a scancode nor a keysym
        Wire::Input wheel;
        wheel.type = Wire::Input::Type::Wheel;
        wheel.eventType = QEvent::Wheel;
        wheel.position = QPointF(1e30, -1e30); // far outside the picture: clamped by the worker
        wheel.angleDelta = QPoint(INT_MAX, INT_MIN);
        rig.send(wheel);
        QTRY_COMPARE(rig.events->size(), 1); // only the wheel got through, clamped
        QVERIFY((*rig.events)[0].kind == PlannedEvent::Kind::Scroll);
        QCOMPARE((*rig.events)[0].scrollX, -800); // wire INT_MAX right, clamped to 20 notches, negated for the Mac
        QCOMPARE((*rig.events)[0].scrollY, 800); // wire INT_MIN up
        QTest::qWait(150);
        QCOMPARE(finished.size(), 0);
    }

    void nothingTypedAppearsInAnyLogLine()
    {
        LogCapture capture;
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.environment->current = InputContext{true, false}; // locked, not U.S.: every key is refused and logged
        rig.control(1, true);
        rig.key(30, true);
        Wire::Input text;
        text.type = Wire::Input::Type::Key;
        text.eventType = QEvent::KeyPress;
        text.nativeVirtualKey = 0xDF; // sharp s
        rig.send(text);
        QTRY_VERIFY(std::any_of(g_messages.cbegin(), g_messages.cend(), [](const QString &message) { return message.startsWith(QStringLiteral("Key input refused")); }));
        QVERIFY(rig.events->isEmpty());
        const QRegularExpression refusal(QStringLiteral("^(Key input refused|Text input refused|Key input dropped|Input dropped): [A-Za-z. ]+; "
                                                        "secure input (on|off); [0-9]+ event\\(s\\) since the last line$"));
        for (const QString &message : std::as_const(g_messages)) {
            QVERIFY(!message.contains(QChar(0xDF)));
            const bool fromTheSink = message.startsWith(QStringLiteral("Key input")) || message.startsWith(QStringLiteral("Text input"))
                || message.startsWith(QStringLiteral("Input dropped"));
            if (fromTheSink) QVERIFY2(refusal.match(message).hasMatch(), qPrintable(message));
        }
    }
};

QTEST_GUILESS_MAIN(MacWorkerInputTest)
#include "MacWorkerInputTest.moc"
```

- [ ] **Step 2: Register and run**

`autotests/MacTests.cmake`: append `krdp_mac_test(MacWorkerInputTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)`. `autotests/TestLabels.cmake`: replace `MacWorkerSeamTest MacWorkerPermissionWatchTest` (once, in the `gpu` list, after Task 16b) with `MacWorkerSeamTest MacWorkerPermissionWatchTest MacWorkerInputTest`.

Sync to the Mac, build, `ctest -R '^MacWorkerInputTest$' --output-on-failure` (with the short `TMPDIR`).
Expected: PASS 5/5 first time, because Tasks 12 to 16b already built every piece. To prove the tests can fail (not only pass): temporarily comment out the `m_input->releaseAll();` line in `MacWorker::finish` (`server/mac/MacWorker.cpp`), rebuild, and run `-R '^MacWorkerInputTest$'`. Expected: `disconnectStopSigtermAndControlLossReleaseWhatIsHeld` FAILS at the Disconnect ending (events stay at 3: the sink's destructor is not reached while the worker lives); a failed `QTRY_COMPARE` ends the test function, so Stop and Sigterm are not reached in that run: to see each fail, move that ending first in the `for` list and re-run (they fail the same way); ControlLoss passes (its release is in `handle()`). Restore the line with `git checkout server/mac/MacWorker.cpp`, rebuild, and run again: PASS. Record both results in the commit message body.

- [ ] **Step 3: Whole Mac suite, then commit**

Run the whole Mac suite (helper `test`). Expected: 54/54 (53 + this one). Linux sets are untouched by this task.

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add autotests/MacWorkerInputTest.cpp autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac input: worker tests for the whole path, releases on every way a connection ends, and a log without the input" \
  -m "Red/green shown: with MacWorker::finish not releasing, the disconnect, stop and sigterm cases fail; restored, all pass." \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

**Definition of Done:** [ ] `MacWorkerInputTest` 5/5; [ ] the red run was seen and `MacWorker.cpp` is unchanged in the commit (`git show --stat HEAD` lists only the three test files); [ ] Mac suite 54/54; [ ] no background task left running.

---

### Task 18: Lock-screen typing investigation (live, with Steve)

This task has no product code. Its answer decides whether the rest of the plan can ship the product contract ("Console is the physical display in any state; the user unlocks remotely"). The spike proved typing into the real lock screen from a per-user LaunchAgent with a U.S. layout (2026-12-08). What is NOT proven is the same through this worker: signed with the self-made identity, hardened runtime, `PlannedInputSink`, `CGEventPoster`. The agent prepares each step, **Steve** runs those marked **Steve**, and the agent records results in `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/live-results.md` (create it with a heading and the date; the folder is outside the repository and not under version control). `$FA` is `~/dev/farside-spike/m2/src/scripts/mac/farside-agent.sh`; the worker agent's label is `io.github.westers.farside.worker.test`; `$B` is `~/dev/farside-spike/m2/build/bin`.

Preconditions: Tasks 11 to 17 (including 16b) committed and green on Hal and the Mac; the build helper running in Steve's Terminal (`~/farside-build-helper.sh`); the broker started by Steve as in 2b-i G3; Hal's `mac` profile; the Mac holds its display awake (`caffeinate -d -u -t 3600` started by Steve; display wake is plan 3, Ruling R14).

- [ ] **Step 1: Build, sign and load the new worker (agent, through the helper).**

```bash
export W=/home/westers/dev/krdp/.work/macos-server
export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX
export MAC=westers@192.168.48.20
rsync -a --exclude '/.git' --exclude '/build' --exclude '/.deps' --exclude '/.work' -e 'ssh -o BatchMode=yes' $W/ $MAC:dev/farside-spike/m2/src/
$W/scripts/mac/farside-build-request.sh reload
ssh -o BatchMode=yes $MAC 'tail -n 25 ~/dev/farside-spike/m2/logs/worker.log'
```

Pass: the build is clean, the helper reports the worker loaded, and `worker.log` shows `Input: events are posted to this Mac through CGEvent` and the usual `first stream sample` line. If the helper is not running, stop and report "Steve starts `~/farside-build-helper.sh`".

- [ ] **Step 2: Steve connects and checks the broker is up.** If the broker is not running: **Steve**, in Terminal 1 on the Mac (the command of 2b-i G3; the certificate files from 2a are still there):

```bash
export B=$HOME/dev/farside-spike/m2/build/bin; sudo "$B/farside-console-host" --worker "$B/farside-worker.app" --certificate /private/var/root/farside-test/server.crt --certificate-key /private/var/root/farside-test/server.key --address 192.168.48.20
```

Then Steve starts the Farside client on Hal and connects with the `mac` profile (the Mac is a test machine; no Hal rule applies to the server side). Pass: the Mac's desktop is on the Hal screen.

- [ ] **Step 3: Unlocked probe, Steve.** Steve opens TextEdit on the Mac (at the Mac, or by clicking from Hal if Step 3b passes), puts the cursor in a new document, and from Hal types `abc` and presses Return. Pass: `abc` and a new line appear in TextEdit. If nothing appears: the agent reads `worker.log` (`tail -n 40`): a line `Key input refused ...` means the planner refused (read the reason); no input line at all and no error means macOS discarded the events: check Accessibility (System Settings > Privacy & Security > Accessibility, Farside Worker on; it survives rebuilds per 2b-i G11). Stop and report; do not try other event taps.

- [ ] **Step 3b: Pointer probe, Steve.** Steve moves the Hal pointer over the Mac picture: the Mac's cursor follows within a frame or two (the cursor is drawn into the picture, D2). Pass: it follows.

- [ ] **Step 4: Lock, Steve.** At the Mac press Control-Command-Q (or, if Win reaches the Mac, Ctrl+Win+Q from the client). The agent then reads the lock state, read-only:

```bash
ssh -o BatchMode=yes $MAC 'ioreg -n Root -d1 | grep -i IOConsoleLocked'
```

Pass: `"IOConsoleLocked" = Yes` (or `true`). The lock screen is visible on Hal.

- [ ] **Step 5: Harmless typing at the lock screen, Steve. Not the password.** From Hal: click into the password field if needed, type exactly `aaa` (three lower-case a), then press Backspace three times. Press nothing else; never Return. Pass: three dots appear and disappear in the Hal picture.

- [ ] **Step 6: Read the evidence (agent, read-only).**

```bash
ssh -o BatchMode=yes $MAC 'grep -n -i "locked\|refused\|dropped\|secure input" ~/dev/farside-spike/m2/logs/worker.log | tail -n 20'
ssh -o BatchMode=yes $MAC 'defaults read ~/Library/Preferences/com.apple.HIToolbox.plist AppleCurrentKeyboardLayoutInputSourceID 2>&1 | tail -n 2'
```

Record in `live-results.md`: whether dots appeared; the line `Keyboard input while the Mac is locked; secure input on|off` (once); any refusal lines; the layout id (an id such as `com.apple.keylayout.US` is not a secret). Expected on a U.S. layout: one note line with `secure input on`, no refusal lines.

- [ ] **Step 7: Decide (agent writes the verdict; Steve unlocks the Mac at its own keyboard).**

| Observation | Verdict | What happens next |
|---|---|---|
| Dots appeared and vanished, no refusal | **PASS** | Continue with Task 19. |
| Refusal lines "not U.S." and the layout id is not `US`/`ABC` | **Layout** | The safe limitation of D4 works as designed. Steve switches the Mac to U.S. or ABC (System Settings > Keyboard > Input Sources), reconnects and repeats Steps 4 to 6 once. |
| No refusal line, no dots, the note line present (events were posted and macOS discarded them) | **FAIL: the worker cannot type at the lock screen** | STOP. Do not try other taps, certificates or permission changes. Record the log lines and the signed-build state (`codesign -d -r- $B/farside-worker.app`, read-only) and report to the controller. Per the product contract a Console that cannot be unlocked remotely is a release blocker for macOS, not an accepted limitation, unless Steve decides otherwise (D6). The spike's probe typed successfully from a differently signed program, so the follow-up is to compare the two (hardened runtime, the `disable-library-validation` entitlement, event tap, the HID source state) in a separate investigation. |
| Dots appeared but Backspace did not remove them | **Partial** | Record; continue to Task 19 B10 (the password path only needs letters, digits and Return); open a defect for Backspace at the lock screen. |

**Definition of Done:** [ ] verdict recorded in `live-results.md` with the log lines (no key, no password); [ ] the Mac is unlocked again; [ ] no background task left running by the agent (the broker, the worker agent, the helper and `caffeinate` are Steve's and stay as they are); [ ] on FAIL the plan stops here and the controller is told.

---

### Task 19: Live gate B (Steve at Hal and at the Mac)

The agent prepares the sheet and records results in `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/live-results.md`; **Steve** performs each step; nothing is typed or clicked by an agent. Pass criteria were written before the run. Same preconditions and `$FA`, `$B`, `$MAC` as Task 18 (the worker built in Task 18 Step 1 is the one under test; if code changed since, repeat Step 1 of Task 18). Steve types the password himself on the client and never tells an agent what it is.

| Step | Who | What | Pass when |
|---|---|---|---|
| **G-B1** build, load, connect | agent, Steve | Task 18 Steps 1 and 2 | worker log shows `Input: events are posted ...`; the Mac desktop is on Hal. |
| **G-B2** pointer accuracy | Steve | Move the Hal pointer to the four corners and the centre of the Mac picture; open the Apple menu (top left), click the clock (top right), hover the Dock (bottom), click the red close button of a small window. | the Mac pointer reaches each corner (within about 2 px: the cursor in the picture touches the edge); the Apple menu, the clock and the close button respond to a click on the first try; no click lands visibly off its target. This also checks the Retina mapping. |
| **G-B3** clicks and drags | Steve | In Finder: click selects; double-click opens a folder; right-click opens a context menu; drag a window by its title bar; drag-select a rectangle on the desktop; in TextEdit triple-click selects a paragraph; Shift-click extends a selection; Command-click (Win-click) in Finder adds to a selection. | every action does what it does with the Mac's own mouse; a double-click that is slower than about half a second is NOT a double-click. |
| **G-B4** scroll | Steve | In a long document or web page: wheel down, wheel up, tilt/shift-wheel for horizontal if the client has it, a fast flick, a single notch. | wheel down moves the content up (as on Hal), both ways, at a usable speed (one notch moves about 40 px). If the direction is wrong, the agent flips the single negation in `InputPlanner::planWheel` (Ruling R8, Decision D1) and the step is repeated; record which. If a notch is too fast or slow, change `InputPlannerOptions::pixelsPerNotch` in the one place the sink is built (`workermain.cpp` passes the default today) and repeat. Record whether the Mac's natural-scrolling setting changes the direction (Decision D1). |
| **G-B5** typing | Steve | In TextEdit: type a sentence with capitals; `0123456789`; the shifted row `!@#$%^&*()`; ``-=[]\;',./` ``; Tab, Return, Backspace, forward Delete (Del key); arrows, Home, End, PageUp, PageDown; the keypad digits with and without Num Lock on the client; Caps Lock on, type letters, Caps Lock off. | each character appears as typed on a U.S. keyboard; Caps Lock turns letters to capitals and back (if it does NOT, record "Ruling R5 plan B needed" and the agent sets `capsLockAsFlag = true` in the one place the sink is built and repeats). Note what Home/End/PageUp do in TextEdit (Mac's own meaning: Home goes to the top of the document, as on any Mac). |
| **G-B6** modifiers and shortcuts | Steve | In TextEdit: Win+A (Command-A, select all), Win+C, Win+V, Win+Z, Win+Shift+Z; Alt+Left/Right (Option: word jump); Alt+Backspace (Option-Delete: delete a word); Shift+arrows selection; Ctrl+A / Ctrl+E (Control: line start and end in Mac text fields); Win+Space (Spotlight); Win+Tab (app switcher: hold Win, tap Tab). | each acts as the Mac shortcut named (Ruling R1). Record anything Hal's own desktop swallows before it reaches the Mac (for example Win on Plasma): the client's shortcut-inhibit prompt is the client's matter, not a server defect. |
| **G-B7** function, lock, menu, system and JIS keys (Decision D4, Rulings R15 to R19) | Steve | (a) F1 to F12 once each in TextEdit (on a Mac they may mean brightness, volume or Mission Control depending on the keyboard setting); Escape; Insert (Help). (b) NumLock, ScrollLock, PrintScreen, Pause, Menu: in System Settings > Keyboard > Keyboard Shortcuts pick any shortcut, click its key field to record, and press each of the five once from Hal. (c) Media keys on the client's keyboard, if it has them: volume down, volume up, mute, play/pause, next, previous; hold a volume key. For play/pause, next and previous open Music (or QuickTime) with a track first. (d) JIS keys (Ro, Katakana, keypad comma): only with a JIS keyboard on the client, else record "not tested". Brightness keys cannot be sent by an RDP client (WinPR yields no code) and are not testable. | (a) F-keys behave as the Mac treats F-key presses with no Fn (record each; F13 and above are inert on a Mac keyboard). (b) the recorder shows keypad Clear for NumLock, F14 for ScrollLock, F13 for PrintScreen, F15 for Pause and the contextual-menu key for Menu; if one shows something else, or Menu opens no menu in an app that has a context menu, record it: Rulings R16, R17 are single table rows that Steve may reverse. (c) each press changes the Mac's output volume by one step (the volume overlay shows in the picture), mute toggles, a held volume key keeps changing it, play/pause, next and previous act on the player; if nothing happens, the NX path (Ruling R15) is not accepted from this worker: record the `worker.log` lines, stop that part and open a defect (everything else is unaffected). (d) recorded as tested or "not tested: no JIS keyboard"; the HANDOFF entry must say which. In every case nothing may break or stay stuck. **Confirmable only here:** R15 (NX events accepted), the F-key identities of R16, R17 (Menu does something), R18 (needs a JIS keyboard), held-volume repeat, and the Mac's meaning of F1 to F12. |
| **G-B8** forced disconnect with keys and button held | Steve | Hold the Win key and the left mouse button (drag started on the desktop), then kill the client process on Hal (`kill -9` of the Farside client, or unplug the network). At the Mac: type `abc` in TextEdit with its own keyboard and click once. | the Mac types plain `abc` (not shortcuts), the click is a plain click, no drag is in progress. The agent also reads `worker.log`: the worker logged the lost connection and restarted by launchd as in 2b-i. |
| **G-B9** SIGTERM with a key held | Steve | Reconnect; hold Control; **Steve** runs `launchctl kill SIGTERM gui/$(id -u)/io.github.westers.farside.worker.test` (over ssh from Hal or at the Mac) while holding it. At the Mac type `abc` with its own keyboard. | plain `abc`; the worker was restarted by launchd within 3 s (2b-i G8) and the client reconnects or is refused with a message. |
| **G-B10** lock and unlock from Hal | Steve | The lock probe of Task 18 passed. Connect, lock the Mac, wait for the lock screen on Hal, type the real password on the client and press Return once. The agent polls `ioreg -n Root -d1 \| grep -i IOConsoleLocked` over ssh every 2 s for 20 s. | `IOConsoleLocked` goes from Yes to No within about 10 s and the desktop is on Hal. The password appears in no file: the agent greps `worker.log` and the broker log (as the `B11` step does) after the run. |
| **G-B11** wrong password, and nothing logged | Steve | Lock again. Type a deliberately wrong, distinctive password such as `Zq7!notmypassword` and Return (once). Then the right one (G-B10 again). The agent, afterwards: `ssh $MAC 'grep -c -F "Zq7" ~/dev/farside-spike/m2/logs/worker.log ~/dev/farside-spike/m2/logs/*.log'` and the broker's log. | the wrong password is refused by macOS (the lock screen shakes) and the Mac stays locked; the grep count is 0 in every file; a correct password then unlocks. The wrong string is not secret (a test string), so the agent may grep for it; the real password is never grepped for and never written. |
| **G-B12** non-U.S. layout refusal (optional) | Steve | Switch the Mac's input source to another layout (for example German), lock, type `abc` from Hal at the lock screen, switch back. | nothing is typed; `worker.log` has `Key input refused: the Mac is locked and its keyboard layout is not U.S.` and no key or character; with the Mac unlocked, typing on that layout works as Unicode text. Switch back to U.S. afterwards. |
| **G-B13** Accessibility revoked mid-session (Decision D5, Ruling R21) | Steve, agent | Connected with the Mac unlocked, Steve switches Farside Worker OFF in System Settings > Privacy & Security > Accessibility (at the Mac). The agent reads `worker.log` (read-only) after about 10 s. Steve switches it back ON afterwards and reconnects. | within about 5 s (3 s recheck plus the poll) the client is disconnected and `worker.log` has `macOS no longer allows this worker: Accessibility`; a reconnect while it is still OFF is refused with the permission message (the 2b-i path); after it is ON again a new connection works and input arrives. If the log line never appears (macOS reports a running process as still trusted until it restarts), record it: the recheck then only helps after a restart and Gap 12 stays open. |
| **G-B14** cleanup | Steve, agent | `$FA unload`; Ctrl-C the broker; stop the helper (Ctrl-C) if no more builds are planned; the agent lists new crash reports (read-only): `ls ~/Library/Logs/DiagnosticReports /Library/Logs/DiagnosticReports 2>/dev/null \| grep -i farside` and removes nothing it did not create. | no new Farside crash report; the Mac is unlocked, no key or button stuck (Steve presses a few keys on the Mac keyboard). |

If any criterion fails: stop and report with log excerpts (no keys, no passwords); do not retry with different permissions, signing or trust settings. A failure that is a defect in the planner or sink (a wrong key, a wrong flag) is fixed in a new task with a unit test first, then the step is repeated.

**[Jev] step (bounded judgment, after the run):** the agent gathers every line of `worker.log` written during the run (`ssh $MAC 'sed -n "/Input: events are posted/,\$p" ~/dev/farside-spike/m2/logs/worker.log'`), then each line is classified "indicates an input problem: yes/no" against the evidence of the line itself; the "yes" lines go into `live-results.md` for the investigator. Jev classifies; it does not decide pass or fail.

**Definition of Done:** [ ] every step has a recorded result in `live-results.md`, with the Ruling it touched (R1, R4, R5, R8, R11, R15 to R18, R21); [ ] the sign of the scroll and the Caps Lock mode are recorded as decided, and for every key class of G-B7 (a) to (d) whether it worked, did not work, or was not tested; [ ] no stuck key after G-B8, G-B9 (Steve confirms in writing in the file); [ ] the Mac is unlocked and the signing and worker state is as before; [ ] no background task left by the agent.

---

### Task 20: Whole-branch review, full gates, documentation

**Built and tested:** Hal, Mac, Sol (Linux full suite). This task is run by the controller with one reviewer subagent on the most capable model, then fix rounds, then agents for the gates.

**Files:**
- Modify (inside the worktree, committed): `docs/superpowers/plans/2026-12-09-farside-macos-2b-screen-and-input.md` (a one-paragraph pointer under "2b-ii (outline)"), `docs/superpowers/specs/2026-12-08-farside-macos-server-design.md` (section 4.5, only where gate B changed a statement), `.superpowers/sdd/2026-12-10-farside-macos-2b-ii-input/progress.md` (the SDD ledger: `.superpowers/` is git-ignored, so it is edited but never `git add`ed)
- Modify (outside the worktree, not committed by an agent): `/home/westers/dev/farside/HANDOFF-CODEX.md` (new entry at the top of section 8)
- Create (outside the worktree): `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/{live-results.md,sol/,mac/}`

- [ ] **Step 1: Whole-branch review.** A fresh reviewer (most capable model, no knowledge of this conversation) gets: the range `git diff 7a2479dd..HEAD` of `macos-server` (2b-ii only), this plan, the Review Focus list, and the instruction "report Critical, Important, Minor with file and line; verify every claim against the code". Everything under `server/mac/` and the tests is in scope; the shared server code is not touched by 2b-ii and must show an empty diff: `git diff 7a2479dd..HEAD --stat -- server/*.cpp server/*.h src/` lists nothing (the reviewer confirms). **[Jev] pre-step (evidence first, then a bounded judgment):** the agent lists every log call in the 2b-ii files with `grep -n -E "qDebug|qInfo|qWarning|qCritical" server/mac/CGEventPoster.mm server/mac/MacInputEnvironment.mm server/mac/PlannedInputSink.cpp server/mac/InputPlanner.cpp server/mac/MacKeymap.cpp server/mac/workermain.cpp`; each hit (the line with its arguments) is classified "an argument is derived from the client's input: yes/no". Any "yes" goes to the reviewer as a lead. Specific questions: does any log call receive a value derived from input; is every path that ends the worker (`finish`, destructor, `requestStop`) reaching `releaseAll`; can the coalescing timer fire after the sink is destroyed; are `heldFlags()` and the planner's state consistent after a refused press; does `MacWorker::inject` still drop pointer input with no screen.

- [ ] **Step 2: Fix rounds.** Each Critical or Important finding is fixed in its own commit with a failing unit test first (red shown, then green), by a fresh implementer; Minor findings are listed in the ledger, fixed only if one line. Re-review of a fix wave is a scoped review of that diff.

- [ ] **Step 3: Linux sets on Hal** ("the Linux sets"). Expected: unit 172/172, loopback 15/15, boundary clean.

- [ ] **Step 4: Mac full suite** (helper `test`, or the unsigned block). Expected: 54/54 plus any test added by fix rounds. Save the output to `/home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/mac/ctest.txt`.

- [ ] **Step 5: Sol full gate** (Linux; the same method as 2b-i; the baseline there was 205/206 with the single miss `WorkerEndToEndTest` HEVC resize caused by Sol's GPU memory held by `llama-server`, reproduced on the 2a baseline: that miss is an environment fact, not a regression, and must be the only one). Commands, from Hal:

```bash
export W=/home/westers/dev/krdp/.work/macos-server
TIP=$(git -C $W rev-parse HEAD)
ssh -o BatchMode=yes sol 'mkdir -p /var/tmp/farside-mac1/krdp-2bii /var/tmp/farside-mac1/kpipewire-src /var/tmp/farside-mac1/krdp-client'
git -C /home/westers/dev/kpipewire archive c8da9c6 | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/kpipewire-src'
git -C /home/westers/dev/krdp-client archive main | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/krdp-client'
git -C $W archive $TIP | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/krdp-2bii'
ssh -o BatchMode=yes sol 'bash -s -- 2bii' < /home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer/sol-gate.sh
mkdir -p /home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/sol
echo "tip $TIP (macos-server), Release -j1" > /home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/sol/TIP.txt
scp -o BatchMode=yes 'sol:/var/tmp/farside-mac1/logs-2bii/{results,totals,ctest,build,configure}.txt' /home/westers/dev/farside/evidence/2026-12-10-macos-2b-ii/sol/
```

(read `sol-gate.sh` first, as in 2a, to confirm it takes the tree from `krdp-<label>` and writes `logs-<label>`; it needs the KPipeWire source the same way as before.) Expected: the three new Linux tests (`MacKeymapTest`, `MacInputPlannerTest`, `MacPlannedInputSinkTest`) pass on Sol, and the only failure is the known HEVC-resize timeout. The `ctest` run is long (about 25 minutes at `-j1`): it is run to completion in the foreground by one agent. Then clean up Sol, naming each path: `rm -rf -- /tmp/fm1 /tmp/fm1t /var/tmp/farside-mac1` (own scratch only; never `$HOME`, never apt).

- [ ] **Step 6: Documentation.**
  - The 2b plan's outline: under the heading `# 2b-ii (outline): real input and the unlock gate` add one sentence: "Superseded by `docs/superpowers/plans/2026-12-10-farside-macos-2b-ii-input.md`, which is the plan that was executed."
  - Spec section 4.5: add the two facts gate B settled (the scroll rule as decided, Caps Lock mode as decided) and "typing at the lock screen is U.S./ABC layouts only" if gate B confirmed it; leave everything else.
  - `HANDOFF-CODEX.md` section 8: a new top entry, newest first, in the file's style: what was built (the three layers), the test counts, what gate B proved and did not (name every step that was not run), the rulings R1 to R22 with the ones Steve should review (R15 to R19: the media-key path and every stand-in key), the decisions D1 to D6 with their outcome, which key classes of G-B7 were and were not tested (JIS keys need a JIS keyboard; brightness cannot be sent), the commit range, the open items (Gaps and risks below), and that nothing is pushed or merged.
  - Evidence folder: `live-results.md` complete; `sol/` and `mac/` as above.
  - SDD ledger: one line per task and per fix round, deferred minors, rulings.

- [ ] **Step 7: Cleanup pass** (CLAUDE.md housekeeping; list every target before removing it): the Mac: `~/dev/farside-spike/m2/tmp` scratch from this plan's test runs and `/tmp/fm2` (own files only), after copying any log the evidence needs into the evidence folder; Hal: no scratch of this plan outside `$W/build` and `/tmp/m1`, which stay; Sol: done in Step 5. Cores: `ls /Library/Logs/DiagnosticReports ~/Library/Logs/DiagnosticReports` on the Mac (read-only) for new Farside reports. List the unmerged branch `macos-server` for Steve; do not delete it.

- [ ] **Step 8: Commit and report.**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add docs/superpowers/plans/2026-12-09-farside-macos-2b-screen-and-input.md docs/superpowers/specs/2026-12-08-farside-macos-server-design.md
git commit -m "docs: 2b-ii wrap-up: plan pointer, spec 4.5 facts from gate B" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

- [ ] **Step 9: Merge (Decision D6, Ruling R22: Steve said "merge if all goes well").** Only if gate B (Tasks 18 and 19) passed with no open Critical or Important finding, the Sol gate shows only the known environment miss, and the reviewer's Critical and Important findings are fixed. Otherwise stop, report, and leave the branch alone. Checks and the merge, in the main checkout (read each result before the next command):

```bash
cd /home/westers/dev/krdp
git status --short -- . ':!docs/issues' | head        # nothing tracked may be modified
git branch --show-current                             # must print: master
git merge-base --is-ancestor master macos-server && echo "fast-forward possible"
git merge --ff-only macos-server
git log --oneline -3 && git rev-parse --short master macos-server    # the two hashes must be equal
```

If `--ff-only` refuses (master moved), stop and report; do not merge with a merge commit, rebase or force. No push, no tag, no `git branch -d`, no worktree removal: the branch is not pushed, so by the housekeeping rule it stays (list it for Steve). The main checkout is Hal's source tree: run the merge only when no build or test is running there, and never touch its `build/` or `.deps/`. Record the hashes in the ledger and the HANDOFF entry.

Then the controller reports to Steve what was merged (hash range) and what was not tested.

**Definition of Done:** [ ] reviewer's Critical and Important findings fixed and re-verified; [ ] Hal unit 172/172 (or the new total), loopback 15/15, boundary clean; [ ] Mac suite all green; [ ] Sol gate: only the known environment miss, evidence copied; [ ] HANDOFF entry and evidence written; [ ] cleanup pass done and reported (what was found, what was removed, what is left for Steve); [ ] merged into local `master` by fast-forward (hashes recorded) or the reason it was not; [ ] no background task left running; [ ] nothing pushed.

---

## What Steve can do when 2b-ii is finished

- Move, click, drag, right-click, scroll and type on the Mac mini from the Hal client, with Windows key as Command, Alt as Option, Ctrl as Control; use volume, mute and play/pause/next/previous keys, NumLock/ScrollLock/PrintScreen/Pause/Menu as their Mac stand-ins (R15 to R18), and the JIS keys WinPR can send.
- Be disconnected, with the permission message on the next try, when Accessibility is switched off during a session (Task 16b).
- Lock the Mac, see the lock screen, type the real password and unlock it from Hal (U.S. or ABC layout on the Mac).
- Lose the connection, kill the client or the worker with a key or button held, and find nothing stuck on the Mac.
- Read in the worker log that input was refused and why, without any key or text in the log.

## What Steve still cannot do after 2b-ii

- Use Help, Stop, browser/mail/search/homepage/refresh keys or F21 to F24 (R19), brightness keys (an RDP client cannot send them), the JIS Yen key (WinPR gives it no code), or relative-pointer games (R3).
- Type non-ASCII text or use a non-U.S. layout at the lock screen (refused with a log line; the memory note `macos-nonus-layout-unlock-todo` stays a very-low-priority todo).
- Wake a sleeping display from the client (plan 3; use `caffeinate -d -u` meanwhile), use clipboard or sound, change monitors, run the server as an installed service, or see the login window (plans 3 to 6, stage 2).

## Spec coverage

| Spec / plan 2b item | Where |
|---|---|
| Spec 4.5 `CGEvent` from evdev events through a key table | Tasks 11, 12, 15 |
| Decision D4: media, JIS, NumLock/ScrollLock/PrintScreen/Pause/Menu supported | Task 11 table (R6, R15 to R19), Task 12 `MediaKey` events, Task 15 NX poster, live G-B7 |
| Spec 4.5 default mapping Super to Command, Alt to Option, Ctrl to Control | Task 11 (R1), live G-B6 |
| Spec 4.5 held keys released on disconnect | Tasks 12, 13, 14, 17; live G-B8, G-B9 |
| 2b outline Task 11 (key table, WinPR numbering check) | Task 11 |
| 2b outline Task 12 (planner: modifiers, click count, scroll sign, keysym text) | Tasks 12, 13 |
| 2b outline Task 13 (CGEvent sink, `releaseAll` on every exit) | Tasks 14, 15, 17 (the 2b outline named `PressedInputTracker`; the planner's own held-key list replaces it because it must also produce the modifier flags, and `PressedInputTracker` lives in `src/` for the Linux compositor path) |
| 2b outline Task 14 (unlock safety: locked + non-U.S. refused, no secrets in logs) | Tasks 12, 14, 16, 17 |
| 2b outline Task 15 (live gate B: type, mouse, scroll, no stuck key, unlock, wrong password) | Tasks 18, 19 |
| Pointer coordinates (encoded picture pixels to global points, Retina) | already `MacWorker::pointFor` (2b-i); exercised in Task 17 and live G-B2 |
| Single main display first; multiple displays out of scope | geometry is the one captured display (2b-i); nothing here assumes more |
| Cursor drawn into the picture (D2) | unchanged (2b-i) |
| Accessibility handling when missing | at connect time unchanged (2b-i); revoked mid-session: Task 16b (Decision D5, Ruling R21), live G-B13 |
| Rate limiting / coalescing of motion | Task 14, Ruling R10 |
| Key repeat is client-side | Task 12 (a repeated press becomes an auto-repeat event, Ruling in `planKey`) |
| Secure input / lock screen investigation | Task 18 |
| Product contract: Console works in any state, the user unlocks remotely | Tasks 18, 19 (G-B10) |
| Review fixes and docs | Task 20 |
| Carried deferred items from 2b-i touching input | the Accessibility double-prompt and prompt wording (`Permissions::request`) are untouched (the permission was granted in gate A and survives rebuilds): see Gaps and risks 8; the `gotFrame` re-entrancy note is a capture matter and is not carried |

## Gaps and risks (cannot be settled without the real Mac or Steve)

1. **Typing at the lock screen through this worker** is the plan's biggest unknown (Task 18). The spike proved the method from a different program; the signed hardened worker, the HID source state and the planner's pacing are new. A failure is a release blocker for macOS Console, not a limitation, unless Steve says otherwise (D6).
2. **Scroll sign and speed** (R8), **Caps Lock** (R5) and **F-keys** are best guesses until G-B4, G-B5, G-B7. Each has a one-line fix and a unit test for the alternative (`capsLockAsFlag`) or a single negation.
3. **Whether macOS honours posted scroll events with the Mac's natural-scrolling setting** is unknown (D1); B4 records it.
4. **TIS from the worker's main thread at the lock screen:** the spike called it through `dispatch_sync` to the main queue from a probe thread; here it is called on the main thread directly. If it returns a null source at the lock screen the layout reads as "not U.S." and typing is refused with the layout line: fail-safe, visible in Task 18 Step 6.
5. **Pacing blocks the worker's main thread** for about 40 ms per typed character in the text path (R11); long pastes of text sent as keysym events (a client without a clipboard channel) would stall the picture for the length of the text times 40 ms. Real scancode typing is not paced. Acceptable for passwords; revisit with the clipboard plan.
6. **Hal's desktop grabs some shortcuts** (Super, Alt-Tab) before the client sees them; whether Win+Space reaches the Mac depends on the client's shortcut inhibition (client matter).
7. **Display sleep** stops capture and probably swallows the first input events (plan 3); gate B holds the display awake.
8. **Deferred from 2b-i, still open:** `Permissions::request(Accessibility)` may show two macOS prompts (`AXIsProcessTrustedWithOptions` and `CGRequestPostEventAccess`); untested; irrelevant while the grant stands, to be fixed before the installer plan.
9. **Media keys through `NSEvent` from a non-GUI process (Ruling R15)** are the least certain new code: the event is built by `NSEvent otherEventWithType:` in a process that has no `NSApplication`, converted with `-CGEvent` and posted to the HID tap; this is the method media-key tools use, but nothing here has run. If macOS ignores them, only the `postMedia` function changes (or the event is posted from a helper with an `NSApplication`); every other key is unaffected. Brightness keys and the JIS keys cannot be exercised with the Hal client.
10. **A client that sends Unicode events for ordinary typing** (some layouts) would have every ASCII character typed as a U.S. key tap: right for a U.S. Mac layout, wrong for a Mac on another layout only if the layout check misreports; the check is the Mac's current layout, read per key.
12. **Accessibility revoked at run time (Task 16b):** `AXIsProcessTrusted()` may keep returning true in a running process after the switch is turned off (macOS caches the answer per process in some versions); G-B13 shows it. If so the recheck still catches revocation after the next worker restart, which is what happens anyway when launchd restarts it.
13. **NumLock/ScrollLock presses the server sends to sync lock state (R16)** reach the Mac as a keypad Clear tap and an F14 tap at connect time; harmless in most apps, visible in a key recorder.
14. **Scroll position:** the poster ignores a Scroll event's `point` (macOS delivers it where the pointer is). A wheel record that arrives before any move at that place would scroll under the old pointer position; the client sends moves first in practice; G-B4 watches for it (one `CGEventSetLocation` call if not).
11. **`HIDSystemState` source merges the Mac's own physical modifier state** into posted events: a Mac keyboard's Shift held locally while Steve types from Hal will shift Hal's keys too. Same in the spike; accepted.
