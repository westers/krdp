# Farside macOS Login Window, Plan A: Probes

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (the method Steve chose). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Settle, on Steve's Mac mini, every unknown the login-window design depends on, so that the implementation plan (Plan B) can be written without guesses.

**Architecture:** One throwaway probe built into the signed `farside-worker` binary (`--lw-probe <name>`), started by a throwaway `LoginWindow` LaunchAgent and, for comparison, by hand in the Aqua session. Each probe writes timestamped lines to a root-owned log folder. Agents read the logs over ssh; Steve does everything at the Mac (sudo, logout, reboot, cable). No product behaviour changes in this plan. All probe code is removed when Plan B ends (same rule as step 3, Decision D10).

**Tech Stack:** C++20, Qt 6.12 Core, CoreGraphics, IOKit, SystemConfiguration, Carbon text-input calls (C APIs), ScreenCaptureKit through the existing capture source, Bash (`launchctl`, `plutil`), PAM. No new dependency.

**Spec:** `docs/superpowers/specs/2026-12-10-farside-macos-login-window-design.md` (section 6 lists the probes and what each decides). Facts and the long probe descriptions P1-P11: `/home/westers/dev/farside/evidence/2026-12-11-macos-step3/login-window-facts.md` section 9.

## Global Constraints

- Branch `macos-loginwindow`, worktree `/home/westers/dev/krdp/.work/macos-loginwindow`, base krdp `master` `1038638d`. Nothing is pushed or tagged.
- Mac: `ssh -o BatchMode=yes westers@192.168.48.20`, macOS 27.2.1, uid 501. Source copy `~/dev/farside-spike/m2/src` (rsync from the worktree, excluding `.git` and `.superpowers`), unsigned builds in `~/dev/farside-spike/m2/build-unsigned`, signed builds only through `scripts/mac/farside-build-request.sh build` with the helper Steve starts (`~/farside-build-helper.sh`). The installed services (labels `io.github.westers.farside.console-host`, `io.github.westers.farside.worker`) stay installed and are not touched by agents.
- Agents never: run sudo on the Mac, log out, reboot, lock, sleep or wake the Mac, post real input, or load or unload a launchd job. Steve does those; the plan names each one. Exception: the probe itself posts the fixed, harmless input described in Task A2 when Steve starts it.
- The probe never posts Return or Enter, never types anything except the three letters `f`, `s`, `d` followed by three Deletes, and never logs key text other than those.
- No password is ever written to a file, a log, a command line or an environment variable by an agent. Probe P10 uses Steve's own typing through the real client.
- Hal is Steve's work desktop: only daemon-free `ctest -L unit` and, separately, `ctest -L loopback`, with `TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen`. The full suite runs on Sol only, with `KRDP_E2E_NVIDIA=1`.
- Evidence folder: `/home/westers/dev/farside/evidence/2026-12-10-macos-login-window/`. Every probe result is a row in `probe-results.md` there: probe, time, command, quoted log lines, verdict.
- Probe log folder on the Mac: `/var/log/farside-lwprobe/` (root-owned, 0755, files 0644, created by the install script). Logs hold no secrets.
- Commit trailers for agent commits: `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>` and the `Claude-Session:` line given in the dispatch. Never `git add` anything under `.superpowers`.
- **[Jev] steps** are bounded yes/no or pick-one judgments over quoted log lines, each preceded by the step that collects the lines; they go to the `jev-offload` skill, one question per item.

## Review Focus

1. A probe that reports "works" without proving it: P1 must show the typed letters arrived (the capture before and after differ in the password field region, and the secure-input flag is logged), not only that the post call returned.
2. The probe run as root must not leave anything behind in a user's home folder or change TCC state by itself.
3. The LoginWindow job must not start the real product path (`--source capture` against the broker) by accident; only `--lw-probe`.
4. A probe that could type into a signed-in session: every posting probe refuses to run unless the console user is empty or `loginwindow` (checked in code, tested with a fake).
5. Removal: after `uninstall`, `launchctl print` finds no `lwprobe` job and no plist remains.

---

### Task A1: Baseline and Mac state

**Files:** Create `/home/westers/dev/farside/evidence/2026-12-10-macos-login-window/baseline.md`.

- [ ] **Step 1:** Record `git -C /home/westers/dev/krdp/.work/macos-loginwindow rev-parse HEAD` (expected `1038638d` plus the spec and plan commits).
- [ ] **Step 2:** On Hal configure and build the worktree (`TMPDIR=/var/tmp nice -n 19 cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug` with the options the step 3 worktree used: copy them from `/home/westers/dev/krdp/.work/macos-step3/build/CMakeCache.txt` with `grep -E '^(CMAKE_PREFIX_PATH|KPipeWire_DIR|FARSIDE_|BUILD_TESTING)' `), then run unit and, separately, loopback. Expected: unit 177 (one skip), loopback 15.
- [ ] **Step 3:** On the Mac (ssh, read-only): `sw_vers`, `fdesetup status`, `pmset -g | grep -E 'autorestart|displaysleep| sleep'`, `launchctl print system/io.github.westers.farside.console-host | grep -E 'state|runs'`, `launchctl print gui/501/io.github.westers.farside.worker | grep -E 'state|runs'`, `defaults read /Library/Preferences/com.apple.loginwindow 2>&1` (shows whether the login window lists users or asks for name and password: key `SHOWFULLNAME`), `dscl . list /Users UniqueID | awk '$2>=500'` (local accounts), `ls /Library/Logs/DiagnosticReports | tail -5`.
- [ ] **Step 4:** Write all of it to `baseline.md` with a recovery table: how to remove the probe job (`sudo <src>/scripts/mac/lw-probe.sh uninstall`), and that the product services are untouched by this plan.

**Definition of Done:** [ ] baseline.md written with the three blocks; [ ] Hal totals from real runs; [ ] no background task left.

---

### Task A2: The probe (`--lw-probe`)

**Files:**
- Create: `server/mac/LoginWindowProbe.h`, `server/mac/LoginWindowProbe.cpp` (throwaway; header comment says so and names the removal task)
- Create: `server/mac/LoginWindowProbeGuard.h` (pure function, tested)
- Create: `autotests/MacLoginWindowProbeGuardTest.cpp`
- Modify: `server/mac/workermain.cpp` (one include, one early line), `server/mac/CMakeLists.txt`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake` (unit label, same pattern as `MacSessionLockStateTest`)

Template for structure, logging and the dispatch line in `workermain.cpp`: the removed step 3 probe, readable with `git show cda81b11:server/mac/Step3Probe.cpp` and `git show cda81b11:server/mac/workermain.cpp`.

**Interfaces (produced):**

```cpp
// LoginWindowProbeGuard.h
namespace KRdp {
// True only when nobody owns the console: name empty, or "loginwindow", and uid 0.
inline bool consoleIsLoginWindow(const QString &consoleUser, uint consoleUid)
{
    return consoleUid == 0 && (consoleUser.isEmpty() || consoleUser == QLatin1String("loginwindow"));
}
}
// LoginWindowProbe.h
namespace KRdp {
bool wantsLoginWindowProbe(int argc, char **argv);   // argv[1] == "--lw-probe" && argc >= 3
int runLoginWindowProbe(const QByteArray &name, const QStringList &rest); // 0 ok, 2 bad name, 3 refused by guard
}
```

- [ ] **Step 1: failing test** `MacLoginWindowProbeGuardTest` with rows: `("", 0) -> true`, `("loginwindow", 0) -> true`, `("westers", 501) -> false`, `("", 501) -> false`, `("westers", 0) -> false`, `("root", 0) -> false`. Run it on the Mac unsigned build: fails to compile (header missing).
- [ ] **Step 2:** add the header; test passes (6 rows).
- [ ] **Step 3: the probe subcommands.** Each writes lines `ISO-time name key=value ...` to stdout (launchd sends stdout to the log file) and flushes after every line.
  - `env`: once a second for `rest[0]` seconds (default 30): `getuid`, `geteuid`, `HOME`, `QDir::homePath()`, `SCDynamicStoreCopyConsoleUser` name/uid/gid, `CGSessionCopyCurrentDictionary()` null or each key and value (`kCGSessionOnConsoleKey`, `kCGSessionLoginDoneKey`, `CGSSessionScreenIsLocked`, `kSCSecuritySessionID`, `kCGSessionUserNameKey`), `IsSecureEventInputEnabled()`, current keyboard layout id (`TISCopyCurrentKeyboardLayoutInputSource`, `kTISPropertyInputSourceID`), `launchctl managername` (popen), `CGPreflightScreenCaptureAccess()`, `CGPreflightPostEventAccess()`, `AXIsProcessTrusted()`. (P2, P3 part)
  - `displays`: `CGGetOnlineDisplayList` and `CGGetActiveDisplayList` counts and ids, per display `CGDisplayIsAsleep`, `CGDisplayPixelsWide/High`, `CGDisplayIsBuiltin`, `CGDisplayVendorNumber/ModelNumber`; then the count of `SCShareableContent` displays obtained through the existing capture source's enumeration call (name it in the report); repeated every 2 s for `rest[0]` seconds (default 20). (P6)
  - `capture`: one frame through the existing ScreenCaptureKit source to `/var/log/farside-lwprobe/capture-<time>.png` (0644), logging size and the mean luma; never more than 5 files (delete the oldest of its own). (P1 evidence, P8 part)
  - `sleepwake`: logs `CGDisplayIsAsleep` every second for `rest[0]` seconds (default 180) without touching anything; then declares user activity and takes `PreventUserIdleDisplaySleep` through the existing `MacDisplayPower` class, logs the ms until the display reports awake, holds 20 s, releases. (P7)
  - `type`: **guarded**: reads the console user; unless `consoleIsLoginWindow` it prints `refused: a user is signed in` and returns 3. Otherwise: `capture`, then through the existing `CGEventPoster`: pointer move +5,+5 and back, the keys `f`, `s`, `d` (key down/up, virtual keycodes, 80 ms apart), `capture`, three Deletes, `capture`; logs `IsSecureEventInputEnabled()` before and after and each post call's result. Never Return. (P1)
  - `encode`: creates a VideoToolbox H.264 and an HEVC hardware session through the existing encoder factory at 1920x1080, encodes 30 captured frames, logs success, hardware flag and the fps. (P8)
  - `pam`: reads an account name from `rest[0]` and the password from stdin with echo off (never argv, never logged), runs the same PAM service the broker uses (`login`) with the conversation from `src/PamConversation.h`, the way `src/RdpConnection.cpp` calls `pam_start` and `pam_authenticate` (no existing class wraps it: write the 30 lines in the probe), logs only `result=ok|denied|error code=<n>`. Root only (else `refused`). (P9)
  - anything else: usage text, return 2.
- [ ] **Step 4:** unsigned build on the Mac, whole `ctest` (expected 62/62: 61 plus the new test); Hal unit and loopback.
- [ ] **Step 5:** in the Aqua session over ssh run only the harmless ones as a sanity check: `--lw-probe env 3`, `--lw-probe displays 4`, and `--lw-probe type` (must print `refused: a user is signed in`, rc 3). Quote the output in the report.
- [ ] **Step 6:** commit `mac login window: throwaway probe (removed at the end of plan B)`.

**Definition of Done:** [ ] guard test 6/6 red then green; [ ] Mac unsigned ctest and Hal unit + loopback totals from real runs; [ ] `type` refused in the Aqua session, quoted; [ ] no key text other than f, s, d anywhere in the code; [ ] commit hash; [ ] no background task left.

---

### Task A3: The LoginWindow probe job (`scripts/mac/lw-probe.sh`)

**Files:** Create `scripts/mac/lw-probe.sh`, `autotests/MacLwProbeScriptTest.sh` (registered like `MacServicesScriptTest`).

Template: `git show 83d12964:scripts/mac/step3-launchd-probe.sh` and the current `scripts/mac/farside-services.sh` (validation, bootout wait, refusal to run from a root-owned source).

Behaviour:

- `sudo lw-probe.sh install <build-bin-dir> <probe-name> [args]`: validates the path (absolute, exists, contains `farside-worker.app/Contents/MacOS/farside-worker`, no spaces or quotes) and the probe name (one of `env displays capture sleepwake type encode`); creates `/var/log/farside-lwprobe` (root, 0755); writes `/Library/LaunchAgents/io.github.westers.farside.lwprobe.plist` (root:wheel 0644) with `LimitLoadToSessionType` = `LoginWindow`, `ProgramArguments` = the worker binary, `--lw-probe`, the name and args, `RunAtLoad` true, `KeepAlive` false, `StandardOutPath`/`StandardErrorPath` = `/var/log/farside-lwprobe/<name>.log`, `EnvironmentVariables` HOME=/var/root; validates it with `plutil -lint`; does NOT bootstrap anything (LoginWindow agents load at the next login window). Prints: "installed; log out (or reboot) and wait 60 s at the login window, then sign in again".
- `sudo lw-probe.sh uninstall`: removes exactly that plist (`rm -- "${plist:?}"`), tries `launchctl bootout loginwindow/io.github.westers.farside.lwprobe` and ignores "not found"; leaves the logs.
- `lw-probe.sh render <dir> <name> [args]`: prints the plist to stdout without root (used by the test).
- `lw-probe.sh status`: lists the plist, the log folder, and `launchctl print loginwindow/…` if present.
- Refuses probe names outside the list, a second install while a plist exists (says: uninstall first), and running `install`/`uninstall` without root.

- [ ] **Step 1: failing test** (`MacLwProbeScriptTest.sh`, no root needed): `render` output passes `plutil -lint` (on Linux: `python3 -c 'import plistlib,sys; plistlib.load(sys.stdin.buffer)'`), contains `LoginWindow`, `--lw-probe`, the name; bad name rc 2; path with a space rc 2; `install` without root rc 1 with the message; the rendered plist never contains `--source`.
- [ ] **Step 2:** write the script; test green on Hal and the Mac.
- [ ] **Step 3:** commit `mac login window: throwaway LoginWindow probe job script`.

**Definition of Done:** [ ] test red then green on both hosts, counts quoted; [ ] `bash -n` and `shellcheck` (if installed) clean; [ ] commit hash; [ ] nothing installed on the Mac by the agent.

---

### Task A4: Signed build and probe runs at the login window (Steve + coordinator)

Each run is: coordinator syncs and requests the signed build; Steve runs one `install` line, logs out, waits, signs in, runs `uninstall`; the coordinator reads the log and writes the row. One probe per logout keeps each result unambiguous.

| Run | Steve does | Log read | Decides |
|---|---|---|---|
| R1 `env 60` | install, log out, wait 70 s, sign in, uninstall | `env.log` | P2: how the broker detects the login-window seat; P3: the three permission flags as root in LoginWindow; which prompts Steve saw (he reports the wording) |
| R2 `displays 30` then `capture` (two installs) | as R1 | `displays.log`, `capture-*.png` copied to evidence | P6 baseline with the monitor attached; P8: capture works for the signed worker as root |
| R3 `type` | as R1; Steve watches the login window and reports whether three dots appeared and disappeared and the pointer moved | `type.log`, three captures | **P1**. Pass = post calls succeed AND the middle capture differs from the first in the password field AND Steve saw the dots |
| R4 `sleepwake 180` | install, log out, do not touch the Mac for 4 min, sign in, uninstall | `sleepwake.log` | P7: seconds until the login window's display sleeps; ms to wake |
| R5 `encode` | as R1 | `encode.log` | P8: hardware H.264 and HEVC as root in LoginWindow |
| R6 hand-over timing | no probe job: Steve logs out and signs in 3 times with the product services installed; coordinator reads `worker.log`, `console-host.log` and `log show --last 5m --predicate 'process == "launchd"' ` filtered to the farside labels | product logs | P4/P5: order of worker stop/start; any "no worker is expected" and 10 s gap at sign-in |
| R7 `pam` | Steve runs by hand, signed in, in Terminal: `sudo <bin>/farside-worker --lw-probe pam westers` and types his password at the prompt; then once with a wrong password. No logout. A second run with nobody signed in is done over ssh after a logout (ssh still works then) | terminal output | P9: PAM works as root with and without a signed-in user. Not more than 2 wrong tries in total |
| R8 no monitor | Steve: `sudo shutdown -r now` with the cable **attached**, unlock at the keyboard (not ssh); coordinator runs `--lw-probe displays 6` over ssh before login. Then a reboot unlocked **over ssh** with the cable attached and no replug; same read. Then a reboot with the cable **removed**, ssh unlock; same read | ssh output | P6: is the empty display list caused by the ssh unlock, by the monitor, or by a missing monitor; does a stand-in display exist |

- [ ] **Step 1:** coordinator: rsync, `farside-build-request.sh build`, `test`; record sha256 of the worker binary.
- [ ] **Step 2 to 9:** runs R1 to R8 in order. R3 is run before R4-R8 are worth doing: **if R3 fails, stop the plan and report to Steve** (spec section 6: the design changes).
- [ ] **Step 10: [Jev]** for each run, with the quoted log lines collected in the row: "does this evidence meet the pass rule of the run: yes or no".
- [ ] **Step 11:** after every run check `ls -t ~/Library/Logs/DiagnosticReports /Library/Logs/DiagnosticReports | head` for a new farside report; and that the product services are running again (`launchctl print` both labels) with the Mac signed in and unlocked at the end.

**Definition of Done:** [ ] eight rows in `probe-results.md`, each with quoted lines and a verdict; [ ] probe job uninstalled (`ls /Library/LaunchAgents | grep lwprobe` empty); [ ] no new farside crash report, or it is named; [ ] product services running; [ ] Mac signed in, unlocked, awake.

---

### Task A5: Supervised remote sign-in (P10)

Only if R3 passed. This needs a way to reach the login window through Farside before the product supports it, so it uses a **test route**, not the product route:

- Steve, signed in: `sudo <src>/scripts/mac/lw-probe.sh install-route <build-bin-dir>` — a fourth script verb added in this task: a LoginWindow agent that runs the real worker with `--source capture --broker <test socket>` against a second broker instance on port **3392** started by the same plist set as a LaunchDaemon `io.github.westers.farside.lwprobe.host` with its own socket directory `/var/run/farside-lwprobe` and the environment variable `FARSIDE_LWPROBE_ALLOW_ROOT_WORKER=1`.
- Code for that variable (throwaway, three guarded places, each marked `// lwprobe: removed in plan B`): `Target::valid()` accepts uid 0, `MacConsoleSeat::sessionsFor` returns a root seat when nobody owns the console, the admission accepts the account named in `FARSIDE_LWPROBE_USER`. With the variable unset the code path is identical to today (a unit test asserts each of the three refusals still holds without it).
- Steve logs out, connects the Hal client to `192.168.48.20:3392`, logs in to RDP with his account, sees the login window, types his password and Return himself, and reports: picture, typing dots, sign-in result, and whether the client session ended when the desktop appeared (expected with this test route: it ends, because the login-window worker ends).
- Then `sudo lw-probe.sh uninstall` (removes both test jobs and the socket folder with `${dir:?}`).

- [ ] **Step 1:** failing tests for the three guarded places (refusal without the variable; acceptance with it). - [ ] **Step 2:** code. - [ ] **Step 3:** script verb and its render test. - [ ] **Step 4:** unsigned Mac ctest, Hal unit + loopback. - [ ] **Step 5:** commit. - [ ] **Step 6:** task review (reviewer checks the variable cannot be set by a non-root user for the LaunchDaemon and that port 3391 behaviour is unchanged). - [ ] **Step 7:** signed build; Steve's run; row P10 in `probe-results.md`. - [ ] **Step 8:** uninstall verified.

**Definition of Done:** [ ] tests prove today's refusals hold without the variable; [ ] row P10 with Steve's observations and the two logs quoted; [ ] test route removed from the Mac; [ ] product services untouched and running.

---

### Task A6: Verdicts and hand-off to Plan B

- [ ] **Step 1:** write `/home/westers/dev/farside/evidence/2026-12-10-macos-login-window/VERDICTS.md`: for each spec section 4.1 to 4.9 the probe evidence and the resulting choice; a list of what stays unknown.
- [ ] **Step 2:** update the spec's section 6 table with the verdict column (commit).
- [ ] **Step 3:** list for Steve any design change the verdicts force, with a recommendation each.
- [ ] **Step 4:** write Plan B (`docs/superpowers/plans/…-login-window-B-implementation.md`) from the spec and the verdicts; it ends with the removal of all probe code and scripts and live gate D (spec section 7).
- [ ] **Step 5:** cleanup pass: probe logs copied to evidence, `/var/log/farside-lwprobe` listed for Steve to remove with sudo, no probe plist on the Mac, Hal and Mac build folders noted.

**Definition of Done:** [ ] VERDICTS.md; [ ] spec updated and committed; [ ] Plan B written; [ ] cleanup pass reported.

---

## What Steve does and what agents never do

Steve: starts the build helper; every `sudo`; every logout, sign-in, reboot and cable change; reports what he saw at the login window (prompts, dots, pointer). Agents: code, unsigned builds, reading logs over ssh, evidence. Agents never type a password, never run the posting probe themselves, never load a launchd job.

## Decisions already taken (Steve, 2026-12-10, "go")

L1 allow-list, default Steve's account. L2 the session continues across sign-in and logout. L3 fast user switching out of scope, refused cleanly. L4 no monitor: probe first. L5 fix the worker restart freeze in Plan B. L6 fix "minimise locks" in Plan B if confirmed. L7 FileVault unlock stays manual over ssh. L8 order: design, probes, implementation plan, live gate.
