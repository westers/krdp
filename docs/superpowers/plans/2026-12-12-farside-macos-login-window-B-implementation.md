# Farside macOS Login Window, Plan B: Implementation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (the method Steve chose for plan A; recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Steve, far from his Mac mini, reboots it, unlocks the disk over ssh, connects the Farside client, sees the login window, signs in with his password and carries on in the same client session; logout returns the same session to the login window.

**Architecture:** The signed `farside-worker` runs a second time as a root LaunchAgent in the LoginWindow session (`--seat login-window`). It captures the login window and posts input through a helper child that runs as the on-console uid and calls `IOHIDPostEvent`. The broker (`farside-console-host`, root) gets a login-window seat, admits only allow-listed accounts there, and keeps the client connected while one worker is replaced by the other at sign-in and logout. Everything runs from a root-owned copy installed by `farside-services.sh`. All Plan A throwaway code is removed (Task 11 gives the final proof).

**Tech Stack:** C++20, Qt 6.12 Core and Network, IOKit (`IOHIDPostEvent`), SystemConfiguration, CoreFoundation, PAM, Bash (`launchctl`, `codesign`, `plutil`), the existing Qt Test suite.

**Spec:** `docs/superpowers/specs/2026-12-10-farside-macos-login-window-design.md` (read section 9 "Changes after the probes" first; sections 4.1 to 4.9 are the requirements). Evidence: `/home/westers/dev/farside/evidence/2026-12-10-macos-login-window/` (`VERDICTS.md`, `DESIGN-CHANGES.md`, `probe-results.md`, `R6-handover.md`). Plan A: `docs/superpowers/plans/2026-12-10-farside-macos-login-window-A-probes.md` (decisions L1 to L8 at its end are unchanged).

## Global Constraints

- Branch `macos-loginwindow`, worktree `/home/westers/dev/krdp/.work/macos-loginwindow`, base krdp `master` `1038638d`; this plan starts after the spec amendment commit. Nothing is pushed or tagged.
- Mac: `ssh -o BatchMode=yes westers@192.168.48.20`, macOS 27.2.1, uid 501. Source copy `~/dev/farside-spike/m2/src` (rsync from the worktree, excluding `.git` and `.superpowers`), unsigned builds in `~/dev/farside-spike/m2/build-unsigned`, signed builds only through `scripts/mac/farside-build-request.sh build` with the helper Steve starts (`~/farside-build-helper.sh`). The installed services (labels `io.github.westers.farside.console-host`, `io.github.westers.farside.worker`) are replaced only by Steve, with `sudo scripts/mac/farside-services.sh install` (Task 10, Task 13).
- Agents never: run sudo on the Mac, log out, reboot, lock, sleep or wake the Mac, post real input, or load or unload a launchd job. Steve does those; each task names them. No probe code exists in this plan, so there is no exception: an agent never causes a key or a click on the Mac.
- No key code or typed text is ever written to a log, a test output or an evidence file by product code. Logs carry event kinds and return codes only.
- No password is ever written to a file, a log, a command line or an environment variable by an agent. Steve types passwords himself, through the real client or at the Mac.
- Hal (this Linux machine) is Steve's work desktop: only daemon-free `ctest -L unit` and, separately, `ctest -L loopback`, with `TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen`. No daemon-starting tests, no windows, no live connections. The full suite runs on Sol only, with `KRDP_E2E_NVIDIA=1`. A single new test may be run on Hal with `ctest --test-dir build -L unit -R <TestName>` (still the unit label).
- Linux behaviour must not change. Every change to shared code (`server/Console*.h`, `ConsoleHostController.*`, `ConsoleWorkerWire.h`) is proven by the existing Linux suites: Hal unit and loopback after each task, Sol full suite in Task 12.
- Standard commands (every task refers to them by name):
  - `SYNC`: `rsync -a --delete --exclude .git --exclude .superpowers /home/westers/dev/krdp/.work/macos-loginwindow/ westers@192.168.48.20:dev/farside-spike/m2/src/` (the Mac copy is scratch; read `--dry-run` output once if more than 20 files would be deleted).
  - `MAC_TEST <regex>`: `ssh -o BatchMode=yes westers@192.168.48.20 'export PATH=/opt/homebrew/bin:$PATH; cd ~/dev/farside-spike/m2/build-unsigned && cmake --build . -j8 && ctest -R "<regex>" --output-on-failure'`.
  - `MAC_ALL`: the same with `ctest --output-on-failure` and no `-R` (record the real totals).
  - `HAL_BUILD`: `cd /home/westers/dev/krdp/.work/macos-loginwindow && TMPDIR=/var/tmp nice -n 19 cmake --build build -j8`.
  - `HAL_UNIT`: `cd /home/westers/dev/krdp/.work/macos-loginwindow && TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen ctest --test-dir build -L unit -j2 --output-on-failure` (baseline at the end of plan A: 181 tests, one skip; `HostFileStagerTest` has a known time flake under `-j2`: rerun it alone, never skip it silently).
  - `HAL_LOOPBACK`: the same with `-L loopback` (baseline 15).
- Evidence folder: `/home/westers/dev/farside/evidence/2026-12-10-macos-login-window/`. Gate results go to `gate-d-results.md` there (one row per check: id, time, command, quoted lines, verdict).
- Every new test is registered in three places: `autotests/CMakeLists.txt` (Linux and shared), `autotests/MacTests.cmake` when it should run on the Mac, and the `KRDP_TEST_LABEL_unit` list in `autotests/TestLabels.cmake` (a test that is not in that list is not a unit test).
- Commit trailers for agent commits: `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>` and `Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM` (the line given in the dispatch). Never `git add` anything under `.superpowers`. Use explicit file lists in `git add`, never `git add -A`.
- Move aside instead of deleting; `${var:?}` in every delete in scripts. Writing rules for code comments and docs: plain short sentences, no em dashes.
- **[Jev] steps** are bounded yes/no or pick-one judgments over quoted log lines, each preceded by a step that collects the lines. They go to the `jev-offload` skill, one question per item. Investigation stays with the agent.

## Review Focus

1. A client at the login window whose account is not on the allow-list, or an allow-list that is missing, empty, a symlink or writable by others: refused with a reason that names the cause, never admitted. Tests: Task 2.
2. A key or mouse button left pressed when the input helper dies, hangs, is replaced or the worker ends. Tests: Tasks 4 and 5.
3. Typing into the signed-in desktop: at sign-in the login-window worker lives a short while after the console moved to the user. Input must stop the moment the login window is no longer on the console (two independent signals), and the client's password characters must never reach a user's desktop. Tests: Tasks 4 and 5.
4. The hand-over when the user's worker is slow, never arrives, or arrives before the old worker has gone: the client is not evicted during the window, is refused with a clear message after the limit, and two workers never run at once. Tests: Task 3.
5. A password or key code in a log line (helper, worker, broker). Tests: Tasks 5 and 6 (log text checks), live grep in Task 13.

## Decisions taken in this plan

- **B1 The seat stays on `SCDynamicStoreCopyConsoleUser`.** P10 ran on a fresh boot (console session uid 88) and the broker saw "nobody, uid 0" and accepted the root worker, so the existing watcher is right in both states. `IOConsoleUsers` is read only by the input helper (it needs the uid), and for the two-signal check in Task 4.
- **B2 The helper serves the login window only.** The signed-in session and the lock screen keep `CGEventPoster` (proven in plan 2b and step 3). `IOHIDPostEvent` from the console uid at the lock screen and in a signed-in session was never tested (R3c "Open", R8-7 "Not checked"), so using it there would be an untested change. Gate D check G8 proves the CGEvent path still works after this plan.
- **B3 Watchdog.** Every post waits at most 400 ms for a one-byte answer from the helper. No answer means the helper is killed (SIGKILL), reaped, and a new one is started at most every 5 s. Held keys and buttons are released by the new helper before the next event.
- **B4 Hand-over ready limit.** The broker's "worker ready" limit stays 15 s for a plain user seat. At the login window and during a hand-over between the login window and a user it is 45 s (`ConsoleHostController::setHandOverReadyLimit`). The P10 freeze of about 15 s was the test route's own broker waiting for a worker that could never reach it (see spec 4.4); the product has one broker.
- **B5 Install layout.** `/Library/Application Support/Farside/bin/` holds `farside-console-host` and `farside-worker.app` (root:wheel, no group or other write); `bin.prev/` keeps the previous copy. The allow-list is `/Library/Application Support/Farside/login-window-users` (root:wheel 0644, one account name per line, `#` comments).
- **B6 L6 is conditional.** Task 9 first reproduces "a minimised client locks the Mac" on the current build. If it does not reproduce, L6 is closed and wire 24 stays.

## Removal map (the throwaway code goes, task by task)

| Throwaway (Plan A) | Replaced by | Removed in |
|---|---|---|
| `FARSIDE_LWPROBE_ALLOW_ROOT_WORKER` guards: `ConsoleSeat.h` `activeSessionUid`, `ConsoleHandoff.h` `Target::valid`, `ConsoleWorkerWire.h` `hello()`, `ConsoleAdmission.h` `ownerOnly`, `MacConsoleSeat.*` `sessionsFor` | `Target::Kind`, `Session::loginWindow`, allow-list admission | Task 1 and Task 2 |
| `server/LwprobeRoute.h`, `autotests/LwprobeRouteTest.cpp`, the `lwprobe` calls in `workermain.cpp` | nothing (product path is chosen by `--seat`) | Task 5 |
| `server/mac/LwprobeIohidPoster.{h,cpp}`, `LwprobeInputProtocol.h`, `autotests/MacLwprobeInputTest.cpp`, library `KRdpMacLwprobe` | `LoginWindowInput*`, library `KRdpMacLoginWindowInput` | Task 4 (protocol) and Task 5 (poster) |
| `server/mac/LoginWindowProbe.{h,cpp}`, `LoginWindowProbeGuard.h`, `LoginWindowProbeKeys.h`, `autotests/MacLoginWindowProbeGuardTest.cpp`, the `--lw-probe` dispatch | nothing (`ConsoleSessionEntry` moves in Task 4) | Task 11 |
| `scripts/mac/lw-probe.sh`, `autotests/MacLwProbeScriptTest.sh` | `farside-services.sh` | Task 11 |
| every comment `lwprobe: removed in plan B` | nothing | Task 11 (final `git grep` must be empty) |

## Deferred minors from the ledger: what still applies

| Ledger item | Verdict | Where |
|---|---|---|
| A3 argument guard is a denylist; A3 `lw-probe.sh` bodies | moot, script removed | Task 11 |
| A3 bootout swallows every error, uninstall does not confirm the job is gone | applies to `farside-services.sh` | Task 10 |
| A3 lint passes silently when `plutil` is absent on Darwin | applies | Task 10 |
| A3 install and uninstall bodies untested | applies | Task 10 (tests through `FARSIDE_ROOT`) |
| A3 `cp -R` keeps symlinks inside the bundle | applies | Task 10 |
| A2 capture threading, pam scrub, `--lw-probe` with no name, diff output, guard between pointer move and letters | moot, probe removed (the last idea becomes the per-post console check) | Tasks 5, 11 |
| A2 Hal `HostFileStagerTest` time flake | not ours; rerun alone | `HAL_UNIT` note |
| A4c/A4d `moved=` read after 80 ms, stale rc text, relative `NX_MOUSEMOVED` semantics | moot, probe removed, absolute moves only | Task 5 |
| A4c `kIOHIDParamConnectType` from memory; A4d `SInt16` cast | applies | Task 5 (header constant), Task 4 (pure clamp with tests) |
| A5 M1 route listens on 0.0.0.0, M2, M6, M7 | moot, route removed | Task 5 |
| A5 M3 held keys and buttons not released | applies | Tasks 4, 5 |
| A5 M4 helper not killed or reaped | applies | Task 5 |
| A5 M5 `ownerOnly` would admit uid 0 on a root seat | applies | Tasks 1, 2 |
| A5 M8 helper selection uses one console signal | applies | Tasks 4, 5 |
| A5 M9 click `eventNum` and drag untested | click is a live check (G2); drag is posted as a move and is not needed for password entry | Task 13, Task 12 doc |

---

### Task 1: The login-window seat kind (replaces the route's guards)

**Files:**
- Create: `server/LoginWindowSeat.h`
- Modify: `server/ConsoleSeat.h`, `server/ConsoleHandoff.h`, `server/ConsoleWorkerWire.h` (`hello()` and the include), `server/ConsoleAdmission.h`, `server/mac/MacConsoleSeat.h`, `server/mac/MacConsoleSeat.cpp`
- Modify (tests): `autotests/ConsoleHandoffTest.cpp`, `autotests/MacConsoleSeatTest.cpp`, `autotests/ConsoleWorkerWireTest.cpp`, `autotests/LwprobeRouteTest.cpp` (delete the five guarded-place slots; the file goes in Task 5)

**Interfaces:**
- Produces: `KRdp::LoginWindowSeat::sessionId()` returns `QString` `"console-loginwindow"`. `ConsoleSeat::Session::loginWindow` (bool, default false, last member). `ConsoleHandoff::Target::Kind { User, LoginWindow }` and `Target::kind` (last member, default `User`). `Target::valid()` takes no argument: a `User` target needs `uid != 0`; a `LoginWindow` target needs `uid == 0` and `sessionId == LoginWindowSeat::sessionId()`. `ConsoleSeat::activeSessionUid(sessions, adapter, seat)` loses its fourth parameter. `MacConsoleSeat::sessionsFor(user, uid)` loses its third parameter and returns a login-window session when nobody owns the console.
- Consumes: nothing from earlier tasks.

- [ ] **Step 1: Write the failing tests.** In `autotests/ConsoleHandoffTest.cpp` add after `user()`:

```cpp
ConsoleSeat::Session loginWindow()
{
    ConsoleSeat::Session session{QStringLiteral("console-loginwindow"), QStringLiteral("loginwindow"), QStringLiteral("seat0"), QStringLiteral("wayland"),
                                 QStringLiteral("user"), QStringLiteral("active"), true, 0};
    session.loginWindow = true;
    return session;
}
```

Add the declarations `void loginWindowTargetIsValidOnlyForRootAndItsOwnId(); void linuxTargetsWithUidZeroStayInvalid(); void theLoginWindowAndAUserTakeTurns();` to the class and these bodies:

```cpp
void ConsoleHandoffTest::loginWindowTargetIsValidOnlyForRootAndItsOwnId()
{
    const auto target = ConsoleHandoff::targetFor({loginWindow()});
    QVERIFY(target.valid());
    QCOMPARE(target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
    QCOMPARE(target.uid, 0u);
    auto wrongId = target;
    wrongId.sessionId = QStringLiteral("console-0");
    QVERIFY(!wrongId.valid());
    auto asUser = target;
    asUser.kind = ConsoleHandoff::Target::Kind::User;
    QVERIFY(!asUser.valid()); // a user target never runs as root
    auto notRoot = target;
    notRoot.uid = 501;
    QVERIFY(!notRoot.valid()); // the login window is always root
}

void ConsoleHandoffTest::linuxTargetsWithUidZeroStayInvalid()
{
    auto session = user();
    session.uid = 0;
    QVERIFY(!ConsoleHandoff::targetFor({session}).valid());
    QVERIFY(!ConsoleSeat::activeSessionUid({session}, ConsoleSeat::Adapter::PhysicalUser).has_value());
    QVERIFY(ConsoleHandoff::targetFor({user()}).valid());
    QCOMPARE(ConsoleHandoff::targetFor({user()}).kind, ConsoleHandoff::Target::Kind::User);
}

void ConsoleHandoffTest::theLoginWindowAndAUserTakeTurns()
{
    ConsoleHandoff::State state;
    const auto lw = ConsoleHandoff::targetFor({loginWindow()});
    const auto me = ConsoleHandoff::targetFor({user()});
    QVERIFY(state.select(lw).startWorker);
    QVERIFY(state.workerReady(lw).grantInput);
    const auto stop = state.select(me); // sign-in
    QVERIFY(stop.revokeInput);
    QVERIFY(stop.stopWorker);
    QVERIFY(!stop.startWorker);
    QVERIFY(!state.inputEnabled());
    const auto start = state.workerStopped();
    QVERIFY(start.startWorker);
    QCOMPARE(start.target, me);
    const auto ready = state.workerReady(me);
    QVERIFY(ready.grantInput && ready.resetGraphics && ready.requestKeyFrame);
    QVERIFY(state.select(lw).stopWorker); // logout
    const auto back = state.workerStopped();
    QVERIFY(back.startWorker);
    QCOMPARE(back.target, lw);
}
```

In `autotests/MacConsoleSeatTest.cpp` replace `theLoginWindowIsNobody` and `theRootSeatNeedsTheSwitch` (including the `// lwprobe` comment) with:

```cpp
    void theLoginWindowIsTheSeatWhenNobodyOwnsTheConsole()
    {
        for (const QString &name : {QString(), QStringLiteral("loginwindow")}) {
            const auto sessions = MacConsoleSeat::sessionsFor(name, 0);
            QCOMPARE(sessions.size(), 1);
            QVERIFY(sessions.first().loginWindow);
            QCOMPARE(sessions.first().uid, 0u);
            QCOMPARE(sessions.first().id, QStringLiteral("console-loginwindow"));
            const auto target = ConsoleHandoff::targetFor(sessions);
            QVERIFY(target.valid());
            QCOMPARE(target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        }
    }

    void everythingElseThatLooksLikeNobodyIsRefused()
    {
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("root"), 0).isEmpty()); // a named root user is nobody's desktop
        QVERIFY(MacConsoleSeat::sessionsFor({}, 88).isEmpty());                    // no name but a user id: unclear, refused
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("loginwindow"), 88).isEmpty());
    }
```

Keep `aSignedInUserIsTheTarget` and add `QVERIFY(!sessions.first().loginWindow); QCOMPARE(target.kind, ConsoleHandoff::Target::Kind::User);` to it. In `autotests/ConsoleWorkerWireTest.cpp` add `#include "LoginWindowSeat.h"` and a slot (declare it in the class like its neighbours):

```cpp
void ConsoleWorkerWireTest::helloAcceptsUidZeroOnlyForTheLoginWindow()
{
    const auto decode = [](const Hello &greeting) -> std::optional<Hello> {
        Deframer deframer;
        deframer.feed(frame(greeting));
        const auto record = deframer.next();
        return record ? hello(*record) : std::nullopt;
    };
    QVERIFY(decode({LoginWindowSeat::sessionId(), 0, QByteArray("t")}));
    QVERIFY(!decode({QStringLiteral("console-0"), 0, QByteArray("t")}));              // root claiming a user desktop
    QVERIFY(!decode({LoginWindowSeat::sessionId(), 501, QByteArray("t")}));           // the login window id from a user
    QVERIFY(decode({QStringLiteral("console-501"), 501, QByteArray("t")}));
}
```

In `autotests/LwprobeRouteTest.cpp` delete the slots `targetWithUidZero`, `activeSessionUidOfTheRootSeat`, `ownerOnlyAdmission`, `helloWithUidZero` and their declarations (they test the guards this task removes).

- [ ] **Step 2: Run the tests, expect failure.** `HAL_BUILD` fails to compile (`loginWindow` and `Kind` are unknown). That is the expected red.

- [ ] **Step 3: Implement.** Create `server/LoginWindowSeat.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

namespace KRdp::LoginWindowSeat
{
/** The session id of the macOS login window. The broker's Target, the seat list and the worker's Hello agree on it. */
inline QString sessionId()
{
    return QStringLiteral("console-loginwindow");
}
}
```

`server/ConsoleSeat.h`: replace `#include "LwprobeRoute.h" // lwprobe...` with nothing; add to `Session` after `objectPath`: `bool loginWindow = false; ///< macOS: nobody owns the console and the login window is on it (uid is 0).`; replace `activeSessionUid` with:

```cpp
inline std::optional<quint32> activeSessionUid(const QList<Session> &sessions, Adapter adapter, const QString &seat = QStringLiteral("seat0"))
{
    for (const auto &session : sessions) {
        const bool selected = (adapter == Adapter::PhysicalUser && isPhysicalUser(session, seat)) || (adapter == Adapter::Greeter && isGreeter(session, seat));
        if (selected && (session.uid != 0 || session.loginWindow)) {
            return session.uid;
        }
    }
    return std::nullopt;
}
```

`server/ConsoleHandoff.h`: add `#include "LoginWindowSeat.h"`; replace `Target` and `targetFor` with:

```cpp
struct Target {
    enum class Kind : quint8 { User, LoginWindow };
    ConsoleSeat::Adapter adapter = ConsoleSeat::Adapter::None;
    QString sessionId;
    quint32 uid = 0;
    Kind kind = Kind::User;

    bool valid() const
    {
        if (adapter == ConsoleSeat::Adapter::None || sessionId.isEmpty()) {
            return false;
        }
        if (kind == Kind::LoginWindow) {
            return uid == 0 && sessionId == LoginWindowSeat::sessionId();
        }
        return uid != 0;
    }
    bool operator==(const Target &) const = default;
};

inline Target targetFor(const QList<ConsoleSeat::Session> &sessions, const QString &seat = QStringLiteral("seat0"))
{
    const auto adapter = ConsoleSeat::adapterFor(sessions, seat);
    const auto id = ConsoleSeat::activeSessionId(sessions, adapter, seat);
    Target target{adapter, id, ConsoleSeat::activeSessionUid(sessions, adapter, seat).value_or(0)};
    if (const auto found = ConsoleSeat::find(sessions, id); found && found->loginWindow) {
        target.kind = Target::Kind::LoginWindow;
    }
    return target;
}
```

`server/ConsoleWorkerWire.h`: replace `#include "LwprobeRoute.h" // lwprobe...` by `#include "LoginWindowSeat.h"` and the end of `hello()` with:

```cpp
    const bool loginWindow = result.sessionId == LoginWindowSeat::sessionId();
    return stream.status() == QDataStream::Ok && stream.atEnd() && !result.sessionId.isEmpty() && (loginWindow ? result.uid == 0 : result.uid != 0) && !result.token.isEmpty()
        ? std::optional<Hello>(result)
        : std::nullopt;
```

`server/ConsoleAdmission.h`: remove the lwprobe parameter and block. For this task `ownerOnly` becomes (Task 2 widens it):

```cpp
inline bool ownerOnly(const ConsoleHandoff::Target &seat, std::optional<quint32> clientUid)
{
    return clientUid && seat.adapter == ConsoleSeat::Adapter::PhysicalUser && seat.kind == ConsoleHandoff::Target::Kind::User && *clientUid == seat.uid;
}
```

`server/mac/MacConsoleSeat.h`: drop the `LwprobeRoute.h` include and the third parameter; update the comment to "one active session, or the login window when nobody owns the console". `server/mac/MacConsoleSeat.cpp`:

```cpp
QList<ConsoleSeat::Session> sessionsFor(const QString &user, quint32 uid)
{
    const bool nobody = user.isEmpty() || user == QLatin1String("loginwindow");
    ConsoleSeat::Session session;
    session.seat = QStringLiteral("seat0");
    session.type = QStringLiteral("wayland");
    session.sessionClass = QStringLiteral("user");
    session.state = QStringLiteral("active");
    session.active = true;
    if (nobody) {
        if (uid != 0) return {}; // no name but a user id: unclear, refused
        session.id = LoginWindowSeat::sessionId();
        session.user = QStringLiteral("loginwindow");
        session.uid = 0;
        session.loginWindow = true;
        return {session};
    }
    if (uid == 0) return {}; // a named root user is nobody's desktop
    session.id = sessionId(uid);
    session.user = user;
    session.uid = uid;
    return {session};
}
```

Other users of the removed parameters: run `git grep -n "allowRootUid\|allowRootSeat\|lwprobeUid\|LwprobeRoute::" -- server src autotests` and fix each remaining hit that is in a guarded place; hits in `LwprobeIohidPoster.cpp`, `LwprobeInputProtocol.h`, `workermain.cpp` and `LwprobeRoute*` belong to Task 5 and stay.

- [ ] **Step 4: Run.** `HAL_BUILD`, then `ctest --test-dir build -L unit -R 'ConsoleHandoffTest|ConsoleWorkerWireTest|ConsoleSeatTest|LwprobeRouteTest'` with the Hal environment: all pass. `SYNC`, then `MAC_TEST 'MacConsoleSeatTest|ConsoleHandoffTest|ConsoleWorkerWireTest|MacWorkerTest|MacWorkerSeamTest'`: all pass.

- [ ] **Step 5: Linux regression.** `HAL_UNIT` and `HAL_LOOPBACK`: counts equal the baseline minus the four deleted `LwprobeRouteTest` slots (they are slots, not tests, so the totals stay 181 and 15). Any `ConsoleHostLifecycleTest` or `ConsoleHostControllerTest` failure is a real regression: stop and fix.

- [ ] **Step 6: Commit.**

```bash
git add server/LoginWindowSeat.h server/ConsoleSeat.h server/ConsoleHandoff.h server/ConsoleWorkerWire.h server/ConsoleAdmission.h server/mac/MacConsoleSeat.h server/mac/MacConsoleSeat.cpp autotests/ConsoleHandoffTest.cpp autotests/MacConsoleSeatTest.cpp autotests/ConsoleWorkerWireTest.cpp autotests/LwprobeRouteTest.cpp
git commit -m "mac login window: seat kind for the login window, replaces the route guards"
```

**Definition of Done:** [ ] red then green quoted for the three handoff tests, the seat tests and the hello test; [ ] `git grep -n "allowRootUid\|allowRootSeat\|lwprobeUid" -- server src autotests` shows no hit in `ConsoleSeat.h`, `ConsoleHandoff.h`, `ConsoleWorkerWire.h`, `ConsoleAdmission.h`, `MacConsoleSeat.*`; [ ] Mac targeted tests and Hal unit and loopback totals from real runs; [ ] commit hash; [ ] no background task left.

---

### Task 2: Allow-list and admission at the login window (L1)

**Files:**
- Create: `server/LoginWindowAllowList.h`, `autotests/LoginWindowAllowListTest.cpp`
- Modify: `server/ConsoleAdmission.h`, `server/ConsoleHostController.h`, `server/ConsoleHostController.cpp` (`admissible`, `refusalMessage`, new setter), `server/mac/consolehost.cpp`
- Modify (tests): `autotests/ConsoleHostLifecycleTest.cpp`, `autotests/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: `Target::Kind` (Task 1).
- Produces:
  - `KRdp::LoginWindowAllowList::DefaultPath` (`"/Library/Application Support/Farside/login-window-users"`).
  - `bool validAccountName(const QString &)`; `struct Parsed { QStringList names; int rejected = 0; }`; `Parsed parse(const QByteArray &text)`.
  - `using UidLookup = std::function<std::optional<quint32>(const QString &)>`; `QSet<quint32> resolve(const QStringList &names, const UidLookup &lookup)` (never contains 0).
  - `enum class FileProblem { None, Missing, NotRegular, NotOwnedByRoot, WritableByOthers, TooLarge, Unreadable }`; `FileProblem checkFile(mode_t mode, uid_t owner, off_t size, uid_t requiredOwner)`; `QString describe(FileProblem)`.
  - `class Source { Source(QString path, UidLookup lookup, uid_t requiredOwner = 0); QSet<quint32> uids(); FileProblem problem() const; }` (re-reads when the file's mtime, size or inode changes; any problem gives an empty set).
  - `ConsoleAdmission::ownerOnly(const Target &seat, std::optional<quint32> clientUid, const QSet<quint32> &loginWindowUids = {})`.
  - `ConsoleHostController::setLoginWindowUids(std::function<QSet<quint32>()> provider)` and `QString loginWindowRefusal() const`.

- [ ] **Step 1: Write the failing tests.** `autotests/LoginWindowAllowListTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>
#include <unistd.h>

#include "LoginWindowAllowList.h"

using namespace KRdp::LoginWindowAllowList;

class LoginWindowAllowListTest : public QObject
{
    Q_OBJECT
    static UidLookup lookup()
    {
        return [](const QString &name) -> std::optional<quint32> {
            if (name == QLatin1String("steve")) return 501;
            if (name == QLatin1String("Anna.B")) return 502;
            if (name == QLatin1String("root")) return 0;
            return std::nullopt;
        };
    }
    static QString write(QTemporaryDir &dir, const QByteArray &text, mode_t mode = 0644)
    {
        const QString path = dir.filePath(QStringLiteral("users"));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return {};
        file.write(text);
        file.close();
        ::chmod(QFile::encodeName(path).constData(), mode);
        return path;
    }

private Q_SLOTS:
    void namesAreMacShortNames_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("valid");
        QTest::newRow("plain") << "steve" << true;
        QTest::newRow("dot and capital") << "Anna.B" << true;
        QTest::newRow("underscore start") << "_svc" << true;
        QTest::newRow("empty") << "" << false;
        QTest::newRow("space") << "a b" << false;
        QTest::newRow("slash") << "a/b" << false;
        QTest::newRow("leading dash") << "-x" << false;
        QTest::newRow("markup") << "a<b" << false;
        QTest::newRow("32 characters") << QString(32, QLatin1Char('a')) << false;
        QTest::newRow("31 characters") << QString(31, QLatin1Char('a')) << true;
    }
    void namesAreMacShortNames()
    {
        QFETCH(QString, name);
        QFETCH(bool, valid);
        QCOMPARE(validAccountName(name), valid);
    }

    void parseKeepsNamesSkipsCommentsAndCountsRejects()
    {
        const auto parsed = parse("# who may sign in\n\nsteve\n  Anna.B  \nbad name\n# steve again\nroot\n");
        QCOMPARE(parsed.names, (QStringList{QStringLiteral("steve"), QStringLiteral("Anna.B"), QStringLiteral("root")}));
        QCOMPARE(parsed.rejected, 1);
    }

    void resolveNeverReturnsRootOrUnknownAccounts()
    {
        const auto uids = resolve({QStringLiteral("steve"), QStringLiteral("root"), QStringLiteral("nobody-here")}, lookup());
        QCOMPARE(uids, (QSet<quint32>{501}));
    }

    void fileChecks_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<int>("owner");
        QTest::addColumn<int>("size");
        QTest::addColumn<int>("expected");
        QTest::newRow("good") << int(S_IFREG | 0644) << 0 << 40 << int(FileProblem::None);
        QTest::newRow("directory") << int(S_IFDIR | 0755) << 0 << 40 << int(FileProblem::NotRegular);
        QTest::newRow("symlink") << int(S_IFLNK | 0777) << 0 << 40 << int(FileProblem::NotRegular);
        QTest::newRow("owned by a user") << int(S_IFREG | 0644) << 501 << 40 << int(FileProblem::NotOwnedByRoot);
        QTest::newRow("group writable") << int(S_IFREG | 0664) << 0 << 40 << int(FileProblem::WritableByOthers);
        QTest::newRow("world writable") << int(S_IFREG | 0646) << 0 << 40 << int(FileProblem::WritableByOthers);
        QTest::newRow("too large") << int(S_IFREG | 0644) << 0 << 100000 << int(FileProblem::TooLarge);
    }
    void fileChecks()
    {
        QFETCH(int, mode);
        QFETCH(int, owner);
        QFETCH(int, size);
        QFETCH(int, expected);
        QCOMPARE(int(checkFile(mode_t(mode), uid_t(owner), off_t(size), 0)), expected);
    }

    void aSafeFileAdmitsItsAccountsAndAnUnsafeOneAdmitsNobody()
    {
        QTemporaryDir dir;
        const uid_t me = ::getuid();
        const QString good = write(dir, "steve\nAnna.B\n");
        Source source(good, lookup(), me); // the test owns the file; the product requires root
        QCOMPARE(source.uids(), (QSet<quint32>{501, 502}));
        QCOMPARE(source.problem(), FileProblem::None);
        Source rootOnly(good, lookup(), 0); // owner check: a file of this user is not root's
        if (me != 0) {
            QVERIFY(rootOnly.uids().isEmpty());
            QCOMPARE(rootOnly.problem(), FileProblem::NotOwnedByRoot);
        }
        ::chmod(QFile::encodeName(good).constData(), 0666);
        Source open(good, lookup(), me);
        QVERIFY(open.uids().isEmpty());
        QCOMPARE(open.problem(), FileProblem::WritableByOthers);
        Source missing(dir.filePath(QStringLiteral("nothing")), lookup(), me);
        QVERIFY(missing.uids().isEmpty());
        QCOMPARE(missing.problem(), FileProblem::Missing);
    }

    void aSymlinkIsNeverFollowed()
    {
        QTemporaryDir dir;
        const QString target = write(dir, "steve\n");
        const QString link = dir.filePath(QStringLiteral("link"));
        QVERIFY(QFile::link(target, link));
        Source source(link, lookup(), ::getuid());
        QVERIFY(source.uids().isEmpty());
        QVERIFY(source.problem() != FileProblem::None);
    }

    void aChangedFileIsReadAgain()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        Source source(path, lookup(), ::getuid());
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        QTest::qWait(1100); // mtime has one-second resolution on some file systems
        write(dir, "steve\nAnna.B\n");
        QCOMPARE(source.uids(), (QSet<quint32>{501, 502}));
        write(dir, "");
        QTest::qWait(1100);
        write(dir, "");
        QVERIFY(source.uids().isEmpty()); // an empty file admits nobody
    }
};

QTEST_GUILESS_MAIN(LoginWindowAllowListTest)
#include "LoginWindowAllowListTest.moc"
```

In `autotests/ConsoleHostLifecycleTest.cpp` add `#include "LoginWindowSeat.h"`, `#include <QSet>`, the helper below the `user()` helper, and these slots:

```cpp
ConsoleSeat::Session loginWindowSession()
{
    ConsoleSeat::Session session = user(LoginWindowSeat::sessionId(), 0);
    session.user = QStringLiteral("loginwindow");
    session.loginWindow = true;
    return session;
}
```

```cpp
    // L1: at the login window only an allow-listed account is admitted, whatever its password was.
    void theLoginWindowAdmitsOnlyAllowListedAccounts()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{501}; });
        quint32 uid = 502;
        host.setUidResolver([&uid](RdpConnection *) -> std::optional<quint32> { return uid; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection stranger(&server, -1);
        host.addClient(&stranger);
        Q_EMIT stranger.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
        uid = 501;
        RdpConnection listed(&server, -1);
        host.addClient(&listed);
        const auto listedId = host.m_clients.back()->id;
        Q_EMIT listed.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(listedId));
        QCOMPARE(refused.size(), 1);
    }

    void anEmptyOrMissingAllowListAdmitsNobodyAndSaysWhy()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{}; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 501; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
        QVERIFY(host.refusalMessage(false).contains(QStringLiteral("allow-list")));
        QVERIFY(!host.refusalMessage(false).contains(QStringLiteral("someone has to be signed in")));
    }

    void withoutAProviderNobodyIsAdmittedAtTheLoginWindow()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 501; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
    }

    void aSignedInUserKeepsTheOldOwnerOnlyRuleEvenForAnAllowListedAccount()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{501, 502}; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 502; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), 501)});
        RdpConnection other(&server, -1);
        host.addClient(&other);
        Q_EMIT other.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
    }
```

In the Lifecycle test file the existing slot `ownerOnlyRefusesEveryoneButTheConsoleUser` expects the message "only the user who is signed in at this computer may connect, and someone has to be signed in" after `setSeatSessions({})` (nobody, no seat at all). That stays true: the message is unchanged when the seat is empty. Add `QVERIFY(true)` nowhere; just re-run it.

Also add `ConsoleAdmission` pure rows to the existing `admissionMatrix` slot, or a new slot:

```cpp
    void ownerOnlyAtTheLoginWindow()
    {
        using ConsoleAdmission::ownerOnly;
        const auto lw = ConsoleHandoff::targetFor({loginWindowSession()});
        QVERIFY(ownerOnly(lw, 501, {501}));
        QVERIFY(!ownerOnly(lw, 502, {501}));
        QVERIFY(!ownerOnly(lw, std::nullopt, {501}));
        QVERIFY(!ownerOnly(lw, 0, {0, 501}));   // root is never a client (A5 M5)
        QVERIFY(!ownerOnly(lw, 501, {}));
        const auto me = ConsoleHandoff::targetFor({user(QStringLiteral("console-501"), 501)});
        QVERIFY(ownerOnly(me, 501, {}));
        QVERIFY(!ownerOnly(me, 502, {502}));
    }
```

- [ ] **Step 2: Run, expect failure.** Register the new test (see Global Constraints: `autotests/CMakeLists.txt` with `target_include_directories(... ${CMAKE_SOURCE_DIR}/server)` and `Qt6::Test Qt6::Core`, `MacTests.cmake` as `krdp_mac_test(LoginWindowAllowListTest)`, `TestLabels.cmake` unit list). `HAL_BUILD` fails: `LoginWindowAllowList.h` and `setLoginWindowUids` do not exist.

- [ ] **Step 3: Implement.** `server/LoginWindowAllowList.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QDebug>
#include <QSet>
#include <QString>
#include <QStringList>

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <functional>
#include <optional>

namespace KRdp::LoginWindowAllowList
{
inline constexpr char DefaultPath[] = "/Library/Application Support/Farside/login-window-users";
inline constexpr off_t MaxFileSize = 4096;

/** A macOS short name as this feature accepts it: letters, digits, underscore, dot and dash, not starting with a dash or dot, at most 31 characters. */
inline bool validAccountName(const QString &name)
{
    if (name.isEmpty() || name.size() > 31) return false;
    for (qsizetype i = 0; i < name.size(); ++i) {
        const char16_t c = name.at(i).unicode();
        const bool letter = (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z');
        const bool digit = c >= u'0' && c <= u'9';
        const bool first = letter || digit || c == u'_';
        if (i == 0 ? !first : !(first || c == u'.' || c == u'-')) return false;
    }
    return true;
}

struct Parsed {
    QStringList names;
    int rejected = 0; ///< lines that are not comments, not blank and not a valid name
};

inline Parsed parse(const QByteArray &text)
{
    Parsed result;
    for (const QByteArray &raw : text.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (validAccountName(line)) result.names.append(line);
        else ++result.rejected;
    }
    return result;
}

using UidLookup = std::function<std::optional<quint32>(const QString &)>;

/** The uids of \a names that exist and are not root. */
inline QSet<quint32> resolve(const QStringList &names, const UidLookup &lookup)
{
    QSet<quint32> uids;
    for (const QString &name : names) {
        const auto uid = lookup ? lookup(name) : std::nullopt;
        if (uid && *uid != 0) uids.insert(*uid);
    }
    return uids;
}

inline UidLookup systemLookup()
{
    return [](const QString &name) -> std::optional<quint32> {
        const QByteArray local = name.toLocal8Bit();
        const struct passwd *entry = ::getpwnam(local.constData());
        if (!entry) return std::nullopt;
        return quint32(entry->pw_uid);
    };
}

enum class FileProblem { None, Missing, NotRegular, NotOwnedByRoot, WritableByOthers, TooLarge, Unreadable };

inline FileProblem checkFile(mode_t mode, uid_t owner, off_t size, uid_t requiredOwner)
{
    if (!S_ISREG(mode)) return FileProblem::NotRegular;
    if (owner != requiredOwner) return FileProblem::NotOwnedByRoot;
    if (mode & (S_IWGRP | S_IWOTH)) return FileProblem::WritableByOthers;
    if (size > MaxFileSize) return FileProblem::TooLarge;
    return FileProblem::None;
}

inline QString describe(FileProblem problem)
{
    switch (problem) {
    case FileProblem::None: return QStringLiteral("ok");
    case FileProblem::Missing: return QStringLiteral("the file does not exist");
    case FileProblem::NotRegular: return QStringLiteral("it is not a plain file (a link or a folder)");
    case FileProblem::NotOwnedByRoot: return QStringLiteral("it is not owned by root");
    case FileProblem::WritableByOthers: return QStringLiteral("other accounts can write to it");
    case FileProblem::TooLarge: return QStringLiteral("it is larger than 4096 bytes");
    case FileProblem::Unreadable: return QStringLiteral("it cannot be read");
    }
    return {};
}

/** The allow-list file, checked and read through one descriptor opened without following links; read again only when it changed. */
class Source
{
public:
    Source(QString path, UidLookup lookup, uid_t requiredOwner = 0)
        : m_path(std::move(path))
        , m_lookup(std::move(lookup))
        , m_owner(requiredOwner)
    {
    }

    QSet<quint32> uids()
    {
        refresh();
        return m_uids;
    }
    FileProblem problem() const { return m_problem; }

private:
    void refresh()
    {
        const QByteArray encoded = QFile::encodeName(m_path);
        const int fd = ::open(encoded.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            settle(errno == ENOENT ? FileProblem::Missing : (errno == ELOOP ? FileProblem::NotRegular : FileProblem::Unreadable), {});
            return;
        }
        struct stat info{};
        if (::fstat(fd, &info) != 0) {
            ::close(fd);
            settle(FileProblem::Unreadable, {});
            return;
        }
        const FileProblem found = checkFile(info.st_mode, info.st_uid, info.st_size, m_owner);
        const Stamp stamp{info.st_ino, info.st_size, qint64(info.st_mtimespec.tv_sec) * 1000000000 + info.st_mtimespec.tv_nsec};
        if (found == FileProblem::None && m_haveStamp && stamp == m_stamp && m_problem == FileProblem::None) {
            ::close(fd);
            return; // unchanged
        }
        QByteArray text;
        if (found == FileProblem::None) {
            char buffer[512];
            ssize_t got = 0;
            while ((got = ::read(fd, buffer, sizeof buffer)) > 0) text.append(buffer, qsizetype(got));
        }
        ::close(fd);
        m_stamp = stamp;
        m_haveStamp = true;
        settle(found, found == FileProblem::None ? resolve(parse(text).names, m_lookup) : QSet<quint32>{});
    }

    void settle(FileProblem problem, const QSet<quint32> &uids)
    {
        if (problem != m_problem || uids != m_uids) {
            if (problem != FileProblem::None) {
                qWarning().noquote() << "Login window allow-list" << m_path << "is not used:" << describe(problem) << "- nobody is admitted at the login window";
            } else {
                qInfo().noquote() << "Login window allow-list read:" << uids.size() << "account(s)";
            }
        }
        m_problem = problem;
        m_uids = uids;
        if (problem != FileProblem::None) m_haveStamp = false;
    }

    struct Stamp {
        quint64 inode = 0;
        qint64 size = 0;
        qint64 mtimeNs = 0;
        bool operator==(const Stamp &) const = default;
    };
    QString m_path;
    UidLookup m_lookup;
    uid_t m_owner;
    Stamp m_stamp;
    bool m_haveStamp = false;
    FileProblem m_problem = FileProblem::Missing;
    QSet<quint32> m_uids;
};
}
```

Notes for the implementer: `st_mtimespec` is the macOS name; on Linux the field is `st_mtim`. Wrap in a small `#ifdef Q_OS_MACOS` helper `mtimeNs(const struct stat &)` so the header builds on both; add `#include <QFile>`; `errno` needs `<cerrno>`. The log line names the path and the cause, never the account names.

`server/ConsoleAdmission.h`: `#include <QSet>` and:

```cpp
inline bool ownerOnly(const ConsoleHandoff::Target &seat, std::optional<quint32> clientUid, const QSet<quint32> &loginWindowUids = {})
{
    if (!clientUid || seat.adapter != ConsoleSeat::Adapter::PhysicalUser) return false;
    if (seat.kind == ConsoleHandoff::Target::Kind::LoginWindow) return *clientUid != 0 && loginWindowUids.contains(*clientUid);
    return *clientUid == seat.uid;
}
```

Update the doc comment above it: "only the user whose desktop is on the console, locked or not; at the login window only an account on the allow-list; nobody otherwise".

`ConsoleHostController.h`: add `using LoginWindowUids = std::function<QSet<quint32>()>; void setLoginWindowUids(LoginWindowUids provider) { m_loginWindowUids = std::move(provider); } QString loginWindowRefusal() const;` and the member `LoginWindowUids m_loginWindowUids;`. `.cpp`:

```cpp
bool ConsoleHostController::admissible(const Client &client) const
{
    const auto seat = ConsoleHandoff::targetFor(m_sessions);
    if (m_ownerOnly) {
        const QSet<quint32> listed = (seat.kind == ConsoleHandoff::Target::Kind::LoginWindow && m_loginWindowUids) ? m_loginWindowUids() : QSet<quint32>{};
        return ConsoleAdmission::ownerOnly(seat, client.uid, listed);
    }
    ...unchanged...
}

QString ConsoleHostController::loginWindowRefusal() const
{
    return u"this account is not on the allow-list for the login window of this computer, or the allow-list is empty or unsafe; ask the owner to add it"_s;
}

QString ConsoleHostController::refusalMessage(bool seatChanged) const
{
    if (m_ownerOnly) {
        if (ConsoleHandoff::targetFor(m_sessions).kind == ConsoleHandoff::Target::Kind::LoginWindow) return loginWindowRefusal();
        return u"only the user who is signed in at this computer may connect, and someone has to be signed in"_s;
    }
    ...unchanged...
}
```

The test `anEmptyOrMissingAllowListAdmitsNobodyAndSaysWhy` expects the word "allow-list" in the message: it is there. `server/mac/consolehost.cpp`: create the source and give it to the controller:

```cpp
#include "LoginWindowAllowList.h"
...
    KRdp::LoginWindowAllowList::Source allowList(QString::fromLatin1(KRdp::LoginWindowAllowList::DefaultPath), KRdp::LoginWindowAllowList::systemLookup());
    host.setLoginWindowUids([&allowList] { return allowList.uids(); });
```

(declare `allowList` before `host.setOwnerOnly(true)`; it lives as long as `main`).

- [ ] **Step 4: Run.** `HAL_BUILD`; `ctest --test-dir build -L unit -R 'LoginWindowAllowListTest|ConsoleHostLifecycleTest'` (Hal environment): pass. `SYNC` and `MAC_TEST 'LoginWindowAllowListTest|MacWorkerSeamTest|BrokerAuthenticationTest|ConnectionAdmissionTest'`: pass (`ConnectionAdmissionTest` is the existing per-source backoff: 3 failures, 2 s to 60 s; this task must not change it, which is how "lock-out counting" stays unchanged here; the live measurement is Task 13 G6).

- [ ] **Step 5: Regression and commit.** `HAL_UNIT`, `HAL_LOOPBACK` (totals up by one test). Then:

```bash
git add server/LoginWindowAllowList.h server/ConsoleAdmission.h server/ConsoleHostController.h server/ConsoleHostController.cpp server/mac/consolehost.cpp autotests/LoginWindowAllowListTest.cpp autotests/ConsoleHostLifecycleTest.cpp autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac login window: allow-list admission at the login window (L1)"
```

**Definition of Done:** [ ] red then green quoted; [ ] the five refusal cases (not listed, empty, missing, unsafe, no provider) each have a passing test; [ ] `ownerOnly(lw, 0, {0})` is false; [ ] Hal unit and loopback and Mac targeted totals from real runs; [ ] commit hash; [ ] no background task left.

---

### Task 3: Hand-over in the broker (spec 4.4, L2)

**Files:**
- Modify: `server/ConsoleHostController.h` (members and setter), `server/ConsoleHostController.cpp` (`setSeatSessions`, `armReadyDeadline`, `workerReadyDeadlineElapsed`, `setWorkerActive`, `setWorkerReadyLimit`), `server/mac/consolehost.cpp`
- Modify (tests): `autotests/ConsoleHostLifecycleTest.cpp`

**Interfaces:**
- Consumes: `loginWindowSession()` helper and `setLoginWindowUids` (Task 2), `Target::Kind` (Task 1).
- Produces: `void ConsoleHostController::setHandOverReadyLimit(int milliseconds)` (default 45000). Behaviour: while a seat change happened with an admitted client attached (or the wanted seat is the login window), the ready limit is the hand-over limit; the refusal text on expiry says the screen was not handed over in time.

How the existing machinery already helps: `setSeatSessions` runs `enforceAdmission` (an account that may still see the new seat stays connected, Task 2 rule), then `ConsoleHandoff::State::select` revokes input and stops the old worker, `workerStopped` starts the new one, `workerReady` grants input and emits `resetGraphics` plus a key frame. The client is never closed by this path. The only things that end a waiting client are the ready deadline (15 s) and a refusal. So this task is a limit change, an explicit refusal text and the test of the exact P10 order.

- [ ] **Step 1: Write the failing tests** in `autotests/ConsoleHostLifecycleTest.cpp`:

```cpp
    // P10 (R6): at sign-in the login-window worker ends, the user's worker connects 1 to 3 s later. The client stays.
    void aClientSurvivesTheSignInWhenTheWorkerEndsBeforeTheSeatChanges()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);          // the ordinary limit, short on purpose
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        QCOMPARE(launcher.launches.size(), 1);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(clientId));
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target)); // the login-window worker is ready
        QVERIFY(host.m_inputEnabled);

        // Sign-in: launchd stops the login-window worker first, the seat poll notices a second later.
        host.workerExited(launcher.launches.last().socket);
        QVERIFY(!host.m_inputEnabled);
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        QTest::qWait(300);                     // longer than the ordinary 60 ms limit
        QVERIFY(refused.isEmpty());
        QCOMPARE(host.m_clients.size(), size_t(1));
        QTRY_COMPARE(launcher.launches.size(), 2); // after the backoff step the user's worker is awaited
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::User);
        QCOMPARE(launcher.launches.last().target.uid, Me);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target)); // 1 to 3 s later in life
        QVERIFY(host.m_inputEnabled);
        QVERIFY(host.m_control.admitted(clientId));
        QTest::qWait(300);
        QVERIFY(refused.isEmpty());
    }

    void aClientSurvivesTheSignInWhenTheSeatChangesBeforeTheWorkerEnds()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)}); // seat first
        QVERIFY(host.m_handoff.draining());
        QCOMPARE(launcher.launches.size(), 1); // never two workers
        host.workerExited(launcher.launches.last().socket);
        QCOMPARE(launcher.launches.size(), 2);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::User);
        QTest::qWait(300);
        QVERIFY(refused.isEmpty());
    }

    void aHandOverThatNeverCompletesRefusesTheClientWithAClearMessage()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(400);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        QList<QJsonObject> sent;
        host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
        host.m_controlChannelOf = [](RdpConnection *) { return true; };
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.workerExited(launcher.launches.last().socket);
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        QTest::qWait(200);
        QVERIFY(refused.isEmpty());            // inside the hand-over limit
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 2000);
        const QJsonObject end = sessionEndOf(sent);
        QCOMPARE(end.value(QStringLiteral("reason")).toString(), QStringLiteral("unavailable"));
        QVERIFY(end.value(QStringLiteral("message")).toString().contains(QStringLiteral("hand")));
    }

    void aLogoutHandsTheClientBackToTheLoginWindowIfItsAccountIsListed()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        quint32 uid = Me;
        host.setUidResolver([&uid](RdpConnection *) -> std::optional<quint32> { return uid; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        RdpConnection listed(&server, -1);
        host.addClient(&listed);
        Q_EMIT listed.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.setSeatSessions({loginWindowSession()}); // logout
        QTest::qWait(100);
        QVERIFY(refused.isEmpty());            // the listed account stays
        host.workerExited(launcher.launches.last().socket);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        // another account would have been dropped at the seat change
        host.setLoginWindowUids([] { return QSet<quint32>{}; });
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        host.apply(host.m_handoff.workerReady(host.m_handoff.wantedTarget()));
        host.setSeatSessions({loginWindowSession()});
        QTRY_COMPARE(refused.size(), 1);       // no longer on the list: refused at the seat change
    }
```

(The last case asserts the re-evaluation on logout: an account that left the allow-list is dropped. If `host.apply(host.m_handoff.workerReady(...))` is refused by the state machine because the previous worker is still draining, call `host.workerExited(launcher.launches.last().socket)` first; the assertions stay.)

- [ ] **Step 2: Run, expect failure.** `HAL_BUILD` fails: `setHandOverReadyLimit` does not exist.

- [ ] **Step 3: Implement.** In `ConsoleHostController.h` add:

```cpp
    /** The ready limit while the console changes hands (login window to a user and back, or a seat that is still the login window). */
    void setHandOverReadyLimit(int milliseconds) { m_handOverReadyLimitMs = milliseconds; }
    ...
    int m_readyLimitMs = 0;
    int m_handOverReadyLimitMs = 45000;
    bool m_handOver = false;
    int readyLimitNow() const;
```

In `.cpp`:

```cpp
void ConsoleHostController::setWorkerReadyLimit(int milliseconds)
{
    m_readyLimitMs = milliseconds;
    m_readyDeadline.setInterval(milliseconds);
    if (milliseconds <= 0) m_readyDeadline.stop(); // "waits for ever" also ends a wait already running
}

int ConsoleHostController::readyLimitNow() const
{
    const bool atLoginWindow = m_handoff.wantedTarget().kind == ConsoleHandoff::Target::Kind::LoginWindow;
    return (m_handOver || atLoginWindow) ? std::max(m_handOverReadyLimitMs, m_readyLimitMs) : m_readyLimitMs;
}

void ConsoleHostController::armReadyDeadline()
{
    if (m_readyLimitMs <= 0 || m_inputEnabled || m_readyDeadline.isActive()) {
        return;
    }
    const bool waiting = std::any_of(m_clients.cbegin(), m_clients.cend(), [this](const auto &client) { return m_control.admitted(client->id); });
    if (waiting) {
        m_readyDeadline.start(readyLimitNow());
    }
}
```

`workerReadyDeadlineElapsed()`: first line `m_readyDeadline.setInterval(m_readyLimitMs);` (a start with an argument changes the interval for good); the refusal text when `m_handOver` is true and no `m_workerRefusal` is set: `refuseWaitingClients(u"the computer did not hand its screen over in time after the sign-in or logout; connect again"_s, u"unavailable"_s)`. In `setWorkerActive(bool active)` inside `if (active)`: `m_handOver = false; m_readyDeadline.setInterval(m_readyLimitMs);` next to `m_readyDeadline.stop()`.

`setSeatSessions`: after `enforceAdmission();` and before `apply(...)`:

```cpp
    const bool wasAdmitted = std::any_of(m_clients.cbegin(), m_clients.cend(), [this](const auto &client) { return m_control.admitted(client->id); });
    if (wasAdmitted && ConsoleHandoff::targetFor(m_sessions) != m_handoff.wantedTarget()) {
        m_handOver = true;
        if (m_readyDeadline.isActive()) m_readyDeadline.start(readyLimitNow()); // a wait that began with the ordinary limit gets the long one
    }
```

`server/mac/consolehost.cpp`: after `host.setWorkerReadyLimit(15000);` add `host.setHandOverReadyLimit(45000);`. Compile note: `std::max` needs `<algorithm>`.

Check the existing slot `zeroReadyLimitStopsARunningReadyTimer`: it calls `host.m_readyDeadline.start()` directly and expects `interval()==0` after `setWorkerReadyLimit(0)`: still true.

- [ ] **Step 4: Run.** `HAL_BUILD`, `ctest --test-dir build -L unit -R ConsoleHostLifecycleTest` (Hal environment): the four new slots and every old slot pass. `SYNC`, `MAC_TEST 'MacWorkerSeamTest'`: pass.

- [ ] **Step 5: Regression and commit.** `HAL_UNIT`, `HAL_LOOPBACK`. Then:

```bash
git add server/ConsoleHostController.h server/ConsoleHostController.cpp server/mac/consolehost.cpp autotests/ConsoleHostLifecycleTest.cpp
git commit -m "mac login window: the client stays through sign-in and logout (hand-over limit)"
```

- [ ] **Step 6: Evidence for the P10 explanation.** Record in `gate-d-results.md` (header section "P10 explanation") the three lines that show the test route used its own socket folder: `git show ea8da31e:scripts/mac/lw-probe.sh | grep -n "RUNDIR="` and the P10 host log lines `Console capture forwarding: false` (12:47:58.820) and `Refusing console client 1` (12:48:13.637), 14.8 s apart. **[Jev]** question per item: "Do these two log lines lie within 0.5 s of the 15 s ready limit: yes or no" (expected yes). The explanation stays "from the code" until Task 13 G2 confirms it live.

**Definition of Done:** [ ] red then green for the four slots, quoted; [ ] both orders of the P10 sequence tested; [ ] a hand-over that never completes refuses once with the new text; [ ] no existing `ConsoleHostLifecycleTest` slot changed except by Task 2's additions; [ ] Hal and Mac totals from real runs; [ ] commit hash; [ ] no background task left.

---

### Task 4: Input protocol: answers, held-input tracker, two-signal console check (pure code)

**Files:**
- Create: `server/mac/ConsoleSessionEntry.h`
- Move (git mv): `server/mac/LwprobeInputProtocol.h` to `server/mac/LoginWindowInputProtocol.h`; `autotests/MacLwprobeInputTest.cpp` to `autotests/MacLoginWindowInputTest.cpp`
- Modify: `server/mac/LoginWindowProbeKeys.h` (the `ConsoleSessionEntry` part moves out; the probe's variant list stays until Task 11), `server/mac/ConsoleSessionUid.h`, `autotests/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Produces, in `namespace KRdp::LoginWindowInput` (header `LoginWindowInputProtocol.h`):
  - everything the old `LwprobeInput` namespace had (`Message`, `FrameSize`, `Magic`, `HelperExit`, `encode`, `decode`, `fromPlanned`, `isModifierKeyCode`, `Throttle`, `RestartIntervalMs`, `LogIntervalMs`) except `useLoginWindowHelper`.
  - `inline constexpr quint8 AckByte = 0x06; NackByte = 0x15; inline constexpr int AckTimeoutMs = 400; inline constexpr int ConsoleCheckMs = 100;`
  - `qint16 clampToInt16(qint32)`.
  - `class HeldInput { void note(const Message &); std::vector<Message> releases() const; bool empty() const; void clear(); }`.
  - `struct ConsoleView { QString scName; uint scUid = 0; std::optional<ConsoleSessionEntry> session; }` and `bool loginWindowStillOnConsole(const ConsoleView &)`.
  - `template <class Port> int runHelperLoop(...)` is Task 5.
- `ConsoleSessionEntry.h` (namespace `KRdp`) holds `ConsoleSessionEntry`, `selectConsoleSession`, `consoleSessionIdProblem` (moved unchanged from `LoginWindowProbeKeys.h`, which now includes it).
- `ConsoleSessionUid.h` adds `bool consoleSessionPresent();` (one read, no wait) and loses the "Throwaway" comment.

- [ ] **Step 1: Move and rename.**

```bash
git mv server/mac/LwprobeInputProtocol.h server/mac/LoginWindowInputProtocol.h
git mv autotests/MacLwprobeInputTest.cpp autotests/MacLoginWindowInputTest.cpp
sed -i 's/LwprobeInputProtocol\.h/LoginWindowInputProtocol.h/g; s/namespace KRdp::LwprobeInput/namespace KRdp::LoginWindowInput/; s/LwprobeInput::/LoginWindowInput::/g; s/MacLwprobeInputTest/MacLoginWindowInputTest/g' server/mac/LoginWindowInputProtocol.h autotests/MacLoginWindowInputTest.cpp
```

(`sed -i` on the Linux side is fine. The Mac copy comes through `SYNC`.) In the protocol header delete the includes of `LoginWindowProbeGuard.h` and `LwprobeRoute.h`, add `#include "ConsoleSessionEntry.h"`, delete `useLoginWindowHelper` and the "throwaway" comment lines, and delete from the test the slots `theHelperIsChosenOnlyForARootWorkerAtTheLoginWindowWithTheSwitch_data`, `...WithTheSwitch` and `theSwitchOfThisProcessIsOff`. Create `server/mac/ConsoleSessionEntry.h` with the `ConsoleSessionEntry` struct, `selectConsoleSession` and `consoleSessionIdProblem` cut out of `LoginWindowProbeKeys.h` (add `#include "ConsoleSessionEntry.h"` there). In `autotests/CMakeLists.txt` rename the `MacLwprobeInputTest` block (lines about 514 to 518) to `MacLoginWindowInputTest`; in `MacTests.cmake` and `TestLabels.cmake` rename the same name. Also delete from `LoginWindowProbeKeys.h` nothing else yet (Task 11).

- [ ] **Step 2: Write the failing tests** (add to `autotests/MacLoginWindowInputTest.cpp`, inside the test class; `using namespace KRdp::LoginWindowInput;` is already at the top of the file after the sed, otherwise add it):

```cpp
    void answersAreOneByteAndDistinct()
    {
        QVERIFY(AckByte != NackByte);
        QCOMPARE(AckTimeoutMs, 400);
    }

    void clampToInt16()
    {
        QCOMPARE(LoginWindowInput::clampToInt16(0), qint16(0));
        QCOMPARE(LoginWindowInput::clampToInt16(40000), qint16(32767));
        QCOMPARE(LoginWindowInput::clampToInt16(-40000), qint16(-32768));
        QCOMPARE(LoginWindowInput::clampToInt16(-5), qint16(-5));
    }

    void heldInputRemembersWhatIsDownAndReleasesNewestFirst()
    {
        HeldInput held;
        QVERIFY(held.empty());
        Message shift; shift.type = Message::Type::Key; shift.down = true; shift.keyCode = 56;
        Message a; a.type = Message::Type::Key; a.down = true; a.keyCode = 0;
        Message b; b.type = Message::Type::Key; b.down = true; b.keyCode = 11;
        held.note(shift);
        held.note(a);
        held.note(b);
        Message aUp = a; aUp.down = false;
        held.note(aUp);                       // a is released normally
        Message click; click.type = Message::Type::Button; click.down = true; click.button = 0; click.keyCode = 1; click.x = 10; click.y = 20;
        held.note(click);
        Message move; move.type = Message::Type::Pointer; move.x = 30; move.y = 40;
        held.note(move);
        const auto releases = held.releases();
        QCOMPARE(int(releases.size()), 3);
        QCOMPARE(releases[0].type, Message::Type::Button);   // buttons first, at the last pointer position
        QVERIFY(!releases[0].down);
        QCOMPARE(releases[0].x, 30);
        QCOMPARE(releases[0].y, 40);
        QCOMPARE(releases[1].keyCode, quint16(11));           // then keys, newest first
        QVERIFY(!releases[1].down);
        QCOMPARE(releases[2].keyCode, quint16(56));
        QCOMPARE(releases[2].flags, 0u);                      // modifiers end with no flags
        held.clear();
        QVERIFY(held.empty());
        QVERIFY(held.releases().empty());
    }

    void aKeyPressedTwiceIsReleasedOnce()
    {
        HeldInput held;
        Message a; a.type = Message::Type::Key; a.down = true; a.keyCode = 0;
        held.note(a);
        held.note(a);
        QCOMPARE(int(held.releases().size()), 1);
    }

    void theLoginWindowIsStillOnTheConsoleOnlyWhenTwoSignalsAgree_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("onConsole");
        QTest::addColumn<bool>("loginDone");
        QTest::addColumn<bool>("haveSession");
        QTest::addColumn<bool>("expected");
        QTest::newRow("login window") << "loginwindow" << 0u << true << false << true << true;
        QTest::newRow("empty name") << "" << 0u << true << false << true << true;
        QTest::newRow("a user signed in") << "westers" << 501u << true << true << true << false;
        QTest::newRow("name says login window, session says login done") << "loginwindow" << 0u << true << true << true << false;
        QTest::newRow("name says user, session says login window") << "westers" << 501u << true << false << true << false;
        QTest::newRow("no session entry") << "loginwindow" << 0u << true << false << false << false;
        QTest::newRow("session not on console") << "loginwindow" << 0u << false << false << true << false;
        QTest::newRow("root named user") << "root" << 0u << true << false << true << false;
    }
    void theLoginWindowIsStillOnTheConsoleOnlyWhenTwoSignalsAgree()
    {
        QFETCH(QString, name);
        QFETCH(uint, uid);
        QFETCH(bool, onConsole);
        QFETCH(bool, loginDone);
        QFETCH(bool, haveSession);
        QFETCH(bool, expected);
        ConsoleView view;
        view.scName = name;
        view.scUid = uid;
        if (haveSession) {
            ConsoleSessionEntry entry;
            entry.onConsole = onConsole;
            entry.loginDone = loginDone;
            entry.uid = 88;
            entry.gid = 88;
            view.session = entry;
        }
        QCOMPARE(loginWindowStillOnConsole(view), expected);
    }
```

- [ ] **Step 3: Run, expect failure.** `SYNC`, `MAC_TEST MacLoginWindowInputTest` and `HAL_BUILD`: compile failure (`HeldInput`, `clampToInt16`, `ConsoleView` unknown).

- [ ] **Step 4: Implement** (append inside `namespace KRdp::LoginWindowInput` in the protocol header; `#include <vector>` and `<algorithm>`):

```cpp
/** The helper's one-byte answers: posted, or refused by the kernel (the console user id changed). */
inline constexpr quint8 AckByte = 0x06;
inline constexpr quint8 NackByte = 0x15;
/** The parent waits this long for an answer before it replaces the helper (decision B3). */
inline constexpr int AckTimeoutMs = 400;
/** The console state is read at most this often per post. */
inline constexpr int ConsoleCheckMs = 100;

inline qint16 clampToInt16(qint32 value)
{
    return qint16(std::clamp<qint32>(value, -32768, 32767));
}

/**
 * What is believed to be pressed. The parent keeps one across helpers: a helper that dies or hangs with a key down leaves it
 * down for the whole Mac, so the next helper first posts these releases. The helper keeps one too and releases on its way out.
 */
class HeldInput
{
public:
    void note(const Message &message)
    {
        switch (message.type) {
        case Message::Type::Key:
            m_keys.erase(std::remove(m_keys.begin(), m_keys.end(), message.keyCode), m_keys.end());
            if (message.down) m_keys.push_back(message.keyCode);
            break;
        case Message::Type::Button:
            if (message.button < 2) m_button[message.button] = message.down;
            m_x = message.x;
            m_y = message.y;
            break;
        case Message::Type::Pointer:
            m_x = message.x;
            m_y = message.y;
            break;
        case Message::Type::Scroll:
            break;
        }
    }

    /** Buttons first (at the last pointer position), then keys newest first, every modifier flag cleared. */
    std::vector<Message> releases() const
    {
        std::vector<Message> out;
        for (quint8 button = 0; button < 2; ++button) {
            if (!m_button[button]) continue;
            Message up;
            up.type = Message::Type::Button;
            up.down = false;
            up.button = button;
            up.keyCode = 1;
            up.x = m_x;
            up.y = m_y;
            out.push_back(up);
        }
        for (auto it = m_keys.rbegin(); it != m_keys.rend(); ++it) {
            Message up;
            up.type = Message::Type::Key;
            up.down = false;
            up.keyCode = *it;
            up.flags = 0;
            out.push_back(up);
        }
        return out;
    }

    bool empty() const { return m_keys.empty() && !m_button[0] && !m_button[1]; }
    void clear()
    {
        m_keys.clear();
        m_button[0] = m_button[1] = false;
    }

private:
    std::vector<quint16> m_keys;
    bool m_button[2] = {false, false};
    qint32 m_x = 0;
    qint32 m_y = 0;
};

/** Two independent signals about who owns the console: the system configuration store and the registry's IOConsoleUsers. */
struct ConsoleView {
    QString scName;
    uint scUid = 0;
    std::optional<ConsoleSessionEntry> session;
};

/**
 * True only while the login window is still on the console. Typing continues only then: at sign-in the root worker lives a short
 * time after the console moved to the user, and the password's last characters must never reach the user's desktop (A5 review M8).
 */
inline bool loginWindowStillOnConsole(const ConsoleView &view)
{
    const bool nobody = view.scName.isEmpty() || view.scName == QLatin1String("loginwindow");
    return nobody && view.scUid == 0 && view.session && view.session->onConsole && !view.session->loginDone;
}
```

In `ConsoleSessionUid.h` add `bool consoleSessionPresent();` and in `ConsoleSessionUid.cpp` `bool consoleSessionPresent() { return selectConsoleSession(readConsoleUsers()).has_value(); }`; replace the "Throwaway ... removed in plan B" comments in both files by one line: "The console session as the registry reports it (IOConsoleUsers). No window-server call."

- [ ] **Step 5: Run.** `SYNC`, `MAC_TEST 'MacLoginWindowInputTest'`; `HAL_BUILD` and the same test on Hal with `ctest --test-dir build -L unit -R MacLoginWindowInputTest`: pass. The probe still builds (it includes `LoginWindowProbeKeys.h`, which includes the new header); `LwprobeIohidPoster.cpp` still includes the old protocol file name: edit its include and its `LwprobeInput` uses with the same `sed` as in step 1 so the tree compiles (Task 5 rewrites the file).

- [ ] **Step 6: Commit.**

```bash
git add -A server/mac/LoginWindowInputProtocol.h server/mac/ConsoleSessionEntry.h server/mac/LoginWindowProbeKeys.h server/mac/ConsoleSessionUid.h server/mac/ConsoleSessionUid.cpp server/mac/LwprobeIohidPoster.cpp autotests/MacLoginWindowInputTest.cpp autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac login window: input protocol answers, held-input tracker, two-signal console check"
```

(`git add -A` with an explicit path list only stages those paths, including the renames.)

**Definition of Done:** [ ] red then green quoted for the five new tests; [ ] Hal and Mac totals from real runs; [ ] `git grep -n "useLoginWindowHelper" -- server autotests` empty; [ ] commit hash; [ ] no background task left.

---

### Task 5: The input helper and its poster (replaces the route's input path)

**Files:**
- Create: `server/mac/LoginWindowInputLoop.h` (the helper's loop as a template over a port, pure and testable), `autotests/MacLoginWindowInputLoopTest.cpp`
- Move (git mv): `server/mac/LwprobeIohidPoster.h` to `server/mac/LoginWindowInput.h`; `server/mac/LwprobeIohidPoster.cpp` to `server/mac/LoginWindowInput.cpp`
- Modify: `server/mac/CMakeLists.txt` (library `KRdpMacLoginWindowInput`), `server/mac/workermain.cpp` (the two `lwprobe` hooks and the include), `autotests/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`
- Delete: `server/LwprobeRoute.h`, `autotests/LwprobeRouteTest.cpp` (and their registrations)

**Interfaces:**
- Consumes: `LoginWindowInput::*` (Task 4), `ConsoleSessionUid.h` (`dropToConsoleUid`, `readConsoleUsers`, `consoleSessionPresent`).
- Produces (header `LoginWindowInput.h`, namespace `KRdp`): `std::unique_ptr<EventPoster> makeLoginWindowIohidPoster();` the poster for the login-window worker. `bool wantsLoginWindowInputHelper(int argc, char **argv);` argv is `<self> --login-window-input-helper <fd>`. `int runLoginWindowInputHelper(int argc, char **argv);` returns a `HelperExit` code.
- Produces (header `LoginWindowInputLoop.h`, namespace `KRdp::LoginWindowInput`):

```cpp
struct LoopResult { int exitCode; };
/** \a Port: quint32 post(const Message &, const char **what); \a log: void(const QString &). */
template <class Port, class Log>
int runHelperLoop(int fd, Port &port, Log &&log, const volatile sig_atomic_t &stop);
```

How it works. The parent (root worker) sends one 20-byte frame per event and waits up to `AckTimeoutMs` for `AckByte`. The helper (uid of the on-console session) posts through `IOHIDPostEvent`, answers `AckByte`, or `NackByte` followed by exit `ExitConsoleChanged` when the kernel says `0xe00002c1`. The parent then starts a fresh helper once and resends the one refused event. A helper that gives no answer in 400 ms is killed with SIGKILL and reaped; a helper that cannot be reaped within 2 s is remembered and reaped later. A fresh helper first posts the releases the parent remembers. The helper also remembers what it posted down and releases it on EOF or SIGTERM, which covers a worker that dies. The parent checks `loginWindowStillOnConsole` (at most every 100 ms) before every send and drops the event, logging once, when the login window has left the console.

- [ ] **Step 1: Write the failing loop test.** `autotests/MacLoginWindowInputLoopTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#include <vector>

#include "LoginWindowInputLoop.h"

using namespace KRdp::LoginWindowInput;

namespace
{
struct FakePort {
    std::vector<Message> posted;
    quint32 result = 0;
    int failAfter = -1; ///< the post number from which `result` is returned, -1 never
    quint32 post(const Message &message, const char **what)
    {
        *what = "key";
        if (failAfter >= 0 && int(posted.size()) >= failAfter) return result;
        posted.push_back(message);
        return 0;
    }
};

Message key(quint16 code, bool down)
{
    Message message;
    message.type = Message::Type::Key;
    message.down = down;
    message.keyCode = code;
    return message;
}

void sendFrame(int fd, const Message &message)
{
    const QByteArray frame = encode(message);
    QCOMPARE(::write(fd, frame.constData(), size_t(frame.size())), ssize_t(frame.size()));
}
}

class MacLoginWindowInputLoopTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void everyFrameIsPostedAndAnswered()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        sendFrame(pair[0], key(0, false));
        ::shutdown(pair[0], SHUT_WR);
        FakePort port;
        QStringList log;
        static volatile sig_atomic_t stop = 0;
        const int code = runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, stop);
        QCOMPARE(code, int(ExitParentGone));
        QCOMPARE(int(port.posted.size()), 2);
        quint8 answers[2] = {0, 0};
        QCOMPARE(::read(pair[0], answers, 2), ssize_t(2));
        QCOMPARE(answers[0], AckByte);
        QCOMPARE(answers[1], AckByte);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aRefusedPostIsAnsweredWithANackAndEndsTheHelperWithoutALostCharacterLater()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(4660, true));
        FakePort port;
        port.failAfter = 0;
        port.result = 0xe00002c1;
        QStringList log;
        static volatile sig_atomic_t stop = 0;
        const int code = runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, stop);
        QCOMPARE(code, int(ExitConsoleChanged));
        quint8 answer = 0;
        QCOMPARE(::read(pair[0], &answer, 1), ssize_t(1));
        QCOMPARE(answer, NackByte);
        for (const QString &line : log) {
            QVERIFY2(!line.contains(QStringLiteral("4660")), qPrintable(line)); // no key code in a log line
            QVERIFY2(!line.contains(QStringLiteral("1234")), qPrintable(line));
        }
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aHelperThatEndsReleasesWhatItPostedDown()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(56, true));   // a modifier
        sendFrame(pair[0], key(0, true));    // a letter
        ::shutdown(pair[0], SHUT_WR);        // the worker is gone
        FakePort port;
        QStringList log;
        static volatile sig_atomic_t stop = 0;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, stop), int(ExitParentGone));
        QCOMPARE(int(port.posted.size()), 4);
        QCOMPARE(port.posted[2].keyCode, quint16(0));   // newest first
        QVERIFY(!port.posted[2].down);
        QCOMPARE(port.posted[3].keyCode, quint16(56));
        QVERIFY(!port.posted[3].down);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aMalformedFrameEndsTheHelperAfterReleasing()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        const QByteArray junk(FrameSize, 'x');
        QCOMPARE(::write(pair[0], junk.constData(), size_t(junk.size())), ssize_t(junk.size()));
        FakePort port;
        QStringList log;
        static volatile sig_atomic_t stop = 0;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, stop), int(ExitUsage));
        QCOMPARE(int(port.posted.size()), 2); // the key down and its release
        QVERIFY(!port.posted.back().down);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aStopSignalEndsTheLoopAndReleases()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        FakePort port;
        QStringList log;
        static volatile sig_atomic_t stop = 0;
        stop = 1; // already asked to stop: the first frame is still read? no: the loop checks before it reads
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, stop), int(ExitParentGone));
        QVERIFY(port.posted.empty());
        ::close(pair[0]);
        ::close(pair[1]);
    }
};

QTEST_GUILESS_MAIN(MacLoginWindowInputLoopTest)
#include "MacLoginWindowInputLoopTest.moc"
```

Register `MacLoginWindowInputLoopTest` in the three places (link `Qt6::Test Qt6::Core Qt6::Gui`, include `server/mac`).

- [ ] **Step 2: Run, expect failure.** `HAL_BUILD` fails (`LoginWindowInputLoop.h` is missing).

- [ ] **Step 3: Implement the loop.** `server/mac/LoginWindowInputLoop.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include <unistd.h>

#include <cerrno>
#include <csignal>

#include "LoginWindowInputProtocol.h"

namespace KRdp::LoginWindowInput
{
inline constexpr quint32 NotPrivileged = 0xe00002c1; ///< kIOReturnNotPrivileged: the console uid is not ours (any more)

/** Reads exactly \a size bytes; false at the end of the stream, on an error, or when \a stop became set during an interrupted read. */
inline bool readFully(int fd, char *buffer, int size, const volatile sig_atomic_t &stop)
{
    int have = 0;
    while (have < size) {
        if (stop) return false;
        const ssize_t got = ::read(fd, buffer + have, size_t(size - have));
        if (got > 0) {
            have += int(got);
        } else if (got == 0 || errno != EINTR) {
            return false;
        }
    }
    return true;
}

template <class Port, class Log>
void releaseHeld(Port &port, HeldInput &held, Log &log)
{
    for (const Message &release : held.releases()) {
        const char *what = "";
        if (port.post(release, &what) != 0) log(QStringLiteral("a release was refused (%1)").arg(QLatin1String(what)));
    }
    held.clear();
}

/** The helper's whole life after it has the port: read a frame, post it, answer. Returns the helper's exit code. */
template <class Port, class Log>
int runHelperLoop(int fd, Port &port, Log &&log, const volatile sig_atomic_t &stop)
{
    HeldInput held;
    for (;;) {
        char buffer[FrameSize];
        if (!readFully(fd, buffer, FrameSize, stop)) {
            releaseHeld(port, held, log);
            return ExitParentGone;
        }
        const auto message = decode(QByteArray(buffer, FrameSize));
        if (!message) {
            log(QStringLiteral("a frame did not decode; leaving"));
            releaseHeld(port, held, log);
            return ExitUsage;
        }
        const char *what = "";
        const quint32 rc = port.post(*message, &what);
        if (rc == 0) {
            held.note(*message);
            const quint8 answer = AckByte;
            if (::write(fd, &answer, 1) != 1) return ExitParentGone;
            continue;
        }
        const quint8 answer = NackByte;
        [[maybe_unused]] const ssize_t written = ::write(fd, &answer, 1);
        log(QStringLiteral("IOHIDPostEvent (%1) returned 0x%2").arg(QLatin1String(what)).arg(rc, 8, 16, QLatin1Char('0')));
        if (rc == NotPrivileged) return ExitConsoleChanged;
    }
}
}
```

(Log lines hold the event kind and the return code only. The loop never formats a key code.)

- [ ] **Step 4: Run.** `HAL_BUILD`, `ctest --test-dir build -L unit -R MacLoginWindowInputLoopTest` (Hal environment): 5 pass.

- [ ] **Step 5: Move and rewrite the poster.**

```bash
git mv server/mac/LwprobeIohidPoster.h server/mac/LoginWindowInput.h
git mv server/mac/LwprobeIohidPoster.cpp server/mac/LoginWindowInput.cpp
git rm server/LwprobeRoute.h autotests/LwprobeRouteTest.cpp
```

Remove the `LwprobeRouteTest` blocks from `autotests/CMakeLists.txt` (lines about 509 to 513) and `autotests/MacTests.cmake`, and the name from `TestLabels.cmake`. `server/mac/LoginWindowInput.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "EventPoster.h"

namespace KRdp
{
/**
 * The poster of the login-window worker. Every event goes to a helper child of this binary (`--login-window-input-helper <fd>`)
 * that runs as the on-console session's user id and posts through IOHIDPostEvent: the kernel accepts nothing else at the login
 * window (R8-7). The helper is watched (400 ms answer time), replaced when it hangs or the console user id changes, and its
 * held keys are released. Nothing is posted once the login window has left the console. Logs carry event kinds and return codes only.
 */
std::unique_ptr<EventPoster> makeLoginWindowIohidPoster();

/** argv is `<self> --login-window-input-helper <fd>`. */
bool wantsLoginWindowInputHelper(int argc, char **argv);
/** The helper's whole life; returns its exit code (LoginWindowInput::HelperExit). Calls no window-server API. */
int runLoginWindowInputHelper(int argc, char **argv);
}
```

`server/mac/LoginWindowInput.cpp`, edits to the moved file (everything not named stays as it is: `selfPath`, `hex`, `exitText`, `HidConnection`, `point`, `lines`):

1. Includes: remove `"LwprobeRoute.h"`; add `<poll.h>`, `"LoginWindowInput.h"`, `"LoginWindowInputLoop.h"`, `<SystemConfiguration/SystemConfiguration.h>` stays. `using namespace LwprobeInput;` becomes `using namespace LoginWindowInput;`. Delete the constants `WaitForConsoleMs`, `SettleMs`, `NotPrivileged` (now in the loop header) and keep `HelperConsoleWaitMs = 10000`.
2. In `HidConnection::open` replace the literal `1 /* kIOHIDParamConnectType, as the probe */` by `kIOHIDParamConnectType` (from `<IOKit/hidsystem/IOHIDParameter.h>`, included by `IOHIDLib.h`); the connect call must still return `KERN_SUCCESS`, which the live check G2 proves. In `HidConnection::point` use `LoginWindowInput::clampToInt16` for both coordinates.
3. Replace the whole parent class with:

```cpp
class LoginWindowIohidPoster final : public EventPoster
{
public:
    LoginWindowIohidPoster() { m_clock.start(); }
    ~LoginWindowIohidPoster() override { stopHelper(); }

    void post(const PlannedEvent &event) override
    {
        reapAbandoned();
        if (const auto message = fromPlanned(event)) {
            if (!consoleAllows()) {
                if (m_logLimit.allow(m_clock.elapsed())) qWarning() << "Input (login window): the login window is no longer on the console; input is dropped";
            } else {
                deliver(*message);
            }
        } else if (m_logLimit.allow(m_clock.elapsed())) {
            qWarning().noquote() << "Input (login window): an event of kind" << int(event.kind) << "is not posted on this path";
        }
        if (event.pauseAfterMs != 0) QThread::msleep(event.pauseAfterMs);
    }

private:
    enum class Reply { Posted, Refused, Lost };

    /** The two-signal test of Task 4, read at most every ConsoleCheckMs. */
    bool consoleAllows()
    {
        if (m_consoleClock.isValid() && m_consoleClock.elapsed() < ConsoleCheckMs) return m_consoleOk;
        ConsoleView view;
        uid_t uid = 0;
        gid_t gid = 0;
        if (CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid)) {
            view.scName = QString::fromCFString(name);
            CFRelease(name);
        }
        view.scUid = uint(uid);
        view.session = selectConsoleSession(readConsoleUsers());
        m_consoleOk = loginWindowStillOnConsole(view);
        m_consoleClock.restart();
        return m_consoleOk;
    }

    void deliver(const Message &message)
    {
        const bool isDown = (message.type == Message::Type::Key || message.type == Message::Type::Button) && message.down;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!ensureHelper()) {
                if (isDown) m_held.note(message); // not sent: nothing to release, but a later up must still be sent
                return;
            }
            const Reply reply = sendAndWait(message);
            if (reply == Reply::Posted) {
                m_held.note(message);
                return;
            }
            if (isDown) m_held.note(message); // it may have been delivered: the next helper releases it first
            stopHelper();
            if (reply == Reply::Lost) return;     // hung or gone: the event is lost, the helper is replaced
            m_restartLimit = Throttle{RestartIntervalMs}; // refused: the console user id changed; one immediate fresh helper
        }
    }

    Reply sendAndWait(const Message &message)
    {
        const QByteArray frame = encode(message);
        const ssize_t written = ::send(m_fd, frame.constData(), size_t(frame.size()), 0);
        if (written != ssize_t(frame.size())) {
            logLimited(QStringLiteral("the write failed"));
            return Reply::Lost;
        }
        pollfd waiting{m_fd, POLLIN, 0};
        int ready = 0;
        do {
            ready = ::poll(&waiting, 1, AckTimeoutMs);
        } while (ready < 0 && errno == EINTR);
        if (ready <= 0) {
            logLimited(QStringLiteral("the helper gave no answer within %1 ms; it is replaced").arg(AckTimeoutMs));
            return Reply::Lost;
        }
        quint8 answer = 0;
        if (::read(m_fd, &answer, 1) != 1) return Reply::Lost;
        return answer == AckByte ? Reply::Posted : (answer == NackByte ? Reply::Refused : Reply::Lost);
    }

    /** True when a helper is running (started now if none is and the 5 s restart limit allows). */
    bool ensureHelper()
    {
        if (m_pid > 0) {
            int status = 0;
            const pid_t done = ::waitpid(m_pid, &status, WNOHANG);
            if (done == 0) return true;
            logLimited(QStringLiteral("the helper ended: %1").arg(done == m_pid ? exitText(status) : QStringLiteral("lost")));
            closeConnection();
            m_pid = 0;
        }
        if (!m_restartLimit.allow(m_clock.elapsed())) return false;
        if (!startHelper()) return false;
        // A helper that died or hung may have left keys down on the whole Mac: the new one releases them before anything else.
        const std::vector<Message> pending = m_held.releases();
        m_held.clear();
        for (const Message &release : pending) {
            if (sendAndWait(release) != Reply::Posted) {
                logLimited(QStringLiteral("a release was not posted"));
                break;
            }
        }
        return true;
    }

    bool startHelper()
    {
        int pair[2] = {-1, -1};
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
            logLimited(QStringLiteral("socketpair failed: %1").arg(QString::fromLocal8Bit(std::strerror(errno))));
            return false;
        }
        const QByteArray exe = selfPath().toLocal8Bit();
        const QByteArray fdText = QByteArray::number(pair[1]);
        char *args[] = {const_cast<char *>(exe.constData()), const_cast<char *>("--login-window-input-helper"), const_cast<char *>(fdText.constData()), nullptr};
        // Nothing but 0, 1, 2 and the helper's end of the pair crosses the exec: the broker socket stays the worker's alone.
        posix_spawnattr_t attributes;
        posix_spawn_file_actions_t actions;
        ::posix_spawnattr_init(&attributes);
        ::posix_spawn_file_actions_init(&actions);
        ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
        for (const int inherited : {0, 1, 2, pair[1]}) ::posix_spawn_file_actions_addinherit_np(&actions, inherited);
        pid_t pid = 0;
        const int spawned = exe.isEmpty() ? EINVAL : ::posix_spawn(&pid, exe.constData(), &actions, &attributes, args, *_NSGetEnviron());
        ::posix_spawn_file_actions_destroy(&actions);
        ::posix_spawnattr_destroy(&attributes);
        ::close(pair[1]);
        if (spawned != 0) {
            ::close(pair[0]);
            logLimited(QStringLiteral("cannot start the helper: %1").arg(QString::fromLocal8Bit(std::strerror(spawned))));
            return false;
        }
        ::fcntl(pair[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(pair[0], F_SETFL, ::fcntl(pair[0], F_GETFL) | O_NONBLOCK); // a full buffer fails the write, which replaces the helper
        m_fd = pair[0];
        m_pid = pid;
        qInfo().noquote() << "Input (login window): helper started, pid" << int(pid);
        return true;
    }

    void closeConnection()
    {
        if (m_fd >= 0) ::close(m_fd);
        m_fd = -1;
    }

    /** SIGTERM, a short wait, then SIGKILL and a bounded wait. A helper that cannot be reaped is remembered and reaped later (A5 M4). */
    void stopHelper()
    {
        closeConnection(); // the helper sees the end of the stream, releases and leaves
        if (m_pid <= 0) return;
        ::kill(m_pid, SIGTERM);
        int status = 0;
        for (int tries = 0; tries < 10 && ::waitpid(m_pid, &status, WNOHANG) == 0; ++tries) ::usleep(20 * 1000);
        if (::waitpid(m_pid, &status, WNOHANG) == 0) {
            ::kill(m_pid, SIGKILL);
            bool reaped = false;
            for (int tries = 0; tries < 100 && !reaped; ++tries) {
                reaped = ::waitpid(m_pid, &status, WNOHANG) != 0;
                if (!reaped) ::usleep(20 * 1000);
            }
            if (!reaped) {
                m_abandoned.push_back(m_pid);
                logLimited(QStringLiteral("a helper could not be reaped yet; it is tried again"));
            }
        }
        m_pid = 0;
    }

    void reapAbandoned()
    {
        for (auto it = m_abandoned.begin(); it != m_abandoned.end();) {
            int status = 0;
            if (::waitpid(*it, &status, WNOHANG) != 0) it = m_abandoned.erase(it);
            else ++it;
        }
    }

    void logLimited(const QString &text)
    {
        if (m_logLimit.allow(m_clock.elapsed())) qWarning().noquote() << "Input (login window):" << text;
    }

    pid_t m_pid = 0;
    int m_fd = -1;
    QElapsedTimer m_clock;
    QElapsedTimer m_consoleClock;
    bool m_consoleOk = false;
    Throttle m_restartLimit{RestartIntervalMs};
    Throttle m_logLimit{LogIntervalMs};
    HeldInput m_held;
    std::vector<pid_t> m_abandoned;
};
```

4. Replace the helper section (`readFully`, `helperLog`, `runLwprobeInputHelper`) and delete `lwprobePrepareWorker` and `lwprobeLoginWindowInputSelected`:

```cpp
volatile sig_atomic_t g_helperStop = 0;

struct HidPort {
    HidConnection &hid;
    quint32 post(const Message &message, const char **what) { return hid.post(message, what); }
};
}

std::unique_ptr<EventPoster> makeLoginWindowIohidPoster()
{
    return std::make_unique<LoginWindowIohidPoster>();
}

bool wantsLoginWindowInputHelper(int argc, char **argv)
{
    return argc == 3 && std::strcmp(argv[1], "--login-window-input-helper") == 0;
}

int runLoginWindowInputHelper(int argc, char **argv)
{
    if (argc != 3) return ExitUsage;
    char *end = nullptr;
    const long number = std::strtol(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || number < 3 || number > 1023) return ExitUsage;
    const int fd = int(number);
    ::signal(SIGPIPE, SIG_IGN);
    struct sigaction action{};
    action.sa_handler = [](int) { g_helperStop = 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0; // no SA_RESTART: a blocked read returns, the loop sees the flag
    ::sigaction(SIGTERM, &action, nullptr);
    const rlimit noCore{0, 0};
    ::setrlimit(RLIMIT_CORE, &noCore);
    const auto log = [](const QString &line) { std::fprintf(stderr, "login window input helper: %s\n", qPrintable(line)); };
    if (!waitForConsoleSession(HelperConsoleWaitMs)) {
        log(QStringLiteral("no session on the console"));
        return ExitNoConsoleSession;
    }
    if (const int dropped = dropToConsoleUid(log)) return dropped; // 5 or 6, as HelperExit
    HidConnection hid;
    if (!hid.open()) {
        log(QStringLiteral("cannot open IOHIDSystem"));
        return ExitOpenFailed;
    }
    log(QStringLiteral("ready as uid %1").arg(::getuid()));
    HidPort port{hid};
    return runHelperLoop(fd, port, log, g_helperStop);
}
}
```

(The `dropToConsoleUid` log lines name uid, gid and stages, never a password or a key.)

5. `server/mac/workermain.cpp`: delete `#include "LwprobeIohidPoster.h"` and the two hook blocks (`if (KRdp::wantsLwprobeInputHelper(...)` plus `KRdp::lwprobePrepareWorker();`); add `#include "LoginWindowInput.h"` and, in the same place near the top of `main`, `if (KRdp::wantsLoginWindowInputHelper(argc, argv)) return KRdp::runLoginWindowInputHelper(argc, argv);`. The `makeInput` branch `lwprobeLoginWindowInputSelected` is replaced in Task 6 (this task leaves `makeInput` choosing only `CGEventPoster`; delete the `if (KRdp::lwprobeLoginWindowInputSelected()) { ... }` block now).

6. `server/mac/CMakeLists.txt`: replace the `KRdpMacLwprobe` library with

```cmake
krdp_server_library(KRdpMacLoginWindowInput ConsoleSessionUid.cpp LoginWindowInput.cpp)
target_link_libraries(KRdpMacLoginWindowInput PUBLIC KRdpMacWorker Qt6::Core "-framework IOKit" "-framework CoreFoundation" "-framework SystemConfiguration")
```

and use `KRdpMacLoginWindowInput` in the `farside-worker` link line.

- [ ] **Step 6: Build and run.** `SYNC`, `MAC_ALL`: everything passes (the worker links, `MacLoginWindowInputTest` and the loop test run on the Mac too; `MacLoginWindowInputLoopTest` needs the Mac registration from step 1). `HAL_BUILD`, `HAL_UNIT`, `HAL_LOOPBACK`.

- [ ] **Step 7: Log review (Review Focus 5).** Run `git grep -n "qInfo\|qWarning\|qDebug\|log(" server/mac/LoginWindowInput.cpp server/mac/LoginWindowInputLoop.h` and read every hit: none formats `keyCode`, `text`, `message.x` or a `Message`. Quote the hits in the report.

- [ ] **Step 8: Commit.**

```bash
git add -A server/mac/LoginWindowInput.h server/mac/LoginWindowInput.cpp server/mac/LoginWindowInputLoop.h server/mac/CMakeLists.txt server/mac/workermain.cpp server/LwprobeRoute.h autotests/LwprobeRouteTest.cpp autotests/MacLoginWindowInputLoopTest.cpp autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac login window: input helper with watchdog, held-input release and reaping (replaces the route's input path)"
```

**Live check (not an agent step; Task 13 G10):** `sudo kill -STOP <helper pid>` while typing; `kill -9` of the worker with a key held. Unproven until then: the real `IOHIDPostEvent` of Return, modifiers, mouse buttons and scroll (P10 shows one supervised run), a click's `eventNum`, and the helper at the lock screen (not used, decision B2).

**Definition of Done:** [ ] loop tests red then green (5 of 5) on Hal and the Mac; [ ] the worker builds and links on the Mac; [ ] `git grep -n "Lwprobe\|lwprobe" -- server src autotests CMakeLists.txt` shows only `LoginWindowProbe*` and `MacLwProbeScriptTest` related hits (Task 11 removes them); [ ] log review quoted; [ ] Hal and Mac totals from real runs; [ ] commit hash; [ ] no background task left.

---

### Task 6: The login-window worker mode (`--seat login-window`)

**Files:**
- Create: `server/mac/NullSessionMarker.h`
- Modify: `server/mac/InputSourceChoice.h`, `server/mac/MacInputEnvironment.h`, `server/mac/MacInputEnvironment.mm`, `server/mac/MacWorker.h`, `server/mac/MacWorker.cpp`, `server/mac/workermain.cpp`
- Modify (tests): `autotests/MacInputSourceChoiceTest.cpp`, `autotests/MacInputEnvironmentTest.cpp`, `autotests/MacWorkerTest.cpp`, `autotests/MacSessionGuardTest.cpp` (one row), `autotests/MacTests.cmake` only if a new test file is added (none is)

**Interfaces:**
- Consumes: `LoginWindowSeat::sessionId()` (Task 1), `makeLoginWindowIohidPoster()` and `consoleSessionPresent()` (Tasks 4, 5).
- Produces: in `InputSourceChoice.h`: `enum class SeatMode { User, LoginWindow }`, `std::optional<SeatMode> parseSeat(const QString &)` (`"user"`, `"login-window"`), `bool lockAllowed(SeatMode, bool lockOnDisconnect)` (true only for `User` with lock on). `makeMacInputEnvironment(bool passwordEntry = false)`: with `true` the context reports `locked = true` (so the non-US layout refusal and the no-Unicode-text rule apply as on the lock screen). `MacWorker::setLoginWindow(bool)`: the Hello carries `LoginWindowSeat::sessionId()` and uid 0. `class NullSessionMarker : public SessionMarker` (reads nothing, writes nothing).

Behaviour the worker gets: it waits until the registry shows a session on the console, then 3 s (R3a: no window-server call before that); it uses the login-window poster; its guard wakes and holds the display but never locks and never touches a marker file; its log is `/var/log/farside/worker-loginwindow.log` (set by the plist, Task 10).

- [ ] **Step 1: Write the failing tests.**

`autotests/MacInputSourceChoiceTest.cpp`, add:

```cpp
    void theSeatIsUserOrLoginWindow()
    {
        QCOMPARE(parseSeat(QStringLiteral("user")), std::optional<SeatMode>(SeatMode::User));
        QCOMPARE(parseSeat(QStringLiteral("login-window")), std::optional<SeatMode>(SeatMode::LoginWindow));
        QVERIFY(!parseSeat(QStringLiteral("loginwindow")));
        QVERIFY(!parseSeat(QString()));
    }

    void nothingIsLockedAtTheLoginWindow()
    {
        QVERIFY(lockAllowed(SeatMode::User, true));
        QVERIFY(!lockAllowed(SeatMode::User, false));
        QVERIFY(!lockAllowed(SeatMode::LoginWindow, true)); // whatever --lock-on-disconnect says
        QVERIFY(!lockAllowed(SeatMode::LoginWindow, false));
    }
```

`autotests/MacInputEnvironmentTest.cpp`, add (it links `KRdpMacInput`, which has the real environment):

```cpp
    void passwordEntryReportsLockedWhatEverTheSession()
    {
        const auto environment = makeMacInputEnvironment(true);
        QVERIFY(environment->context().locked);
    }
```

`autotests/MacWorkerTest.cpp`: extend `Rig` with `quint32 uid = 501` as a fifth constructor parameter (`worker->start(pair.client, uid)`), and add:

```cpp
    void theLoginWindowWorkerGreetsAsTheLoginWindow()
    {
        Rig rig({}, {}, {}, [](MacWorker &worker) { worker.setLoginWindow(true); }, 0);
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        const auto hello = Wire::hello(rig.records.first());
        QVERIFY(hello);
        QCOMPARE(hello->sessionId, QStringLiteral("console-loginwindow"));
        QCOMPARE(hello->uid, 0u);
    }
```

`autotests/MacSessionGuardTest.cpp`: add one slot proving the login-window configuration never locks: construct the guard with `lockOnDisconnect = false` and a `NullSessionMarker` (use the file's existing fakes `Rig`-style helpers: copy the construction used by the existing "lock switched off" slot, it already exists for `lockOnDisconnect=false`), call `setViewerPolicy(true, true)` then `setViewerPolicy(false, false)` and `QTest::qWait(1200)`; assert the fake screen session saw no lock request and the fake display power saw `holdAwake` then `releaseAwake`. If the file already has this exact slot, add only the `NullSessionMarker` variant (`QVERIFY(marker.read() == std::nullopt)` after `setViewerPolicy(true, true)`).

- [ ] **Step 2: Run, expect failure** (`SYNC`, `MAC_TEST 'MacInputSourceChoiceTest|MacInputEnvironmentTest|MacWorkerTest|MacSessionGuardTest'`): compile errors for the new names.

- [ ] **Step 3: Implement.**

`InputSourceChoice.h` (inside namespace `KRdp`):

```cpp
/** Which console a worker serves: the signed-in user's desktop or the login window (the root LoginWindow agent). */
enum class SeatMode { User, LoginWindow };

inline std::optional<SeatMode> parseSeat(const QString &value)
{
    if (value == QLatin1String("user")) return SeatMode::User;
    if (value == QLatin1String("login-window")) return SeatMode::LoginWindow;
    return std::nullopt;
}

/** The lock half of the guard: never at the login window, where a disconnect must not send Ctrl-Cmd-Q into a password field. */
inline bool lockAllowed(SeatMode seat, bool lockOnDisconnect)
{
    return seat == SeatMode::User && lockOnDisconnect;
}
```

`server/mac/NullSessionMarker.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "SessionMarker.h"

namespace KRdp
{
/** The login-window worker keeps no marker and reads none: it has no home folder and never recovers a crashed session. */
class NullSessionMarker final : public SessionMarker
{
public:
    std::optional<QByteArray> read() const override { return std::nullopt; }
    bool write(const QByteArray &) override { return true; }
    void clear() override {}
};
}
```

`MacInputEnvironment.h`: `std::shared_ptr<const InputEnvironment> makeMacInputEnvironment(bool passwordEntry = false);` In the `.mm` give the class a `bool m_passwordEntry` constructor member; in `context()` after computing `result.locked`: `if (m_passwordEntry) result.locked = true;`; the factory passes it through.

`MacWorker.h`: `void setLoginWindow(bool loginWindow) { m_loginWindow = loginWindow; }` and member `bool m_loginWindow = false;`. `MacWorker.cpp` in `start()`: 

```cpp
    const QString sessionId = m_loginWindow ? LoginWindowSeat::sessionId() : MacConsoleSeat::sessionId(uid);
    m_outbox.hello({sessionId, uid, MacWorkerGate::helloToken()});
```

(`#include "LoginWindowSeat.h"`.)

`workermain.cpp`: add the option and wiring:

```cpp
    const QCommandLineOption seatOption(QStringLiteral("seat"), QStringLiteral("Which console this worker serves: user or login-window."),
                                        QStringLiteral("name"), QStringLiteral("user"));
    parser.addOption(seatOption);
    ...
    const auto seat = KRdp::parseSeat(parser.value(seatOption));
    if (!seat) {
        qCritical().noquote() << "Unknown --seat" << parser.value(seatOption) << "(user or login-window)";
        return 2;
    }
    const bool loginWindow = *seat == KRdp::SeatMode::LoginWindow;
    if (loginWindow && ::geteuid() != 0) {
        qCritical("--seat login-window needs a root worker (the LoginWindow LaunchAgent)");
        return 2;
    }
```

`makeInput` captures `loginWindow`:

```cpp
    const auto makeInput = [realInput, loginWindow]() -> std::unique_ptr<KRdp::InputSink> {
        if (!realInput) return std::make_unique<LoggingInput>();
        if (loginWindow) {
            qInfo() << "Input: events are posted to the login window through IOHIDPostEvent from a helper";
            return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeLoginWindowIohidPoster(), KRdp::makeMacInputEnvironment(true));
        }
        qInfo() << "Input: events are posted to this Mac through CGEvent";
        return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeCGEventPoster(), KRdp::makeMacInputEnvironment());
    };
```

The guard block in `attempt` becomes:

```cpp
        worker->setLoginWindow(loginWindow);
        if (KRdp::guardsRealScreen(sourceName)) { // only the worker with the real screen wakes or locks this Mac
            KRdp::SessionGuard::Options options;
            options.lockOnDisconnect = KRdp::lockAllowed(*seat, *lockOnDisconnect);
            std::unique_ptr<KRdp::SessionMarker> marker;
            if (loginWindow) marker = std::make_unique<KRdp::NullSessionMarker>();
            else marker = std::make_unique<KRdp::FileSessionMarker>(QDir::homePath() + QStringLiteral("/Library/Application Support/Farside/session-open"));
            worker->setSessionGuard(std::make_shared<KRdp::SessionGuard>(KRdp::makeMacDisplayPower(), KRdp::makeMacScreenSession(), std::move(marker), options));
            qInfo().noquote() << "Wake and lock: lock on disconnect is" << (options.lockOnDisconnect ? "on" : "off") << (loginWindow ? "(login window: never)" : "");
        }
```

Wait for the console before the first connect attempt (spec 4.1, R1, R3a). Inside `attempt`, at the top:

```cpp
        if (loginWindow && !consoleReady) {
            if (!KRdp::consoleSessionPresent()) {
                if (!waitingLogged) qInfo() << "Waiting for the login window to be on the console";
                waitingLogged = true;
                return;
            }
            if (!settle.isValid()) settle.start();
            if (settle.elapsed() < LoginWindowSettleMs) return; // no window-server call right as the login window appears (R3a)
            consoleReady = true;
            qInfo() << "The login window is on the console";
        }
```

with, before `attempt`: `bool consoleReady = false; bool waitingLogged = false; QElapsedTimer settle; constexpr qint64 LoginWindowSettleMs = 3000;` (`#include <QElapsedTimer>`, `#include "ConsoleSessionUid.h"`, `#include "NullSessionMarker.h"`). The Aqua worker (`--seat user`) never enters that block.

- [ ] **Step 3b: Apple call order check.** Read `workermain.cpp` top to bottom once: nothing before `attempt` touches the window server in login-window mode (`EncoderSupport::probe()` runs at start; it uses VideoToolbox, which R5 proved at the login window, but run it after the wait: move `const KRdp::EncoderSupport::Probe &probe = KRdp::EncoderSupport::probe();` into the `attempt` lambda's first successful pass if the file's structure allows; if it cannot move without larger edits, leave it and record that R5 covers it).

- [ ] **Step 4: Run.** `SYNC`, `MAC_ALL` all pass; `HAL_BUILD`, `HAL_UNIT`, `HAL_LOOPBACK`.

- [ ] **Step 5: Commit.**

```bash
git add server/mac/NullSessionMarker.h server/mac/InputSourceChoice.h server/mac/MacInputEnvironment.h server/mac/MacInputEnvironment.mm server/mac/MacWorker.h server/mac/MacWorker.cpp server/mac/workermain.cpp autotests/MacInputSourceChoiceTest.cpp autotests/MacInputEnvironmentTest.cpp autotests/MacWorkerTest.cpp autotests/MacSessionGuardTest.cpp
git commit -m "mac login window: the login-window worker mode (--seat login-window)"
```

**Definition of Done:** [ ] red then green quoted for the five new checks; [ ] the user worker's startup path is textually unchanged for `--seat user` (diff reviewed); [ ] `lockAllowed(LoginWindow, true)` is false (test); [ ] Mac `MAC_ALL` and Hal totals from real runs; [ ] commit hash; [ ] no background task left.

---

### Task 7: Capture at the login window: the early 960x540 size

**Files:**
- Modify: `server/mac/MacWorker.h`, `server/mac/MacWorker.cpp` (`capture`, constructor), `server/mac/workermain.cpp`
- Modify (tests): `autotests/MacWorkerTest.cpp`

**Interfaces:**
- Consumes: `MacWorker::setLoginWindow` (Task 6), `FrameSource::resend()`.
- Produces: `void MacWorker::setFirstPictureSettleMs(int milliseconds)`. With a value above 0 the worker encodes and sends nothing until the capture size has been the same for that long; then it asks the source for a picture again. The login-window worker uses 1500 ms. The user worker uses 0 (unchanged behaviour).

Why: R8-2 saw 960x540 for about 2 s and then 1920x1080. A client must never be told the desktop is 960x540 and then 1920x1080 a moment later. The stand-in display with no monitor (R8-3, R8-4) is captured the same way, so nothing else is needed for it (decision 9.6).

- [ ] **Step 1: Write the failing tests** in `autotests/MacWorkerTest.cpp`. First generalise `ControlledSource::deliver` to take a size (existing calls keep 640x480):

```cpp
    void deliver(int width = 640, int height = 480)
    {
        const void *keys[] = {kCVPixelBufferIOSurfacePropertiesKey};
        CFDictionaryRef empty = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const void *values[] = {empty};
        CFDictionaryRef attributes = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CVPixelBufferRef buffer = nullptr;
        CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attributes, &buffer);
        CFRelease(attributes);
        CFRelease(empty);
        frame(buffer, Geometry{QSize(width, height), QRect(0, 0, width, height), QStringLiteral("Display")});
        CVPixelBufferRelease(buffer);
    }
```

(Keep the original geometry for width 640 only if an existing test depends on the `QRect(100, 50, 320, 240)` points: if one does, give `deliver` a third parameter `QRect points = QRect(100, 50, 320, 240)` and have the new tests pass `QRect(0, 0, width, height)`.) Add:

```cpp
    // R8-2: the first sample of a fresh login window is 960x540 for about 2 s. No client ever hears of it.
    void theLoginWindowWorkerSendsNothingUntilTheSizeHasSettled()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        Rig rig({}, std::move(source), {}, [](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setFirstPictureSettleMs(300);
        }, 0);
        QTRY_COMPARE(controlled->starts, 1);
        controlled->deliver(960, 540);
        QTest::qWait(100);
        controlled->deliver(1920, 1080);        // the size changed before the settle time was over: the wait starts again
        QTest::qWait(200);
        QVERIFY(!rig.lastFrame());              // 300 ms have not passed since the change
        QTRY_COMPARE_WITH_TIMEOUT(controlled->resends, 1, 1000); // settled: the worker asks the source for a picture
        controlled->deliver(1920, 1080);
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(rig.lastFrame()->size, QSize(1920, 1080));
        for (const auto &record : rig.records) {
            if (const auto outputs = Wire::outputs(record)) {
                QCOMPARE(outputs->monitors.first().geometry.size(), QSize(1920, 1080)); // 960x540 was never described
            }
        }
    }

    // A size change after the first picture still reopens the encoder and describes the new size before its first picture.
    void aSizeChangeAfterTheFirstPictureReopensTheEncoder()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        auto encoder = std::make_unique<FakeEncoder>();
        auto *fake = encoder.get();
        Rig rig(std::move(encoder), std::move(source));
        QTRY_COMPARE(controlled->starts, 1);
        controlled->deliver(960, 540);
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(rig.lastFrame()->size, QSize(960, 540));
        controlled->deliver(1920, 1080);
        QTRY_COMPARE(fake->opens, 2);
        QTRY_COMPARE(rig.lastFrame()->size, QSize(1920, 1080));
        QVERIFY(rig.lastFrame()->isKeyFrame);
        bool described = false;
        for (const auto &record : rig.records) {
            if (const auto outputs = Wire::outputs(record); outputs && outputs->monitors.first().geometry.size() == QSize(1920, 1080)) described = true;
        }
        QVERIFY(described);
    }
```

(The Rig's fifth parameter `uid` is from Task 6. If `ControlledSource::start` is called more than once by the worker, `starts` is above 1: use `QTRY_VERIFY(controlled->starts >= 1)`.)

- [ ] **Step 2: Run, expect failure.** `SYNC`, `MAC_TEST MacWorkerTest`: compile error (`setFirstPictureSettleMs`).

- [ ] **Step 3: Implement.** `MacWorker.h`: `void setFirstPictureSettleMs(int milliseconds) { m_firstPictureSettleMs = milliseconds; }` and members `int m_firstPictureSettleMs = 0; bool m_pictureSettled = false; FrameSource::Geometry m_settleGeometry; QTimer m_settleTimer;`. Constructor (`MacWorker.cpp`, next to the other timers):

```cpp
    m_settleTimer.setSingleShot(true);
    connect(&m_settleTimer, &QTimer::timeout, this, [this] {
        m_pictureSettled = true;
        qInfo() << "Screen capture: the size held for" << m_firstPictureSettleMs << "ms; sending pictures";
        requestPicture(); // the screen may be still: ask the source for a picture now
    });
```

`capture()` right after the `m_finished` check:

```cpp
    if (m_firstPictureSettleMs > 0 && !m_pictureSettled) {
        if (geometry != m_settleGeometry) {
            m_settleGeometry = geometry;
            m_settleTimer.start(m_firstPictureSettleMs);
        }
        return; // nothing is encoded or sent while the size may still change
    }
```

(`m_settleGeometry` starts empty, so the first frame always starts the timer.) Also stop the timer in `finish()`. `workermain.cpp`: `worker->setFirstPictureSettleMs(loginWindow ? 1500 : 0);` next to `setLoginWindow`.

- [ ] **Step 4: Run.** `SYNC`, `MAC_ALL`; `HAL_BUILD`, `HAL_UNIT`, `HAL_LOOPBACK` (the Mac worker tests are Mac-only, Hal just must still build).

- [ ] **Step 5: Find out how the broker treats a size change in a running stream (evidence, no code unless needed).** Run `grep -n "size" server/ConsoleWorkerSession.cpp server/WorkerCodecBridge.cpp | head -40` and read the hits. Write three lines into `gate-d-results.md` under "Open for G2": whether a frame of a new size resets the client's desktop or not. If it does not, the plan still holds (the first-picture settle hides the known transient); a mid-stream size change on a Mac is a pre-existing behaviour, listed for Steve, not fixed here.

- [ ] **Step 6: Commit.**

```bash
git add server/mac/MacWorker.h server/mac/MacWorker.cpp server/mac/workermain.cpp autotests/MacWorkerTest.cpp
git commit -m "mac login window: send no picture until the capture size has settled"
```

**Definition of Done:** [ ] red then green quoted for both slots; [ ] the user worker passes 0 and its old tests are unchanged; [ ] the evidence note from step 5; [ ] Mac and Hal totals from real runs; [ ] commit hash; [ ] no background task left.

---

### Task 8: Worker retry after a refusal (L5) and a second signed-in user (L3)

**Files:**
- Modify: `server/mac/InputSourceChoice.h`, `server/mac/MacWorker.h`, `server/mac/MacWorker.cpp` (`readBroker`), `server/mac/workermain.cpp`
- Modify (tests): `autotests/MacInputSourceChoiceTest.cpp`, `autotests/MacWorkerTest.cpp`

**Interfaces:**
- Produces: `bool MacWorker::brokerSpoke() const`. In `InputSourceChoice.h`: `bool retryAfterFinish(int exitCode, bool brokerSpoke)` (true when the code is not 0 and the broker never sent a record) and `bool anotherUserOwnsTheConsole(const QString &consoleName, uint consoleUid, uint myUid)` (true only when the console shows a named user other than this worker's user).

Why. L5: a worker that connects before the broker expects it is closed at once; today it ends and waits out launchd's 10 s throttle, which is the freeze at every sign-in (gate C). Now it stays alive and tries again every second. L3: when a second user signs in, the first user's worker keeps retrying quietly, logs once, and never connects, so it cannot wake or lock anything. A worker that never connects never creates a guard, so the crash-recovery lock cannot fire on another user's screen.

- [ ] **Step 1: Write the failing tests.** `autotests/MacInputSourceChoiceTest.cpp`:

```cpp
    void aWorkerRetriesOnlyWhenTheBrokerNeverSpoke()
    {
        QVERIFY(retryAfterFinish(1, false));   // closed before any record: the broker did not expect it yet
        QVERIFY(!retryAfterFinish(1, true));   // it ran and then failed: launchd restarts it
        QVERIFY(!retryAfterFinish(0, false));  // a clean stop
        QVERIFY(!retryAfterFinish(0, true));
    }

    void anotherUserOwningTheConsoleIsDetectedOnlyForANamedOtherUser_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("expected");
        QTest::newRow("me") << "westers" << 501u << false;
        QTest::newRow("someone else") << "anna" << 502u << true;
        QTest::newRow("login window") << "loginwindow" << 0u << false;
        QTest::newRow("nobody") << "" << 0u << false;
        QTest::newRow("root named") << "root" << 0u << false;
    }
    void anotherUserOwningTheConsoleIsDetectedOnlyForANamedOtherUser()
    {
        QFETCH(QString, name);
        QFETCH(uint, uid);
        QFETCH(bool, expected);
        QCOMPARE(anotherUserOwnsTheConsole(name, uid, 501), expected);
    }
```

`autotests/MacWorkerTest.cpp`:

```cpp
    void aBrokerThatClosesBeforeSayingAnythingIsReported()
    {
        bool spoke = true;
        int code = -1;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            QObject::connect(&worker, &MacWorker::finished, &worker, [&](int exitCode) {
                code = exitCode;
                spoke = worker.brokerSpoke();
            });
        });
        rig.broker.disconnectFromServer();
        QTRY_COMPARE(code, 1);
        QVERIFY(!spoke);
    }

    void aBrokerThatSpokeIsRemembered()
    {
        Rig rig;
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        QVERIFY(!rig.worker->brokerSpoke());
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        rig.broker.flush();
        QTRY_VERIFY(rig.worker->brokerSpoke());
    }
```

- [ ] **Step 2: Run, expect failure** (`SYNC`, `MAC_TEST 'MacInputSourceChoiceTest|MacWorkerTest'`: compile errors).

- [ ] **Step 3: Implement.** `InputSourceChoice.h`:

```cpp
/** The worker ended with \a exitCode: the broker closed on it before sending a single record, so it was not expected yet. Try again in a second. */
inline bool retryAfterFinish(int exitCode, bool brokerSpoke)
{
    return exitCode != 0 && !brokerSpoke;
}

/** The console shows a named user that is not this worker's user (fast user switching, L3). The login window and nobody are not "another user". */
inline bool anotherUserOwnsTheConsole(const QString &consoleName, uint consoleUid, uint myUid)
{
    if (consoleName.isEmpty() || consoleName == QLatin1String("loginwindow") || consoleUid == 0) return false;
    return consoleUid != myUid;
}
```

`MacWorker.h`: `bool brokerSpoke() const { return m_brokerSpoke; }` and `bool m_brokerSpoke = false;`. In `MacWorker::readBroker()` (the slot connected to `readyRead`): set `m_brokerSpoke = true;` as soon as `m_socket.bytesAvailable() > 0` is seen, before any parsing (read the function once; put the line at its top, after the `m_finished` guard).

`workermain.cpp`:

1. The `finished` connection:

```cpp
        QObject::connect(worker.get(), &KRdp::MacWorker::finished, &application, [&](int code) {
            if (KRdp::retryAfterFinish(code, worker->brokerSpoke())) {
                // L5: the broker closed on us before it said anything: it did not expect a worker yet (a sign-in race, or another user's console).
                // Stay alive and try again every second instead of waiting out launchd's 10 s throttle.
                if (!refusalLogged) qInfo() << "The broker did not accept this worker yet; trying again every second";
                refusalLogged = true;
                QTimer::singleShot(0, &application, [&] {
                    worker.reset();
                    retry.start();
                });
                return;
            }
            // A pause before launchd restarts us, so a refusing broker is not hammered.
            QTimer::singleShot(1000, &application, [code] { QCoreApplication::exit(code); });
        });
```

with `bool refusalLogged = false;` declared before `attempt` and reset to `false` when a worker's broker spoke (inside the lambda before the `if`: `if (worker->brokerSpoke()) refusalLogged = false;`).

2. L3, at the top of `attempt` (after the login-window block of Task 6, only for `--seat user`):

```cpp
        if (!loginWindow) {
            uid_t consoleUid = 0;
            gid_t consoleGid = 0;
            QString consoleName;
            if (CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &consoleUid, &consoleGid)) {
                consoleName = QString::fromCFString(name);
                CFRelease(name);
            }
            if (KRdp::anotherUserOwnsTheConsole(consoleName, uint(consoleUid), uint(::getuid()))) {
                if (!otherUserLogged) qInfo() << "Another user owns the console; this worker waits quietly (fast user switching is not supported)";
                otherUserLogged = true;
                return;
            }
            otherUserLogged = false;
        }
```

(`#include <SystemConfiguration/SystemConfiguration.h>`, `<CoreFoundation/CoreFoundation.h>`; the file is compiled as C++, `QString::fromCFString` is available from Qt's macOS support, as in `MacConsoleSeat.cpp`. If `workermain.cpp` cannot include these headers as plain C++, put the lookup into a tiny `consoleUserNow()` function in `ConsoleSessionUid.cpp` returning `{QString name; uint uid;}` and call that.)

- [ ] **Step 4: Run.** `SYNC`, `MAC_ALL`; `HAL_BUILD`, `HAL_UNIT`.

- [ ] **Step 5: Commit.**

```bash
git add server/mac/InputSourceChoice.h server/mac/MacWorker.h server/mac/MacWorker.cpp server/mac/workermain.cpp server/mac/ConsoleSessionUid.h server/mac/ConsoleSessionUid.cpp autotests/MacInputSourceChoiceTest.cpp autotests/MacWorkerTest.cpp
git commit -m "mac login window: a refused worker retries every second (L5); a second user's console is left alone (L3)"
```

(Add only the files you really changed.)

**Definition of Done:** [ ] red then green quoted; [ ] the worker ends with launchd's restart exactly as before when the broker did speak (test `retryAfterFinish(1, true)` false); [ ] Mac and Hal totals from real runs; [ ] commit hash; [ ] no background task left. Live checks: Task 13 G2 (the 10 s freeze is gone) and G11 (second user).

---

### Task 9: Connected versus watching (L6, wire 25), starting with a live confirmation

L6 says a minimised client may count as a disconnect and lock the Mac. No probe covered it. This task first reproduces it on the build that is installed now. If it does not reproduce, the task ends at step 3 and wire 24 stays.

**Files (only if confirmed):**
- Modify: `server/ConsoleWorkerWire.h` (`DisplayPolicy`, `frame`, `displayPolicy`, `ProtocolVersion`), `server/DisplayWakePolicy.h` (`displayPolicyFor`), `server/mac/SessionGuard.h`, `server/mac/SessionGuard.cpp`, `server/mac/MacWorker.cpp` (`applyDisplayPolicy`)
- Modify (tests): `autotests/DisplayWakePolicyTest.cpp`, `autotests/ConsoleWorkerWireTest.cpp` (the three `ProtocolVersion` assertions and a round trip), `autotests/MacSessionGuardTest.cpp`, `autotests/ConsoleWorkerEndpointTest.cpp` only if a version literal appears there (check with `git grep -n "quint16(24)" autotests`)

**Interfaces (if confirmed):**
- Produces: `ConsoleWorkerWire::DisplayPolicy::connected` (bool, last member, default false; the wire carries `connected || active`). `ProtocolVersion = 25`. `SessionGuard::setViewerPolicy(bool active, bool wakeEnabled, bool connected)`; the old two-argument form stays and means `connected = active`. Semantics: the lock timer and the session marker follow `connected`; the wake hold follows `active`. The Linux worker ignores the field.

- [ ] **Step 1: Evidence (Steve and the coordinator, current installed build).** Steve connects the Hal client to the Mac console (port 3391, Mac signed in and unlocked), waits 10 s, minimises the client window, waits 60 s, restores it. The coordinator reads `~/Library/Logs/Farside/worker.log` over ssh (`ssh -o BatchMode=yes westers@192.168.48.20 'tail -n 60 ~/Library/Logs/Farside/worker.log'`) and copies the lines between the minimise and the restore into `gate-d-results.md` under L6. Steve says whether the Mac was locked when he restored.
- [ ] **Step 2: [Jev]** Question over the quoted lines: "Does a line `Lock: the Mac is locked` or `Lock: the Mac is already locked` appear within 10 s after a line `Display policy: viewer off`: yes or no". Also ask Steve's observation as a second source. Both yes means confirmed.
- [ ] **Step 3: Decide.** Not confirmed: write "L6 closed: not reproduced on <build sha>, no change, wire stays 24" into `gate-d-results.md`, commit nothing, and skip steps 4 to 11. Confirmed: go on.
- [ ] **Step 4: Write the failing tests** (confirmed case). `autotests/DisplayWakePolicyTest.cpp`:

```cpp
    void connectedFollowsAdmissionAndActiveFollowsStreaming()
    {
        QVector<DisplayViewer> viewers;
        QVERIFY(!displayPolicyFor(viewers).connected);
        viewers.append({true, false, true});   // admitted, not streaming (a minimised client)
        auto policy = displayPolicyFor(viewers);
        QVERIFY(policy.connected);
        QVERIFY(!policy.active);
        QVERIFY(!policy.wakeEnabled);
        viewers.append({true, true, true});
        policy = displayPolicyFor(viewers);
        QVERIFY(policy.connected && policy.active && policy.wakeEnabled);
        QVERIFY(!displayPolicyFor({{false, true, true}}).connected); // not admitted: not a viewer
    }
```

`autotests/ConsoleWorkerWireTest.cpp`: change the three `QCOMPARE(ProtocolVersion, quint16(24))` to `25` and add:

```cpp
void ConsoleWorkerWireTest::displayPolicyCarriesConnected()
{
    Deframer deframer;
    DisplayPolicy sent;
    sent.revision = 7;
    sent.active = false;
    sent.wakeEnabled = false;
    sent.connected = true;
    deframer.feed(frame(sent));
    const auto record = deframer.next();
    QVERIFY(record);
    const auto received = displayPolicy(*record);
    QVERIFY(received);
    QVERIFY(received->connected);
    QVERIFY(!received->active);
    // an active viewer is always connected, even if the sender forgot to say so
    DisplayPolicy active;
    active.revision = 8;
    active.active = true;
    active.wakeEnabled = true;
    deframer.feed(frame(active));
    QVERIFY(displayPolicy(*deframer.next())->connected);
    // a record of the old length (10 bytes) is refused
    Record old = *record;
    old.payload.chop(1);
    QVERIFY(!displayPolicy(old));
}
```

`autotests/MacSessionGuardTest.cpp` (use the file's existing rig and fakes; the existing slots show how `lockDelayMs` is shortened):

```cpp
    void aConnectedViewerThatStopsWatchingDoesNotLockButReleasesTheHold()
    {
        Rig rig; // the file's helper: guard with lock on and a short lock delay
        rig.guard->setViewerPolicy(true, true, true);
        QVERIFY(rig.guard->holdingAwake());
        rig.guard->setViewerPolicy(false, false, true); // minimised: still connected
        QTest::qWait(rig.lockDelayMs() * 3);
        QVERIFY(!rig.session->lockRequested());
        QVERIFY(!rig.guard->holdingAwake());
        QVERIFY(rig.guard->sessionOpen());
        rig.guard->setViewerPolicy(false, false, false); // really gone
        QTRY_VERIFY(rig.session->lockRequested());
    }
```

(Use the real names of the file's rig and fakes: open `autotests/MacSessionGuardTest.cpp` and copy the construction of the existing "viewer goes" slot; the assertions above stay.)

- [ ] **Step 5: Run, expect failure.** `HAL_BUILD` (wire tests) and `MAC_TEST MacSessionGuardTest`.
- [ ] **Step 6: Implement.** `ConsoleWorkerWire.h`: `constexpr quint16 ProtocolVersion = 25;` and add to the history comment block at the top: `// 25 (login window L6): DisplayPolicy carries `connected`: a viewer is admitted even while it is not watching (minimised). The Linux worker ignores it.` `DisplayPolicy` gets `bool connected = false;` after `wakeEnabled`. `frame(const DisplayPolicy &)` writes `quint8(policy.connected || policy.active)` after `wakeEnabled`. `displayPolicy(record)` requires `payload.size() == 11`, reads a third byte, requires it to be 0 or 1, and returns `policy.connected = connected || active`. `DisplayWakePolicy.h` `displayPolicyFor`:

```cpp
    for (const auto &viewer : viewers) {
        if (viewer.admitted) result.connected = true;
        if (!viewer.admitted || !viewer.streaming) continue;
        result.active = true;
        result.wakeEnabled |= viewer.wakeEnabled;
    }
```

`SessionGuard.h`: declare `void setViewerPolicy(bool active, bool wakeEnabled, bool connected);` and keep `void setViewerPolicy(bool active, bool wakeEnabled) { setViewerPolicy(active, wakeEnabled, active); }`. `SessionGuard.cpp`:

```cpp
void SessionGuard::setViewerPolicy(bool active, bool wakeEnabled, bool connected)
{
    if (connected) {
        m_delay.stop(); // back before the lock fell due: a blip, not a disconnect
        if (!m_viewerActive) {
            m_viewerActive = true; // from here on "a viewer is connected"
            openSession();
        }
        applyWake(active && wakeEnabled); // the hold follows what is watched, the lock follows who is connected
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
```

`MacWorker::applyDisplayPolicy`: `if (m_guard) m_guard->setViewerPolicy(policy.active, policy.wakeEnabled, policy.connected);` and the log line gains `connected`. `DisplayWakePolicy::accept` stays (a policy that is not active may be connected). The idle-capture logic in `MacWorker` that uses `m_displayPolicy.current().active` stays on `active`: capture runs while someone watches.

- [ ] **Step 7: Run.** `HAL_BUILD`, `HAL_UNIT`, `HAL_LOOPBACK` (all `ProtocolVersion` users compile; any other test with a literal 24 fails here: fix the literal, never the code); `SYNC`, `MAC_ALL`.
- [ ] **Step 8: Linux unchanged.** Run on Hal `ctest --test-dir build -L unit -R 'ConsoleHostControllerTest|ConsoleWorkerEndpointTest|ConsoleWorkerWireTest|DisplayWakePolicyTest'` and record the totals. Sol's full suite in Task 12 is the final proof.
- [ ] **Step 9: Commit.**

```bash
git add server/ConsoleWorkerWire.h server/DisplayWakePolicy.h server/mac/SessionGuard.h server/mac/SessionGuard.cpp server/mac/MacWorker.cpp autotests/DisplayWakePolicyTest.cpp autotests/ConsoleWorkerWireTest.cpp autotests/MacSessionGuardTest.cpp
git commit -m "mac login window: connected versus watching, wire 25 (L6)"
```

- [ ] **Step 10: Live check (Task 13 G9):** repeat step 1 on the new build; the Mac must stay unlocked while minimised, and lock about 1 s after the client really disconnects.

**Definition of Done:** [ ] step 1 evidence quoted and step 2 verdict recorded (either way); [ ] if confirmed: red then green quoted, Hal and Mac totals, commit hash; if not: the closing line; [ ] no background task left.

---

### Task 10: Install, upgrade and uninstall (`scripts/mac/farside-services.sh`)

**Files:**
- Create: `scripts/mac/worker.loginwindow.agent.plist.in`
- Modify: `scripts/mac/farside-services.sh`, `scripts/mac/console-host.daemon.plist.in`, `scripts/mac/worker.service.agent.plist.in`, `autotests/MacServicesScriptTest.sh`

**Interfaces:**
- Produces (script verbs and files): `render` writes three plists; `install` copies the binaries to `/Library/Application Support/Farside/bin/` (previous copy kept in `bin.prev/`), writes the allow-list file when it does not exist, loads the daemon and the Aqua agent, writes the LoginWindow agent (it loads at the next login window), and prints the FileVault text; `uninstall` removes the three plists and both copies and keeps the allow-list and the logs; `check` prints a WARNING for every library the root worker loads from a folder that is not root-owned. Test hooks added: `FARSIDE_OTOOL`.
- Layout (decision B5): `BINDIR_REAL=/Library/Application Support/Farside/bin` (the path the plists carry), `BINDIR=$ROOT$BINDIR_REAL` (where the script writes), allow-list `$ROOT/Library/Application Support/Farside/login-window-users`, LoginWindow label `io.github.westers.farside.worker.loginwindow`, log `/var/log/farside/worker-loginwindow.log`.

- [ ] **Step 1: Write the failing tests.** Update `autotests/MacServicesScriptTest.sh`. First change the existing assertions that expect the build folder inside the plists (section 1): the daemon and agent now carry the root copy:

```bash
real="/Library/Application Support/Farside/bin"
has "$daemon" "<string>$real/farside-console-host</string>"
has "$daemon" "<string>$real/farside-worker.app</string>"
```

(and the same `$real/farside-worker.app/Contents/MacOS/farside-worker` path in the agent). Add the third plist variable `lwagent="$scratch/root/Library/LaunchAgents/io.github.westers.farside.worker.loginwindow.plist"` and new sections:

```bash
# 1b. the login-window agent: LoginWindow session, root's own folder, its own log, no lock switch, JIT off everywhere.
has "$lwagent" "<string>LoginWindow</string>"
has "$lwagent" "<string>--seat</string>"
has "$lwagent" "<string>login-window</string>"
has "$lwagent" "<string>$real/farside-worker.app/Contents/MacOS/farside-worker</string>"
has "$lwagent" "<string>/var/log/farside/worker-loginwindow.log</string>"
has "$lwagent" "<key>HOME</key><string>/var/root</string>"
lacks "$lwagent" "--source"          # the default source is capture
lacks "$lwagent" "@"
for plist in "$daemon" "$agent" "$lwagent"; do
    has "$plist" "<key>QT_ENABLE_REGEXP_JIT</key><string>0</string>"
    lacks "$plist" "$bin"            # nothing runs from the build folder
done

# 4b. install: the binaries are copied to the root folder, the allow-list is created once, the text names FileVault.
rootbin="$scratch/root/Library/Application Support/Farside/bin"
users="$scratch/root/Library/Application Support/Farside/login-window-users"
[ -x "$rootbin/farside-console-host" ] || fail "no broker copy"
[ -f "$rootbin/farside-worker.app/Contents/MacOS/farside-worker" ] || fail "no worker copy"
if find "$rootbin" -perm -020 -o -perm -002 | grep -q .; then fail "the copy is writable by group or others"; fi
has "$users" "tester"
[ "$(ls -l "$users" | cut -c1-10)" = "-rw-r--r--" ] || fail "allow-list mode"
printf 'tester\nanna\n' >"$users"
out=$("$script" install 2>&1)
has "$users" "anna"                  # a second install never rewrites the list
[ -d "$scratch/root/Library/Application Support/Farside/bin.prev" ] || fail "the previous copy was not kept"
case "$out" in *"ssh tester@"*"System successfully unlocked"*) ;; *) fail "install does not print the FileVault steps: $out" ;; esac
[ -f "$lwagent" ] || fail "the login-window plist was not written"
if grep -q "bootstrap .*worker.loginwindow" "$FAKE_LOG"; then fail "the login-window agent must load at the next login window, not now"; fi

# 4c. a copy that contains a symbolic link is refused and nothing changes.
ln -s /etc/hosts "$bin/farside-worker.app/Contents/MacOS/link"
out=$("$script" install 2>&1) && fail "install accepted a symlink in the bundle"
case "$out" in *"symbolic link"*) ;; *) fail "symlink refusal silent: $out" ;; esac
rm -- "$bin/farside-worker.app/Contents/MacOS/link"

# 4d. check warns about libraries that a root process would load from a folder that is not root's.
mkdir -p "$scratch/libs"
: >"$scratch/libs/libx.dylib"
cat >"$scratch/otool" <<EOF
#!/usr/bin/env bash
echo "\$1:"
echo "	/usr/lib/libSystem.B.dylib (compatibility version 1.0.0)"
echo "	$scratch/libs/libx.dylib (compatibility version 1.0.0)"
EOF
chmod +x "$scratch/otool"
out=$(FARSIDE_OTOOL="$scratch/otool" "$script" check 2>&1) || fail "check failed on a warning"
case "$out" in *"WARNING"*"libx.dylib"*) ;; *) fail "no library warning: $out" ;; esac
case "$out" in *"/usr/lib/libSystem"*) fail "a system library was warned about: $out" ;; esac

# 6. uninstall removes the three plists and both copies, keeps the allow-list, and says so when a job is still loaded.
: >"$FAKE_LOG"
"$script" uninstall >/dev/null
for f in "$daemon" "$agent" "$lwagent"; do [ ! -e "$f" ] || fail "uninstall left $f"; done
[ ! -e "$rootbin" ] && [ ! -e "$scratch/root/Library/Application Support/Farside/bin.prev" ] || fail "uninstall left a copy"
[ -f "$users" ] || fail "uninstall removed the allow-list"
out=$(FAKE_PRINT_RC=0 "$script" uninstall 2>&1) && fail "uninstall reported success while a job is still loaded"
case "$out" in *"STILL LOADED"*) ;; *) fail "no STILL LOADED note: $out" ;; esac
```

(Place section 6 after the existing tests; the existing test numbering stays. The fake `launchctl print` returns `FAKE_PRINT_RC`, which is the existing hook; it returns 0 meaning loaded. The existing section 3 test that refuses install with the test worker loaded keeps working.)

- [ ] **Step 2: Run, expect failure.** `bash autotests/MacServicesScriptTest.sh scripts/mac/farside-services.sh` on Hal (it needs no root and no Mac tools; `ditto` is absent on Linux, the script falls back to `cp -R`): fails at the first new `has`.

- [ ] **Step 3: Implement the plists.** `scripts/mac/worker.loginwindow.agent.plist.in`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key><string>io.github.westers.farside.worker.loginwindow</string>
    <key>ProgramArguments</key>
    <array>
        <string>@WORKER@/Contents/MacOS/farside-worker</string>
        <string>--seat</string>
        <string>login-window</string>
    </array>
    <key>LimitLoadToSessionType</key><string>LoginWindow</string>
    <key>EnvironmentVariables</key>
    <dict>
        <key>HOME</key><string>/var/root</string>
        <key>QT_ENABLE_REGEXP_JIT</key><string>0</string>
        <key>QT_MESSAGE_PATTERN</key><string>%{time yyyy-MM-ddTHH:mm:ss.zzz} %{type} %{message}</string>
    </dict>
    <key>RunAtLoad</key><true/>
    <key>KeepAlive</key><true/>
    <key>ThrottleInterval</key><integer>10</integer>
    <key>ProcessType</key><string>Interactive</string>
    <key>Umask</key><integer>63</integer>
    <key>StandardOutPath</key><string>@LOGDIR@/worker-loginwindow.log</string>
    <key>StandardErrorPath</key><string>@LOGDIR@/worker-loginwindow.log</string>
    <key>SoftResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
    <key>HardResourceLimits</key><dict><key>Core</key><integer>0</integer></dict>
</dict>
</plist>
```

In `console-host.daemon.plist.in` and `worker.service.agent.plist.in` add `<key>QT_ENABLE_REGEXP_JIT</key><string>0</string>` to the `EnvironmentVariables` dict (the daemon already has HOME, USER, LOGNAME, SHELL and the message pattern: keep them).

- [ ] **Step 4: Implement the script.** In `farside-services.sh`:

1. Header comment: replace the last line ("The login window is NOT served here...") by "The login window is served by a third plist (worker.loginwindow, LoginWindow session, root). Binaries run from a root-owned copy, never from the build folder." List the new files and verbs in the header.
2. Variables after `DLOGDIR`:

```bash
LLABEL="io.github.westers.farside.worker.loginwindow"
LPLIST="$ROOT/Library/LaunchAgents/$LLABEL.plist"
BINDIR_REAL="/Library/Application Support/Farside/bin"
BINROOT="$ROOT/Library/Application Support/Farside"
BINDIR="$ROOT$BINDIR_REAL"
PREVDIR="$BINROOT/bin.prev"
USERSFILE="$BINROOT/login-window-users"
OTOOL="${FARSIDE_OTOOL:-otool}"
```

3. `lint()` fails when `plutil` is missing on Darwin: `lint() { if [ "$(uname -s)" = Darwin ]; then command -v plutil >/dev/null 2>&1 || die "plutil not found: the plists cannot be checked"; plutil -lint "$@" >/dev/null; fi; }`.
4. `render_to` takes three outputs and substitutes the real path: `-e "s|@BIN@|$(sub "$BINDIR_REAL")|g"` for the daemon; `@WORKER@` is `$(sub "$BINDIR_REAL/farside-worker.app")` for both agents; the login-window plist gets `@LOGDIR@` = `$(sub "/var/log/farside")`. Update the `render` verb and `install` to pass the third file.
5. New functions:

```bash
copy_tree() { if command -v ditto >/dev/null 2>&1; then ditto "$1" "$2"; else cp -R "$1" "$2"; fi; }

verify_copy() {  # $1 = the staged folder
    [ -n "$ROOT" ] && return 0     # the signature is checked on the Mac only
    codesign --verify --strict "$1/farside-console-host" 2>/dev/null || die "the copied broker is not validly signed"
    codesign --verify --deep --strict "$1/farside-worker.app" 2>/dev/null || die "the copied worker is not validly signed"
    local want got
    want=$(codesign -d -r- "$BUILD/farside-worker.app" 2>&1 | grep '^designated' || true)
    got=$(codesign -d -r- "$1/farside-worker.app" 2>&1 | grep '^designated' || true)
    [ -n "$want" ] && [ "$want" = "$got" ] || die "the copied worker has another designated requirement than the build"
}

stage_binaries() {
    local new="$BINROOT/bin.new"
    install -d -m 755 "$BINROOT"
    rm -rf -- "${new:?}"                       # our own staging folder
    install -d -m 755 "$new"
    install -m 755 "$BUILD/farside-console-host" "$new/farside-console-host"
    copy_tree "$BUILD/farside-worker.app" "$new/farside-worker.app"
    if [ -n "$(find "$new" -type l 2>/dev/null)" ]; then
        rm -rf -- "${new:?}"
        die "the build contains a symbolic link; refusing to copy it into a root-owned folder"
    fi
    if [ -z "$ROOT" ]; then chown -R root:wheel "$new"; fi
    chmod -R go-w "$new"
    verify_copy "$new"
    if [ -d "$BINDIR" ]; then rm -rf -- "${PREVDIR:?}"; mv "$BINDIR" "$PREVDIR"; fi   # keep the current one prior
    mv "$new" "$BINDIR"
}

ensure_allow_list() {
    if [ -e "$USERSFILE" ]; then echo "install: allow-list kept: $USERSFILE"; return 0; fi
    case "$OWNER" in ""|*[!A-Za-z0-9_.-]*|-*|.*) die "the owner name '$OWNER' cannot go into the allow-list" ;; esac
    printf '# Accounts that may sign in at this Mac'"'"'s login window through Farside, one name per line.\n%s\n' "$OWNER" >"$USERSFILE"
    chmod 644 "$USERSFILE"
    if [ -z "$ROOT" ]; then chown root:wheel "$USERSFILE"; fi
    echo "install: allow-list written with $OWNER: $USERSFILE"
}

warn_user_writable_libs() {
    local worker="$BUILD/farside-worker.app/Contents/MacOS/farside-worker" lib dir
    [ -e "$worker" ] || return 0
    "$OTOOL" -L "$worker" 2>/dev/null | awk 'NR>1 {print $1}' | while read -r lib; do
        case "$lib" in /usr/lib/*|/System/*|@*) continue ;; esac
        dir=$(dirname "$lib")
        if [ -d "$dir" ] && [ -n "$(find "$dir" -maxdepth 0 \( ! -user root -o -perm -020 -o -perm -002 \) 2>/dev/null)" ]; then
            echo "WARNING: the root login-window worker loads $lib from a folder that is not root-owned (test build; the packaging plan removes this)" >&2
        fi
    done
}
```

6. `check()` ends with `warn_user_writable_libs` before its final `echo`. `install_services()`: after `check` and the existing refusals call `mkdir -p "$ROOT/Library/LaunchAgents"`, `stage_binaries`, `ensure_allow_list`; render three plists; boot out the daemon and the Aqua agent as today; best-effort bootout of the LoginWindow job: `"$LAUNCHCTL" bootout "loginwindow/$LLABEL" 2>/dev/null || true`; `install -m 644` the three plists, `chown root:wheel` them when not under `ROOT`; bootstrap the daemon and the Aqua agent as today; do not bootstrap the LoginWindow agent; at the end print:

```bash
    echo "install: the login-window worker loads at the next login window (log out, or restart the Mac)."
    echo "FileVault: after a restart nothing of Farside runs until the disk is unlocked. From another computer run:"
    echo "  ssh $OWNER@<this Mac>     and give the account password; the Mac answers 'System successfully unlocked'."
    echo "  The broker starts about 3 s later. Accounts allowed at the login window: $USERSFILE"
```

   The log folder: `install -d -m 755 "$DLOGDIR"` exists already.
7. `uninstall_services()`:

```bash
uninstall_services() {
    [ "$(id -u)" = 0 ] || [ -n "$ROOT" ] || die "uninstall needs sudo"
    "$LAUNCHCTL" bootout "gui/$OWNER_UID/$ALABEL" 2>/dev/null || true
    "$LAUNCHCTL" bootout "system/$DLABEL" 2>/dev/null || true
    "$LAUNCHCTL" bootout "loginwindow/$LLABEL" 2>/dev/null || true
    rm -f -- "${DPLIST:?}" "${APLIST:?}" "${LPLIST:?}"
    rm -rf -- "${BINDIR:?}" "${PREVDIR:?}"      # our own folders; the allow-list and the logs stay
    local left=0 domain
    for domain in "system/$DLABEL" "gui/$OWNER_UID/$ALABEL"; do
        if is_loaded "$domain"; then echo "uninstall: $domain is STILL LOADED (try: sudo launchctl bootout $domain)" >&2; left=1; fi
    done
    [ "$left" = 0 ] || exit 1
    echo "uninstall: done. The allow-list ($USERSFILE) and the logs stay."
}
```

   (The LoginWindow job is not checked: its domain form is `loginwindow/<n>/<label>` and cannot be named reliably; it stops at the next logout. Say so in the output of `status`.) `status()` adds `$LPLIST` to the plist listing and `$DLOGDIR/worker-loginwindow.log` to the log tails.
8. The `usage` text lists the three plists.

- [ ] **Step 5: Run.** `bash -n scripts/mac/farside-services.sh`; `shellcheck scripts/mac/farside-services.sh` if installed (clean, quote the version); `bash autotests/MacServicesScriptTest.sh scripts/mac/farside-services.sh` on Hal: exit 0 with the new sections. `SYNC`, `MAC_TEST MacServicesScriptTest`: pass on the Mac (there `plutil` lints the three plists for real). `HAL_UNIT`.

- [ ] **Step 6: Commit.**

```bash
git add scripts/mac/worker.loginwindow.agent.plist.in scripts/mac/console-host.daemon.plist.in scripts/mac/worker.service.agent.plist.in scripts/mac/farside-services.sh autotests/MacServicesScriptTest.sh
git commit -m "mac login window: install, upgrade and uninstall (root-owned copy, both agents, JIT off, allow-list)"
```

**Definition of Done:** [ ] script test red then green on Hal and on the Mac, counts quoted; [ ] `bash -n` and `shellcheck` clean; [ ] plists lint on the Mac; [ ] nothing installed on the Mac by the agent (Steve runs `install` in Task 13); [ ] commit hash; [ ] no background task left.

---

### Task 11: Remove the throwaway probe, its script and the last route code

**Files:**
- Delete (`git rm`): `server/mac/LoginWindowProbe.cpp`, `server/mac/LoginWindowProbe.h`, `server/mac/LoginWindowProbeGuard.h`, `server/mac/LoginWindowProbeKeys.h`, `autotests/MacLoginWindowProbeGuardTest.cpp`, `scripts/mac/lw-probe.sh`, `autotests/MacLwProbeScriptTest.sh`
- Modify: `server/mac/workermain.cpp` (include and dispatch block), `server/mac/CMakeLists.txt`, `autotests/CMakeLists.txt` (the `MacLoginWindowProbeGuardTest` block lines about 502 to 506 and the `MacLwProbeScriptTest` block lines about 212 to 214, including its enclosing `if` if it becomes empty), `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

- [ ] **Step 1: List first.** `git grep -n -i "lwprobe\|lw-probe\|LoginWindowProbe\|FARSIDE_LWPROBE\|removed in plan B" -- . ':!docs' ':!.superpowers'` and write every hit file into the commit message draft. Expected files: those in the list above plus any remaining comment marker; nothing else.

- [ ] **Step 2: Remove.**

```bash
git rm server/mac/LoginWindowProbe.cpp server/mac/LoginWindowProbe.h server/mac/LoginWindowProbeGuard.h server/mac/LoginWindowProbeKeys.h autotests/MacLoginWindowProbeGuardTest.cpp scripts/mac/lw-probe.sh autotests/MacLwProbeScriptTest.sh
```

In `workermain.cpp` delete `#include "LoginWindowProbe.h"` and the block starting `if (KRdp::wantsLoginWindowProbe(argc, argv))` (five lines). In `server/mac/CMakeLists.txt` the worker target becomes `add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)` and the `set_source_files_properties(LoginWindowProbe.cpp ...)` line and the "Throwaway login-window probe" comment go; the `KRdpMacLoginWindowInput` comment stays accurate. Remove the registrations named above in `autotests/*.cmake`. `LoginWindowProbeKeys.h` held the probe's variant list, which no code uses any more.

- [ ] **Step 3: The final proof.**

```bash
git grep -n -i "lwprobe\|lw-probe\|LoginWindowProbe\|FARSIDE_LWPROBE\|removed in plan B\|throwaway" -- . ':!docs' ':!.superpowers'
```

Expected: no output. A hit in a comment that merely says "throwaway" for another reason is reworded. Quote the empty output.

- [ ] **Step 4: Build and test.** `SYNC`, `MAC_ALL`: all pass; the worker still builds; run `farside-worker --help` from the build folder on the Mac and quote the options (`--seat` present, `--lw-probe` absent): `ssh -o BatchMode=yes westers@192.168.48.20 '~/dev/farside-spike/m2/build-unsigned/bin/farside-worker.app/Contents/MacOS/farside-worker --help'` (prints help and exits; it posts nothing). `HAL_BUILD`, `HAL_UNIT`, `HAL_LOOPBACK`.

- [ ] **Step 5: Mac state.** `ssh -o BatchMode=yes westers@192.168.48.20 'ls /Library/LaunchAgents /Library/LaunchDaemons | grep -i lwprobe; ls -d /var/log/farside-lwprobe /Library/Application\ Support/Farside/lwprobe 2>&1'`: the plists are already gone (plan A step 8). List the log folder and the copy folder for Steve to remove with sudo; the agent does not remove them (it has no sudo).

- [ ] **Step 6: Commit.**

```bash
git add server/mac/workermain.cpp server/mac/CMakeLists.txt autotests/CMakeLists.txt autotests/MacTests.cmake autotests/TestLabels.cmake
git commit -m "mac login window: remove the plan A probe, its script and the last route markers"
```

**Definition of Done:** [ ] empty `git grep` output quoted; [ ] `--help` output quoted; [ ] Mac `MAC_ALL` and Hal totals from real runs (the Mac total is lower by the removed tests: name them); [ ] list of Mac leftovers for Steve; [ ] commit hash; [ ] no background task left.

---

### Task 12: Operator document, spec 4.9 text, and the Linux regression gate

**Files:**
- Create: `docs/macos-login-window.md`
- Modify: `docs/superpowers/specs/2026-12-10-farside-macos-login-window-design.md` (section 6 table rows that are now implemented get "implemented in plan B" in the verdict column only if Steve agrees; otherwise leave the spec alone and change nothing)

- [ ] **Step 1: Write the document** `docs/macos-login-window.md`:

```markdown
# Farside on the Mac: the login window

What it does: after a restart, with nobody at the Mac, you can connect the Farside client, see the login window, type your password and carry on in the same client session. Logout returns the session to the login window.

## One-time install (on the Mac, as the signed-in owner)

    sudo scripts/mac/farside-services.sh install

This copies the broker and the worker to `/Library/Application Support/Farside/bin/` (root-owned, the previous copy stays in `bin.prev/`), writes three launchd plists and creates `/Library/Application Support/Farside/login-window-users` with your account name. The login-window worker loads at the next login window.

## After every restart

1. From another computer: `ssh <account>@<the Mac>`, give the account password. The Mac answers `System successfully unlocked`. FileVault must be unlocked first: nothing of Farside runs before that.
2. About 3 s later the broker listens on port 3391. Connect the Farside client with your account and password (this is checked by PAM as root).
3. The client shows the login window. Click the password field, type the password, press Return.
4. The picture freezes for a few seconds while the Mac signs in, then your desktop appears in the same client session.

## Who may connect at the login window

Only accounts listed in `/Library/Application Support/Farside/login-window-users` (one name per line, `#` for comments). The file must be owned by root and not writable by anyone else; a missing, empty or unsafe file admits nobody and the refusal says so. When somebody is signed in, only that user may connect, as before.

## Two passwords

The client asks for the account password (checked by the broker). The login window asks for it again. Neither is ever logged. Wrong passwords count towards macOS's own failed-login policy only at the login window; the broker adds its own back-off per source (3 failures, then 2 s to 60 s).

## Limits and known gaps

- Home network or VPN only: the broker listens on every address you configure (`FARSIDE_ADDRESS`, default 0.0.0.0).
- No clipboard, sound or resize at the login window. Fast user switching with two users signed in is not supported.
- Input at the login window is posted through a helper process that runs as the console session's user id. Drag is posted as a move (not needed for a password).
- The root login-window worker loads Qt from Homebrew in test builds; `install` and `check` print a WARNING for it. The packaging plan removes that.
- Rollback: `sudo scripts/mac/farside-services.sh uninstall` removes the three plists and both copies and keeps the allow-list and the logs; the previous copy of the binaries is `bin.prev/` until the next install.

## Logs

`/var/log/farside/console-host.log`, `/var/log/farside/worker-loginwindow.log`, `~/Library/Logs/Farside/worker.log`. They hold event kinds and return codes, never key codes or passwords.
```

- [ ] **Step 2: Linux regression gate.** `HAL_BUILD`, `HAL_UNIT`, `HAL_LOOPBACK`: record totals. Then the Sol full suite (the coordinator, Sol is the test server): sync the worktree to Sol's scratch folder (`rsync -a --exclude .git --exclude .superpowers /home/westers/dev/krdp/.work/macos-loginwindow/ <sol>:farside-lw-b/src/`, create `farside-lw-b` first; it is scratch), configure and build in `farside-lw-b/build` in Release, then `cd farside-lw-b/build && KRDP_E2E_NVIDIA=1 TMPDIR=/tmp/lwb ctest -j1 --output-on-failure` (a short `TMPDIR`: the socket path limit is 107 bytes). Expected: the pre-plan result (199 of 199 on master `04ea25ba`, plus this branch's new tests); any failure that is not in the known list is a stop. Paste the totals into `gate-d-results.md` under "Linux regression".
- [ ] **Step 3: [Jev]** For each failed or skipped test name in the Sol output: "Is this test in the known baseline list (ConsoleHostController 8, VirtualSessionTransport 1 on older builds, VirtualSessionsDialogModelTest in the client repo): yes or no". Anything "no" goes to Steve.
- [ ] **Step 4: Cleanup pass.** Remove `farside-lw-b` on Sol (own scratch) only after copying the log to the evidence folder; list Hal's `build/` for Steve (do not delete). Report what was found and removed.
- [ ] **Step 5: Commit.**

```bash
git add docs/macos-login-window.md
git commit -m "mac login window: operator document"
```

**Definition of Done:** [ ] document committed; [ ] Hal unit, Hal loopback and Sol full totals quoted; [ ] [Jev] answers recorded; [ ] cleanup pass reported; [ ] no background task left.

---

### Task 13: Live gate D (Steve at the Mac and at the Hal client)

This is spec section 7. Nothing here is an agent step except the build and the log reading. Steve does every `sudo`, reboot, cable change, logout and keystroke. Each row of `gate-d-results.md` has: id, time, command or action, quoted log lines, verdict (PASS, FAIL, NOT RUN). A FAIL stops the gate and goes to Steve with the lines.

**Preparation (coordinator).**

- [ ] **P1:** `SYNC`, then `scripts/mac/farside-build-request.sh build` and `test` through the helper Steve starts. Record the sha256 of `farside-worker` and `farside-console-host`, the signed ctest total (all tests of `MAC_ALL`), and `git rev-parse HEAD`.
- [ ] **P2:** Steve runs `sudo ~/dev/farside-spike/m2/src/scripts/mac/farside-services.sh check` and then `... install` (with `FARSIDE_BUILD=~/dev/farside-spike/m2/build/bin` if the build folder is not the default). The coordinator reads the output and records: copies in `/Library/Application Support/Farside/bin/` (`ls -l`, owner root:wheel), the allow-list line, the WARNING lines, the three plists (`ls -l /Library/LaunchDaemons /Library/LaunchAgents | grep farside`).
- [ ] **P3 (permissions, DESIGN-CHANGES 8):** the Aqua worker now runs from a new path. Steve signs in and reads `~/Library/Logs/Farside/worker.log`: the line `macOS has not allowed this worker` must not appear. If it does, Steve approves in System Settings (Screen & System Audio Recording, Accessibility) and records how many clicks. At the first login window after install the root worker may ask once ("allow farside worker", R2a): Steve records whether a prompt appeared and how many clicks it took. This answers "does a fresh unattended install need a click": record the answer as a finding, not a verdict.

**Checks.** Each has an explicit pass rule. The Hal client connects to `192.168.48.20:3391`. "First frame" means the client shows the login window picture.

| Id | Steve does | Coordinator reads | PASS when | FAIL when |
|---|---|---|---|---|
| G1a | Cable out. `sudo shutdown -r now`. Hands off the Mac. After about 60 s from Hal: `ssh westers@192.168.48.20`, give the password (FileVault unlock). Connect the client. | `console-host.log`, `worker-loginwindow.log` over ssh once the broker is up | ssh offers the unlock prompt; the broker listens within 10 s of the unlock; the client shows the login window within 10 s of connecting; the pointer follows | no unlock prompt (record: the 12:45 reboot on 2026-12-12 also had none, cause unknown); no listener 30 s after unlock; black or white picture; refusal |
| G1b | Same with the cable attached | same | same as G1a | same |
| G2 | In the connected client: click the password field, type the real password, press Return (the first of three runs: G2 to G4 repeat with G1a, G1b, G1b) | broker log lines from `Console worker ... exited` to `Console worker ready`, worker lines `Waiting for the broker`, client freeze time (Steve counts or screen-records) | the same client window shows the desktop; no reconnect; no refusal in the broker log; freeze from last login-window picture to first desktop picture is 15 s or less; dots appeared while typing; a click on the field and on the arrow worked | disconnect; refusal; freeze longer than 45 s; desktop never appears. 15 to 45 s: record as PARTLY with the lines |
| G3 | From the desktop, log out through the client (Apple menu, Log Out) | same logs | the same client session shows the login window within 15 s and accepts a second sign-in (this is the second sign-in of the run) | disconnect, black picture, input dead |
| G4 | Lock screen: signed in, lock with Ctrl-Cmd-Q through the client, disconnect, reconnect while locked, type the password | worker.log | the lock screen is visible after reconnect and the password unlocks (the CGEvent path, unchanged by this plan, decision B2) | black picture; typing does nothing |
| G5 | Display asleep: Steve runs `sudo pmset displaysleep 1`, waits 90 s at the login window with no client, then connects. Restores `sudo pmset displaysleep 10` | worker-loginwindow.log | the first frame is the login window within 10 s (not black); `Display wake` lines | black picture, no first frame in 30 s |
| G6 | Wrong password: at the login window type the fake text `Zq7loginwrong` and Return once (never more than 2 wrong tries in total); then with the client's RDP password wrong 3 times (`Zq7rdpwrong`), then the right ones | `console-host.log`; Steve runs `sudo dscl . -read /Users/westers accountPolicyData` before and after and pastes the keys `failedLoginCount` and `failedLoginTimestamp` if present | the login window rejects the fake password and accepts the real one afterwards; the three wrong RDP passwords are refused with back-off and the account can still sign in; `failedLoginCount` after the RDP tries equals the value before them (the broker's PAM tries are or are not counted by macOS: record which) | the account is locked out; the real password is refused |
| G7 | Non-admitted account: create a standard account `farsidetest` (`sudo sysadminctl -addUser farsidetest -password <Steve's choice>`), connect the client with it at the login window | `console-host.log` | refused with the message that names the allow-list; Steve's own account still connects; afterwards `sudo sysadminctl -deleteUser farsidetest` | the account is admitted, or the refusal text does not name the allow-list |
| G8 | Signed in as Steve: connect, move, type, lock by disconnecting | worker.log | picture and input as before this plan; another account is refused with "only the user who is signed in ..."; after disconnect the Mac locks within 5 s (lock on disconnect); port 3391 behaviour unchanged | any regression versus the step 3 behaviour |
| G9 | If Task 9 was confirmed: minimise the client 60 s while signed in, restore | worker.log | no `Lock:` line while minimised; the Mac is unlocked at restore; after a real disconnect it locks within 5 s | locked while minimised |
| G10 | Helper watchdog: at the login window with the client connected, `sudo pkill -STOP -f login-window-input-helper`, type one character, wait 1 s, type another; then `sudo pkill -9 -f farside-worker` with Shift held through the client | worker-loginwindow.log, `ps -axo pid,stat,command | grep farside` | the log says the helper gave no answer within 400 ms and is replaced; the second character types within 1 s (a 5 s restart limit may delay it: allow 6 s); no zombie `Z` rows remain after 10 s; after the worker kill no modifier stays pressed (typing a letter afterwards is lowercase) | no recovery; a zombie stays; Shift stays down |
| G11 | A second user: with Steve signed in, sign `farsidetest2`-style second account in through fast user switching at the keyboard (optional, only if Steve wants L3 proven) | worker.log, console-host.log | the first user's worker logs "Another user owns the console" once and nothing else; no lock, no wake from it | the first worker locks or wakes the screen |
| G12 | Logs: after G6, `sudo grep -R -n -E 'Zq7|keyCode' /var/log/farside ~/Library/Logs/Farside` | grep output | no output | any hit |
| G13 | Upgrade: Steve runs `install` again with a rebuilt worker | `ls -l` of the folders, services status | `bin.prev` exists, the allow-list is unchanged, the three plists are unchanged, the Aqua worker and the broker run, the login-window worker runs the new sha256 after the next login window | the copy is half written, a service is down |
| G14 | Three runs in a row of G1 to G3 (spec 7), with at least one run with the cable out | all above | three of three PASS | any FAIL |

- [ ] **Step 1: Run G1a to G14** in this order: G1a, G2, G3, then G4, G5, G6, G7, G8, G9, G10, G11, G12, G1b with G2 and G3, G1b again with G2 and G3 (the three runs), G13. Between runs the coordinator copies the logs to `gate-d-results.md` and checks `ls -t ~/Library/Logs/DiagnosticReports /Library/Logs/DiagnosticReports | head` for a new farside report.
- [ ] **Step 2: [Jev]** For each row, with its quoted log lines already collected: "does this evidence meet the pass rule of the row: yes or no". Rows with "no" or an unclear answer go to Steve unchanged. Specific [Jev] questions (one per item): G2 "Is the gap between `Console worker ... exited` and the next `Console worker ready` under 15 s: yes or no"; G6 "Do the quoted `failedLoginCount` values before and after the RDP tries match: yes or no"; G12 "Is the grep output empty: yes or no".
- [ ] **Step 3: The explanation check (spec 4.4).** Record whether G2's gap matches the plan's explanation (the product has one broker and the user worker arrives within 1 to 3 s of its spawn). If the gap is 15 s or more with no ready limit refusal, the explanation was wrong: stop and report with the log lines.
- [ ] **Step 4: Cleanup pass.** The Mac: list `/var/log/farside-lwprobe`, `/Library/Application Support/Farside/lwprobe`, `/Library/Application Support/Farside/bin.prev`, build folders, and any new crash report; the accounts created for the checks (`farsidetest`) are deleted by Steve and the deletion is confirmed with `dscl . list /Users`. Hal: `git status --short` empty, `build/` listed. Sol: scratch removed (Task 12). Report what was found and removed. Evidence folder: copy the logs, the gate table, the sha256 values.
- [ ] **Step 5: Final state.** The Mac is signed in, unlocked and awake; the three services run (`launchctl print system/io.github.westers.farside.console-host`, `gui/501/...worker`); the port 3391 behaviour for Steve is as before.

**Definition of Done:** [ ] `gate-d-results.md` has a row for every check with quoted lines and a verdict; [ ] G14: three runs in a row, PASS quoted; [ ] every FAIL or PARTLY is in the report to Steve with its lines; [ ] cleanup pass reported; [ ] Mac signed in, unlocked, awake, services running; [ ] no background task left.

---

## Self-Review

1. **Spec coverage.** 4.1 login-window worker: Tasks 5, 6, 10. 4.1.1 input: Tasks 4, 5. 4.2 seat and signature rule: Task 1 (seat), the existing `MacWorkerGate` signature check is unchanged and covers the root worker (a launchd session-type check is out of scope: no reliable API was found and the spec says "where that can be checked"; the signature plus the root-owned socket directory carry the admission). 4.3 allow-list and PAM as root: Task 2 (PAM as root is R7 and unchanged code; lock-out counting is measured in G6). 4.4 hand-over: Task 3. 4.5 races: Tasks 6, 8. 4.6 fast user switching: Task 8. 4.7 connected versus watching: Task 9. 4.8 no monitor: Task 7 (settle) plus G1a. 4.9 FileVault: Task 10 text, Task 12 document, G1a. Section 5 security: Tasks 2, 5, 10 (root-owned copy, allow-list, two-signal check, no logging). Section 7 done-when: Task 13.
2. **Placeholder scan.** No "TBD", "TODO", "implement later" or "similar to Task N". Two steps name an existing file's own helpers instead of repeating them (the `Rig` in `MacSessionGuardTest.cpp`, the lock-off slot): the assertions are given in full and the instruction names the exact slot to copy the construction from, because that file's rig has no public signature this plan can see.
3. **Type consistency.** `Target::Kind::LoginWindow`, `Session::loginWindow`, `LoginWindowSeat::sessionId()` (Task 1) are used unchanged in Tasks 2, 3, 6. `LoginWindowInput::{Message, HeldInput, ConsoleView, AckByte, NackByte, AckTimeoutMs, ConsoleCheckMs, clampToInt16, loginWindowStillOnConsole}` (Task 4) are used in Task 5. `makeLoginWindowIohidPoster`, `wantsLoginWindowInputHelper`, `runLoginWindowInputHelper` (Task 5) are used in Tasks 6 and the worker main. `SeatMode`, `parseSeat`, `lockAllowed` (Task 6) and `retryAfterFinish`, `anotherUserOwnsTheConsole` (Task 8) live in `InputSourceChoice.h`. `setHandOverReadyLimit` (Task 3) is called in `consolehost.cpp`. `DisplayPolicy::connected` and `setViewerPolicy(bool, bool, bool)` (Task 9) are used only there.
4. **Review Focus mapping.** 1 allow-list refusals: Task 2 slots. 2 stuck keys: Tasks 4, 5 (`HeldInput`, loop tests) and G10. 3 typing into the signed-in desktop: Task 4 (`loginWindowStillOnConsole` table) and Task 5 (`consoleAllows` before every post). 4 hand-over: Task 3 slots, G2. 5 logs: Task 5 step 7, G12.
5. **Remaining risks that tests here cannot remove (told to Steve):** the real `IOHIDPostEvent` for Return, modifiers, buttons and scroll was exercised once by Steve in P10 and is measured in G2 and G10; input on the stand-in display with the console-uid helper is checked only in G1a; whether the permission grants follow the root-owned copy (P3); why ssh did not offer the FileVault unlock at the 12:45 reboot on 2026-12-12 (G1a); the root worker loads Homebrew Qt with library validation disabled (flagged by `check`, packaging plan).

## Mapping of the dispatch items to tasks

1. Remove and replace: Removal map above; guards Task 1, route input and `LwprobeRoute` Task 5 (protocol Task 4), probe and `lw-probe.sh` Task 11.
2. Product LaunchAgent as root, root-owned copy, signature check, JIT off, wait for on-console: Tasks 6 and 10.
3. Broker seat, allow-list, PAM as root, lock-out counting: Tasks 1, 2 (counting measured in Task 13 G6).
4. Input helper, watchdog, release, reaping, full key set, no key codes in logs; helper scope decision B2: Tasks 4 and 5.
5. Capture and the 960x540 change, stand-in display: Task 7 and G1a.
6. Hand-over and the P10 test: Task 3.
7. L5, L6, L3: Tasks 8 and 9.
8. Install and uninstall with render tests: Task 10.
9. Deferred minors: the disposition table and Tasks 4, 5, 10.
10. Live gate D: Task 13.
11. [Jev] steps: Task 3 step 6, Task 9 step 2, Task 12 step 3, Task 13 step 2.

## Amendments after Steve's review (2026-12-12)

Steve approved the plan and answered the open questions. These lines override the text above where they differ.

1. **Bundle the libraries (Task 10, replaces "check prints a WARNING").** The root worker and the broker must not load any library from a folder that a normal user can write (today: Homebrew Qt under `/opt/homebrew`). The build bundles Qt and every other non-system library into `farside-worker.app` (`Contents/Frameworks`, `Contents/PlugIns`) and beside `farside-console-host` before the binaries are signed, so the signed build folder is self-contained and `install` copies it whole to `/Library/Application Support/Farside/bin/`. `farside-services.sh check` reports a library that would load from a folder not owned by root (or writable by group or others) as an ERROR and exits non-zero; `install` runs the same check on the source folder first and refuses. The test in section 4d changes from "WARNING, exit 0" to "ERROR, non-zero exit, nothing installed". This makes the install safe on a Mac with several user accounts.
2. **Decision B2 stands.** The lock screen and the signed-in session keep `CGEventPoster`. Gate checks G4 and G8 prove it on the final build.
3. **Steve is away during execution.** Steps that need Steve at the Mac (signed builds through the helper, `sudo`, reboot, sign-in, the Task 9 live confirmation, Task 13) are collected and handed to him at the end; everything else is done first.
