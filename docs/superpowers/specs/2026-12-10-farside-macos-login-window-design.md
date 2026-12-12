# Farside macOS Server, Stage 2: the Login Window

Status: design accepted by Steve 2026-12-10 ("go" to L1-L8); amended 2026-12-12 after the probes (section 9). Parent spec: `2026-12-08-farside-macos-server-design.md` (section 2 "Stage 2: the login window. Separate design", section 8).
Facts this design rests on, each marked verified or unknown: `~/dev/farside/evidence/2026-12-11-macos-step3/login-window-facts.md`.

## 1. Goal

Steve is far from the Mac mini. The Mac reboots (power cut, update, crash). Without anyone at the Mac he can:

1. unlock the FileVault disk over SSH (manual, outside Farside),
2. connect with the Farside client and see the Mac's login window,
3. type his password there and sign in,
4. carry on in his desktop in the same client session.

Logging out returns the same client session to the login window.

This serves the product contract: Console streams the physical display in any state, and a black or refused Console is a bug.

## 2. Not goals

- FileVault pre-boot (nothing of ours can run before the disk is unlocked).
- Fast user switching with two users signed in (refused cleanly, see 4.6).
- Clipboard, sound, resize at the login window.
- Any change to Linux behaviour. Shared code may change only behind the macOS platform seam or with Linux tests proving no change.

## 3. What exists (after step 3)

| Process | launchd job | Runs as | State |
|---|---|---|---|
| Broker `farside-console-host` | LaunchDaemon, at boot | root | listens on 3391 about 3 s after disk unlock |
| Worker `farside-worker.app` | LaunchAgent, `Aqua` | signed-in user | capture, input, wake, lock |

With nobody signed in the broker refuses every client ("someone has to be signed in"), and it refuses a root worker in three places: `Target::valid()` rejects uid 0, `activeSessionUid` skips uid 0, and `MacConsoleSeat::sessionsFor` returns an empty seat at the login window. Admission is `ownerOnly`, and `enforceAdmission` drops every client on each seat change.

## 4. Design

### 4.1 A login-window worker

The same signed `farside-worker` binary runs as a second LaunchAgent with `LimitLoadToSessionType = LoginWindow`, label `io.github.westers.farside.worker.loginwindow`, as root, with the new argument `--seat login-window`. Both Farside agents and the broker run from a root-owned copy of the binaries, `/Library/Application Support/Farside/bin/` (root:wheel, no group or other write), never from a user-writable build folder; the install script copies the bundles there and checks the code signature of the copy (9.8). Every Farside plist on the Mac sets `QT_ENABLE_REGEXP_JIT=0` (9.3).

In this mode the worker:

- starts no window-server call and no capture until the session is on the console (`IOConsoleUsers` entry with `OnConsole` true), then settles 3 s (9.4); it then captures and encodes as today, and treats a 960x540 first size as transient (9.5);
- posts input through `IOHIDPostEvent` from a helper process, not through CGEvent (9.1, 9.2; see 4.1.1);
- never locks, never writes or reads the session marker, never runs crash recovery (a disconnect must not send Ctrl-Cmd-Q into a password field);
- wakes the display and holds it awake while a viewer is connected (same guard, lock half switched off);
- keeps no files under a home folder; its log goes to `/var/log/farside/worker-loginwindow.log`;
- treats every typed key as password entry: nothing typed is logged, and the non-US layout refusal from plan 2b-ii applies as it does on the lock screen.

#### 4.1.1 Input at the login window (9.1, 9.2)

CGEvent does not work at the login window (seven variants failed, R3a to R3d). `IOServiceOpen(IOHIDSystem, 1)` plus `IOHIDPostEvent` does, but the kernel accepts it only from the user id of the on-console session as `IOConsoleUsers` reports it: 88 (`_windowserver`) on a fresh boot, 0 after the first sign-in and logout (R8-4 to R8-7). The worker therefore starts a helper child of the same binary that drops to that uid and gid, opens the HID connection and posts what the worker sends over a socket pair. The helper re-reads the uid when a post returns `0xe00002c1` and is restarted. Every post runs under a watchdog (the R3a deadlock), and keys and buttons held when the helper dies are released. The capture path stays in the root worker. Whether the same helper also serves the lock screen and a signed-in session is not tested (R3c "Open"); the design uses it only at the login window and keeps CGEvent elsewhere until a live check proves more.

### 4.2 The broker's login-window seat

`MacConsoleSeat` reports a seat of kind "login window" when no user owns the console. It reads `IOConsoleUsers` (name `loginwindow`, session uid 88 on a fresh boot or 0 after a logout, `OnConsole`, `LoginDone` No; R1, R8-6), not a fixed uid 0. The broker then expects exactly one worker: peer uid 0, launchd session type LoginWindow where that can be checked, and the same code-signature rule as today. The uid alone is not selective for root, so the signature check carries the admission; the socket directory stays root-owned.

`Target` gains a kind (user | loginWindow) instead of overloading uid 0. The hand-over state machine (`ConsoleHandoff`) is reused: one worker at a time, input granted only to a ready worker, `resetGraphics` plus a key frame on each switch. The broker's "worker ready" limit (15 s today) is longer for a hand-over between the login window and a user desktop (9.7).

### 4.3 Who may connect (L1)

A client is admitted at the login window only if its account passes the normal password check AND is on the allow-list. The allow-list is a root-owned file `/Library/Application Support/Farside/login-window-users` (one account name per line), written by the install script with the installing user's name. An empty or missing list admits nobody (the refusal names the reason). The broker already has `PamMode::AllowList` (`server/BrokerAuthentication.h`); Plan B reuses it where it fits. PAM runs as root with nobody signed in (R7: correct password code 0, wrong code 9). How macOS counts failed tries is not known (P9); the existing per-source backoff (3 failures, 2 s to 60 s) stays the only counter the broker keeps, and gate D measures whether wrong passwords through the broker lock the account at macOS (9.9).

When a user is signed in, today's rule stands: only that user.

### 4.4 The session continues across sign-in and logout (L2)

Admission becomes "the client's account is the seat owner, or the seat is the login window and the account is on the allow-list". On a seat change the broker re-evaluates instead of dropping everyone:

- login window -> user U signed in: a client whose account is U stays; any other client is disconnected with the owner-only message.
- user U -> login window (logout): a client whose account is on the allow-list stays.

While no worker is attached (the switch), the client keeps its session and sees the last frame; the broker sends nothing until the next worker is ready. Plan B tests the exact sequence seen in P10 (the login-window worker ends at sign-in, the user worker connects 1 to 3 s after it starts, R6). The 15 s freeze in P10 is explained by the code, not by the probe: the test route ran its own broker with its own socket folder, the user's product worker connects to the product folder, so no worker could ever reach that broker, and the refusal came at the 15 s ready limit (9.7). The product has one broker; gate D confirms the explanation live.

### 4.5 Worker start-up races (L5)

A worker that connects before the broker expects it is refused today, exits, and waits out launchd's 10 s throttle (gate C finding; expected at every sign-in). Fix on the worker side: when the broker closes the connection before sending any record, the worker stays alive and retries every second. The broker side needs no change. Evidence neither confirms nor removes the need (R6: no refused fast restart seen); the fix is cheap and stays. The login-window worker also waits for the console (4.1).

### 4.6 Fast user switching (L3)

If a second user signs in while the first stays signed in, the first user's worker is refused (not the console user) and keeps retrying quietly, logging once. It never locks or wakes anything while it has no broker session. No support beyond that.

### 4.7 "Connected" versus "watching" (L6)

The broker's display policy today is active only while video flows, so a minimised client may count as a disconnect and lock the Mac (final review I1, to be confirmed live). The policy record gains a "connected" flag: the lock timer follows "connected", the wake hold follows "watching". This is a wire change: version 25, broker and worker from one build as always. The Linux worker ignores the new flag (Linux behaviour unchanged, proved by the existing suite).

### 4.8 No monitor (L4)

Decided by the probes: choice (a), nothing needed. With the cable out macOS supplies a 1920x1080 stand-in display (vendor "unkn", model "virt") that CoreGraphics and ScreenCaptureKit list, and capture works on it (R8-3, R8-4). No virtual display, no dummy plug. Display reads must come from the LoginWindow job: a process in an ssh session sees no display at all (R1b). The first size can be 960x540 for about 2 s before 1920x1080 (R8-2); the worker sends `resetGraphics` when the size changes and never sizes the encoder from the first sample. Input on the stand-in display through the console-uid helper was not tested together; gate D checks it.

### 4.9 FileVault (L7)

Stays manual: `ssh westers@<mac>` and the account password; macOS answers "System successfully unlocked". The install script prints this. The broker starts about 3 s later.

## 5. Security

- A root process that types at the login window can type into any account's password field. Hence the allow-list (4.3), the signature-based worker admission (4.2), and no input before the worker is ready and the client admitted.
- The remote user gives two passwords: the RDP login (checked by PAM) and the one typed at the login window. Neither is logged. The existing per-source backoff (3 failures, 2 s to 60 s) stays; probe P9 checks how macOS's own account policy counts failed PAM tries, so that a remote attacker cannot lock the account out more easily than at the keyboard.
- The login window becomes reachable on the LAN as soon as the disk is unlocked. Exposure rule is unchanged: home network or VPN only.
- The login-window worker never reads a user's home folder and holds no user data.

## 6. Unknowns and the probes that settle them

Probes run first; the implementation plan is written only after their verdicts. Full list P1-P11 in the facts file. The deciding ones:

| Probe | Question | If it fails | Verdict (evidence: VERDICTS.md) |
|---|---|---|---|
| P1 | Does CGEvent typing work as root at the login window? | Design stops; back to Steve (other input routes: IOHIDUserDevice virtual keyboard, or auto-login) | REFUTED for CGEvent; IOHIDPostEvent works (R3a-R3d, R8-7) |
| P2 | What do console-user and session calls return at the login window? | Decides how 4.2 detects the seat | CONFIRMED (R1, R8-6) |
| P3 | Which permission prompts appear for the real signed worker, and do the Aqua grants carry over? | Decides the install steps | PARTLY (R1, R2a, R8-5) |
| P4/P5 | Order and timing of the two agents at sign-in and logout | Decides whether 4.5 is enough | PARTLY (R6, P10) |
| P6 | Display list with no monitor and after the SSH unlock | Decides 4.8 | CONFIRMED (R8-1 to R8-4) |
| P7 | Display sleep and wake at the login window | Decides whether the guard works unchanged | CONFIRMED, display sleep only (R4a, R4b) |
| P9 | PAM with nobody signed in, and macOS failed-login counting | Decides 4.3 and section 5 | PARTLY (R7) |
| P10 | A real remote sign-in, supervised | The feature itself | CONFIRMED, one run; hand-over gap (P10) |

## 7. Done when

From the Hal client alone, after `sudo shutdown -r now` on the Mac with nobody touching it: SSH unlock, connect, login window visible within 10 s, password typed, desktop reached in the same session; logout returns to the login window in the same session; three runs in a row; an account not on the allow-list and a wrong password are both refused with a clear message; Linux suites unchanged on Hal and Sol.

## 8. Order of work (L8)

1. This design.
2. Probe plan (throwaway code, removed at the end as in step 3).
3. Implementation plan, written from the probe verdicts.
4. Live gate D at the Mac and from the client, including the reboot test in section 7.

## 9. Changes after the probes (2026-12-12)

Source: `~/dev/farside/evidence/2026-12-10-macos-login-window/DESIGN-CHANGES.md` and `VERDICTS.md`; the "Recommend" line of each item is taken as the decision. Row ids are in `probe-results.md`. Decisions L1 to L8 are unchanged.

| # | Change | Rows | Where |
|---|---|---|---|
| 9.1 | Input at the login window goes through `IOHIDPostEvent`, not CGEvent. Mouse buttons, Return and modifiers are measured in gate D (P10 shows one supervised run only). | R3a to R3d, R8-7, P10 | 4.1, 4.1.1, section 6 P1 |
| 9.2 | The poster runs as the on-console session uid read from `IOConsoleUsers` (88 fresh boot, 0 after logout), re-read on `0xe00002c1`; a watchdog wraps every post; held keys and buttons are released when the helper dies. | R8-4 to R8-7 | 4.1.1 |
| 9.3 | `QT_ENABLE_REGEXP_JIT=0` in every Farside plist on the Mac. | R2a | 4.1 |
| 9.4 | The login-window worker waits for on-console before any window-server call. | R1, R3a, R3b | 4.1, 4.5 |
| 9.5 | A 960x540 first size is transient: reset graphics on a size change. | R8-2 | 4.1, 4.8 |
| 9.6 | No dummy plug, no virtual display (choice (a)); note that input on the stand-in display is untested. | R8-3, R8-4, R1b | 4.8 |
| 9.7 | Hand-over: implemented as 4.4 says, with a test for the P10 sequence and a longer ready limit for a login-window to user hand-over. The P10 15 s is explained by the test route's own broker (code reading, confirmed live at gate D). | P10, R6 | 4.2, 4.4 |
| 9.8 | The login-window worker and the broker run from a root-owned copy with a signature check; every update replaces the copy. Whether the permission grants follow a copy to another path in the product is not tested. | Ruling 4, A5 review | 4.1 |
| 9.9 | Carried: input watchdog (R3a), worker restart freeze (L5, not re-tested), minimise-locks (L6, not re-tested), fast user switching (L3, not re-tested), failed-login counting (P9, not tested). | R3a, R7 | 4.3, 4.5, 4.6, 4.7 |
