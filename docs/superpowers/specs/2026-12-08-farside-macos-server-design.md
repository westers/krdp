# Farside server on macOS: design

Date: 2026-12-08. Status: for Steve's review.
Evidence: `~/dev/farside/evidence/2026-12-08-macos-spike/` (`SERVER-FINDINGS.md`, `FINDINGS.md`, probe sources).

## 1. Goal

Reach your own Mac desktop remotely with the Farside client, including when it is locked, with no one at the Mac. Linux behaviour does not change.

Target machine: Mac mini, Apple M6, macOS 27.2.1, FileVault on. Other Macs and older macOS versions are not goals; Apple silicon only.

## 2. Scope

**Stage 1 (this design)**
- Console on a logged-in desktop: unlocked, locked, or display asleep.
- Zero, one or several monitors, including changes while connected.
- Resize to the client's monitors using virtual displays.
- Video, keyboard, mouse, cursor shape, text/image/file clipboard, sound from the Mac.
- Lock on every disconnect.
- Installer, uninstaller, background services.

**Stage 2:** the login window (nobody logged in). Separate design.
**Later:** microphone, camera, blanking the physical monitors (Steve expects to want this), the Mac client.
**Not planned:** a Virtual route (no supported way to create a second persistent desktop), FileVault pre-boot, AV1 encoding, AVC444.

**Clients:** the Farside client is the supported client. The standard H.264 path is kept so stock RDP clients are likely to connect, but they are not an acceptance requirement.

## 3. Architecture

One repository and one RDP core, with a platform layer.

| Process | launchd job | Runs as | Responsibility |
|---|---|---|---|
| Broker | LaunchDaemon, at boot | root | TCP 3391, TLS, RDP, RDPGFX, login, policy |
| Worker | LaunchAgent, `Aqua` session | the logged-in user | capture, encode, input, cursor, clipboard, audio, displays, wake and lock |

- The broker/worker protocol (`ConsoleWorkerWire`) is shared. Broker and worker ship in one package and refuse a version mismatch.
- On Linux the broker launches the worker. On macOS launchd launches it and the **worker connects to the broker**. The broker accepts a worker only if the peer's user is the console user and its code signature matches ours. The worker accepts only a socket in a root-owned directory served by root.
- Rejected: a single user-level process. It is simpler for stage 1 but cannot serve the login window later.
- Rejected: a separate Mac server copying shared code. The two would drift.

### 3.1 Platform layer

`platform/linux` and `platform/mac`, selected by CMake. Interfaces: capture+encode, cursor, input, clipboard, audio, displays, session state (console user, locked), wake/lock, worker lifecycle, password check, peer identity, link statistics (`SIOCOUTQ` on Linux).

Known leaks to close first: `AbstractSession.h` includes KPipeWire and exposes `PipeWireCursor`; `consoleworker.cpp` holds concrete Plasma session members and calls `kscreen-doctor`; `RdpConnection` and `Server` use PipeWire classes directly; `InputHandler` emits evdev codes (kept as the neutral form); `src/CMakeLists.txt` links Linux libraries into the core.

The Mac worker is new and small. `consoleworker.cpp` does not gain `#ifdef`s.

## 4. Session behaviour

### 4.1 Connect
1. Broker checks the password with macOS (PAM; the service name is chosen and tested in step 2). TLS only, NLA off, `ExtSecurity=false`, as on Linux.
2. Only the user whose desktop is on the console may connect. Anyone else, or nobody logged in, gets a clear refusal, never a black screen.
3. Worker wakes the display and holds a "stay awake" assertion while connected. (Verified: this wakes a black locked display in about 3 s. Without it the display sleeps about 30 s after locking. Mouse movement alone does not wake it.)
4. If locked, the client sees the lock screen and the user types the password.

### 4.2 Disconnect
Always lock, including network loss and a client crash. The worker also locks if it loses the broker during a session, and, if it is restarted after dying during a session, locks on start. If locking fails, it is logged as an error and reported to the client when one is still there.

The lock method is not yet tested. Candidates: a synthesised Ctrl-Cmd-Q (synthetic keys are verified to work) or the private login framework call. The worker confirms the session reports locked.

### 4.3 Video
- ScreenCaptureKit into VideoToolbox, hardware encode, Annex B with parameter sets on keyframes.
- HEVC (private codec) for the Farside client, H.264 AVC420 otherwise.
- Keyframe requests, live bitrate and frame rate changes, capability and failure reports, as the shared `VideoStream` expects.
- One surface per monitor.
- Capture restarts on every display change without dropping the connection (verified: streams stop on each change). A watchdog restarts a silent stream; a static screen must not trigger it.

### 4.4 Monitors and resize
- Zero monitors: macOS supplies a 1920x1080 stand-in display (verified), captured like any other.
- Without resize: each Mac display at its own size.
- With resize (client option, as on Linux): one virtual display per client monitor at its size; the desktop moves to them; physical monitors mirror the first one (scaling or borders are acceptable). On disconnect, remove them, restore the saved arrangement, then lock.
- Uses the private `CGVirtualDisplay` interface, isolated in one file and checked at runtime. If unavailable or failing, fall back to the real displays and tell the client.
- Virtual displays disappear when their process exits (observed on clean exit only; killing the worker must be tested). The saved arrangement is journalled and replayed at worker start.
- Verified: create, capture and remove, with and without a monitor. **Not verified:** moving the desktop and lock screen onto them, mirroring, restore.

### 4.5 Input
- `CGEvent`, from the existing evdev-code events through a key table.
- Default mapping: Super/Windows to Command, Alt to Option, Ctrl to Control.
- Held keys are released on disconnect.

### 4.6 Clipboard and sound
- `NSPasteboard`, polled by change count; the shared clipboard and file-transfer logic is reused, with Mac file staging.
- System audio captured with ScreenCaptureKit. The Mac's speakers keep playing in stage 1.

### 4.7 What the client sees
Unsupported features (microphone, camera, others) are not advertised, so the client labels them unavailable. Whether the Linux client needs any change is checked in step 2.

## 5. Install, security, settings

- A script-built installer and a matching uninstaller. All binaries **and every library the broker loads** are inside a root-owned bundle; a root process never loads from user-writable Homebrew folders.
- Self-made code signing certificate, so permission grants should survive updates (to be verified; acceptance item). No Apple Developer account for now.
- One-time grant of Screen & System Audio Recording and Accessibility. If either is missing, the connection is refused with a message naming it.
- TLS certificate generated at install. Passwords are not stored or logged. Failed logins are rate limited.
- Home network or VPN only; do not forward port 3391.
- Settings: a root-owned config file. **No settings window in stage 1.** This departs from the standing rule that every server setting ships UI; a Mac settings UI is a later item.

## 6. Build order and testing

| Step | Content | Done when |
|---|---|---|
| 1 | Platform layer on Linux, no behaviour change | Full test suite on Sol passes |
| 2 | Mac build, broker + worker, login, picture, input | Connect from Buzz; unlock with the real password |
| 3 | Wake, lock on disconnect, launchd services | Works after logout/login and a reboot (with login at the Mac) |
| 4 | Multi-monitor, zero monitor, resize | Resize tested first as a small probe; plug/unplug checks pass |
| 5 | Clipboard and sound | Both directions; files |
| 6 | Installer and signing | Clean install, update keeps permissions, clean uninstall |

- Step 1 is on its own branch and is not released to any host without Steve's OK. No daemon-starting tests on Hal.
- Each platform interface gets tests with fakes; Mac unit tests run on the Mac.
- Live tests use Buzz as client. Steve does the physical checks (lock, unplug, reboot).
- An SSH recovery route is confirmed before any display-changing test.

## 7. Risks

| Risk | Effect | Response |
|---|---|---|
| Real password unlock does not work | Console cannot be unlocked | Test first in step 2; typing into the field is verified |
| Private virtual display API breaks | No resize | Fallback to real displays |
| macOS re-prompts for screen recording | Unattended connect fails | Detect and report; observe during step 3 |
| Behaviour from a launchd agent differs from the probe app | Capture or input fails | Test at the start of step 2 |
| Self-made signature does not keep grants | Re-grant after updates | Reconsider an Apple Developer account |
| Dependencies (patched FreeRDP, Qt) drift | Upkeep | Pin versions in the build script |

## Notes from planning (2026-12-08)

- The leak list in §3.1 is incomplete; the step 1 plan has the full inventory.
- Worker admission needs its own design in plan 2: today the Hello needs a per-launch token and a logind session, which a launchd-started agent has neither of. The root-owned socket directory also differs from the current Linux rule.
- The Sol suite alone does not prove step 1: end-to-end rows mostly skip there. Before any release of this branch, one Console and one Virtual smoke test on Sol (picture, cursor, sound, microphone, resize).

## 8. Stage 2 notes

At the login window, capture works as root from a `LoginWindow` LaunchAgent (verified). Input there is untested; two permission prompts appeared and need to be understood.
