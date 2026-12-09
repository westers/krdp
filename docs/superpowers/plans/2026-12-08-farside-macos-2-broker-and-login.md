# Farside macOS Server, Plan 2a: Broker, Sign-In and a Test Picture Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The Farside server builds on macOS; a connection from Buzz signs in with the Mac account password, only the console user is admitted, and the client shows a moving test card encoded by VideoToolbox.

**Architecture:** The Linux broker core (`ConsoleHostController`, `ConsoleWorkerEndpoint`, `ConsoleWorkerWire`) is reused with no wire change. On macOS launchd starts the worker, so the worker connects to a persistent socket the root broker owns, and a gate admits it by kernel-reported uid and code signature. A new small worker (`server/mac/`) sends VideoToolbox H.264/HEVC from a `FrameSource`; plan 2a ships a test-card source, plan 2b adds ScreenCaptureKit and CGEvent behind the same two interfaces.

**Tech Stack:** C++20, Qt 6 (Core, Gui, Network, Test), KF6 Config and CoreAddons, FreeRDP 3.33.1, VideoToolbox, Security, SystemConfiguration, OpenPAM, CMake with ECM, Ninja.

**Spec:** `docs/superpowers/specs/2026-12-08-farside-macos-server-design.md` (including "Notes from planning"). Plan 1 (done): `docs/superpowers/plans/2026-12-08-farside-macos-1-platform-layer.md`.

## Why plan 2 is split

Plan 2 as the roadmap defines it (Mac build, broker and worker, login, picture, input, unlock with the real password) is two reviewable deliverables:

- **2a (this document, written in full):** everything up to a signed-in client showing a test card. It needs no screen-recording or accessibility permission, so nobody has to be at the Mac until the final live gate.
- **2b (outlined at the end):** ScreenCaptureKit, CGEvent input, cursor shape, permission grants and the live unlock test. Plan 2's "done" criterion is met at the end of 2b.

## Risk tests already passed (do not repeat)

Both risk tests that were to open plan 2 PASSED on 2026-12-08 (`/home/westers/dev/farside/evidence/2026-12-08-macos-spike/SERVER-FINDINGS.md`): a per-user LaunchAgent captured and typed on the locked screen, and typing the real password plus Return unlocked it (`locked` 1 to 0 within 10 s). They did not cover non-US layouts, dead keys, no monitor, a wrong password, long sleep or the login window.

## Global Constraints

- Linux behaviour does not change (log lines, user-visible strings, timing). Every task that touches shared code ends with the Linux unit and loopback sets passing.
- `server/consoleworker.cpp` gets no `#ifdef`s (spec 3.1). The Mac worker is separate code in `server/mac/`.
- `InputHandler` emits evdev codes; platforms translate from them.
- Broker and worker ship together. The wire stays `ConsoleWorkerWire::ProtocolVersion` 24 in this plan. If a task finds it must change a record, stop and report: a wire change bumps the version for both platforms and updates `previousWireVersionIsRefused`.
- The Console port on macOS is **3391**. Never 3389. (The shared option table's default is "3389", so the Mac broker overrides it.)
- Sign-in is PAM; TLS only; NLA off; `ExtSecurity=false` (spec 4.1). Already true in `src/`; do not change it.
- Only the user whose desktop is on the console may connect. Anyone else, or nobody signed in, gets a refusal with a reason, never a black screen (spec 4.1).
- Unsupported features are not advertised (spec 4.7).
- Passwords, key codes and typed text are never logged. The broker writes no core files.
- The branch `macos-server` is not released, pushed or merged without Steve's OK. `pkg-kwin-6.6.7` (`da2280b2`) is not in this branch; merge it before any packaging.
- Hal (this workstation): build and `ctest -L unit` / `-L loopback` only. Never the daemon, gpu or full sets. Never touch `~/dev/krdp/build`, `~/dev/krdp/.deps`, installed services or `~/.config`.
- Full suite on Sol only (`ssh -o BatchMode=yes sol`). Never touch Sol's apt packages or holds.
- Mac (`westers@192.168.48.20`): no agent uses sudo, starts GUI apps, loads launchd jobs, captures the screen or posts input events. Work only under `~/dev/farside-spike/`. Steps that need sudo are marked **Steve**.
- Every new test is added to `autotests/TestLabels.cmake`.
- Every commit message ends with:

```
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM
```

## Common commands

**Linux (Hal)**, referred to as "the Linux sets":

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

**Mac** (from Task 5 on), referred to as "sync, build and test on the Mac". If key authentication needs the agent: `export SSH_AUTH_SOCK=/home/westers/.ssh/agent/s.PB909sSi0C.agent.I8zhJRf2tX`.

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

The short `TMPDIR` matters: a Unix socket path is limited to 104 bytes on macOS. FreeRDP 3.33.1 server and client libraries are in `~/dev/farside-spike/prefix-server`, KF6 in `~/dev/farside-spike/prefix`; Qt 6.12.1, ECM 6.32 and OpenSSL 3 come from Homebrew. The Mac FreeRDP needs no patch (the private HEVC codec id is a client-side patch only).

## What was and was not verified while writing this plan

- The code below was compiled with `-fsyntax-only` against real headers: the Mac files and the Mac-built shared files against the macOS SDK, Qt 6.12.1 and FreeRDP 3.33.1 with the KDE compile definitions; the Linux changes with the real Linux compile commands. The boundary check and its self-test pass on the changed tree.
- **Nothing was linked, configured with CMake or run.** The CMake changes and all runtime behaviour (peer token, code-signature checks, hardened-runtime loading, VideoToolbox output, every new test) are first exercised by the tasks. The symbols shared code needs from `src/platform/<name>/` were listed from the Linux objects, and the Mac files define them.
- Diffs are against `cbfa4ad2`. Where context has shifted, apply the change by meaning.
- If an **existing** test listed in `MacTests.cmake` fails on the Mac for a Linux-specific reason, stop and report. Do not weaken it.

## Review Focus

1. A valid password from someone who is not the console user, or while nobody is signed in: refused with a reason (Linux would admit to a greeter). Tests: Task 4 `ownerOnlyRefusesEveryoneButTheConsoleUser`, Task 7 `theLoginWindowIsNobody`.
2. No usable worker (not running, crashed, refused by the gate): the client is disconnected with a reason after 15 s, never left on a black screen. Test: Task 4 `aClientIsRefusedWhenNoWorkerBecomesReady`.
3. Any local account can open the worker socket: a stranger is closed without disturbing the real worker or the launch. Tests: Task 6 `aRefusedProgramDoesNotDisturbTheLaunch`, `anotherUsersLaunchRefusesUs`.
4. The two sides disagree about order or features: the broker drops a worker that describes its screens before `Ready`, and the broker sends records the Mac worker has no feature for. Neither may end the session. Tests: Task 9 `theBrokersEndpointAcceptsIt`, `featuresItDoesNotHaveDoNotEndIt`.
5. A scaled (Retina) screen: the client points in picture pixels, macOS takes global points. Test: Task 9 `inputIsMappedToPointsAndNeedsControl`.

## File structure

| Path | Responsibility |
|---|---|
| `src/platform/ServiceNotify.h` and `<platform>/ServiceNotify*.cpp` | service-manager watchdog seam |
| `src/platform/<platform>/PlatformPrimitives.h` | socket, thread name, descriptor count, bind-in-directory |
| `src/platform/mac/` | macOS implementation of every `src/platform` seam (media stubbed) |
| `server/ConsoleWorkerEndpoint`, `ConsoleHostController`, `ConsoleAdmission` | externally started worker, owner-only admission, ready limit, feature switches |
| `server/mac/PeerCodeCheck`, `MacWorkerGate` | broker side of worker admission |
| `server/mac/BrokerLink` | worker side of admission |
| `server/mac/MacConsoleSeat`, `consolehost.cpp` | who owns the console; the broker executable |
| `server/mac/VtEncoder`, `FrameSource`, `TestPatternSource` | picture |
| `server/mac/MacWorker`, `InputSink`, `workermain.cpp` | worker protocol and executable |

## Worker admission design (spec 3 and "Notes from planning")

**Broker side.**
- The broker (root) creates `/private/var/run/farside` (0755, owned by root, writable by nobody else), opens it without following links, verifies owner and mode, and binds `worker.sock` **through that descriptor**. macOS has no `bindat()` and no `/proc/self/fd`, so `Platform::bindInDirectory` forks a child that `fchdir()`s into the descriptor and binds the relative name. It never becomes a path lookup.
- The socket is open to every local account (the existing binding code does that), so each connection is checked before the broker's protocol code sees it:
  1. the broker currently expects a worker, and none is attached;
  2. the peer's effective uid, read from the kernel's audit token (`LOCAL_PEERTOKEN`), equals the console user's;
  3. `SecCodeCheckValidity` on that very process (by audit token, not pid) against the designated requirement of the paired `--worker` bundle (for an ad hoc signature that is the exact cdhash);
  4. the process runs with the hardened runtime, so `DYLD_*` injection is ignored.
- A failed check closes that connection only, logs once per distinct reason and leaves the launch waiting. A stranger never raises `ConsoleWorkerEndpoint::protocolError`.
- The peer process is watched with `kqueue` `EVFILT_PROC`; its exit ends the launch (`workerExited`). `SIGTERM` and `SIGKILL` go to that pid.

**Worker side.** Before connecting: the directory is owned by root and writable by nobody else, and the socket is owned by root. After connecting: `getpeereid()` says root. Otherwise retry every second. When the connection ends the worker exits and launchd (plan 3) starts a new one.

**Protocol.** No wire change. `Hello` still carries session id, uid and token; macOS uses the synthetic id `console-<uid>` and a fixed token constant, because a launchd-started process cannot be handed a per-launch secret. The code signature replaces the token.

## Decisions for Steve

Each is implemented as stated unless you change it before the task named.

1. **How the root broker runs in plan 2 (Task 10).** You start it by hand with `sudo` from the build tree, only for the live test, then stop it. This is a deliberate, temporary exception to spec 5: the build tree and Homebrew libraries are writable by your account and the broker is root. The alternative is no live test until plan 6's root-owned bundle.
2. **Worker identity is weaker than it will be (Tasks 6, 9).** The worker is signed ad hoc with the hardened runtime but with `disable-library-validation`, because its libraries are unsigned. A program running as your account that replaces one of those libraries is accepted as the worker, could show a false picture and would receive what the client types, including the unlock password. Closed by plan 6 (self-made certificate, root-owned bundle, library validation on). Accept this for test builds, or pull plan 6 signing forward.
3. **PAM service name `login`** (spec 4.1, "chosen and tested in step 2"). Same as Linux, so no new seam. On macOS 27 it is `pam_opendirectory` without `nullok`, so an account with an empty password cannot sign in; `checkpw` and `screensaver` allow empty passwords. Task 10 tests it live.
4. **No per-launch token and no wire bump (Task 6),** as described above.
5. **Socket directory `/private/var/run/farside` (Task 6).** `/private/var/run` is writable by group `daemon`; such a process could rename our directory. That can only cause a failure to start or connect: the broker binds through its held descriptor and the worker requires a root peer.
6. **A client waits 15 s for a capture worker, then is refused** with "the screen of this computer cannot be captured right now" (Task 4). Linux keeps waiting, unchanged.
7. **Only the console user is admitted, locked or not** (Task 4). The optional `/etc/farside/authentication.json` policy works as on Linux, on top of that.

---

### Task 1: Platform seams in the shared code

What in shared code does not build or would misbehave on macOS: `pthread_setname_np`, the `drdynvc` auto-open (on macOS, opening it before the client joined the channel leaves the manager stuck in INITIALIZED), `/proc/self/fd` (descriptor count and `pathInDirectory`), systemd calls, the signal name and `st_mtim`. Empties the boundary check's PENDING list.

**Built and tested:** Linux (Hal), unit and loopback. The Mac side arrives in Task 5. **Untested after this task:** the `drdynvc` change against anything but the loopback clients (Task 10 adds Sol's full suite and a real client against the Mac).

**Files:**
- Create: `src/platform/ServiceNotify.h`, `src/platform/linux/ServiceNotifyLinux.cpp`, `autotests/LocalPair.h`
- Modify: `src/platform/linux/PlatformPrimitives.h`, `src/platform/linux/platform.cmake`, `src/CMakeLists.txt`, `src/SystemdNotify.cpp`, `src/Server.cpp`, `src/RdpConnection.cpp`, `src/StallDetector.cpp`, `server/WorkerSocketBinding.h`, `server/BrokerAuthentication.cpp`, `scripts/check-platform-boundary.py`, `scripts/test_check_platform_boundary.py`, `autotests/CMakeLists.txt`
- Test: `autotests/PlatformPrimitivesTest.cpp` (rewritten), `autotests/WorkerSocketBindingTest.cpp`

**Interfaces:**
- Produces, in `namespace KRdp::Platform` (each platform's `PlatformPrimitives.h`): `int bindInDirectory(int listener, int directoryFd, const QByteArray &name)` (0 or an errno value; replaces `pathInDirectory`), `bool sameFileTimes(const struct stat &, const struct stat &)`, `const char *stallBacktraceSignalName()`, `void nameCurrentThread(const char *)`, `class DescriptorCounter { int count() const; }`.
- Produces: `std::chrono::microseconds serviceWatchdogPeriod(); bool serviceWatchdogPing();` in `src/platform/ServiceNotify.h`.
- Produces: `bool WorkerSocketBinding::serviceDirectoryAcceptable(const struct stat &, uid_t owner)` and `bool WorkerSocketBinding::Directory::openIf(const QString &socketPath, const std::function<bool(const struct stat &)> &acceptable, const QString &refusal, QString *error)`. `socketPathViaDescriptor()` is removed.
- Produces: `struct LocalPair { int server, client; explicit LocalPair(const QString &path); bool valid() const; }` in `autotests/LocalPair.h`.

- [ ] **Step 1: Write the failing tests**

`autotests/LocalPair.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>

#include <cstring>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/** A really connected (listen/accept) pair of AF_UNIX stream sockets, so the kernel records peer credentials. */
struct LocalPair {
    int server = -1;
    int client = -1;

    explicit LocalPair(const QString &path)
    {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray encoded = QFile::encodeName(path);
        if (encoded.size() >= qsizetype(sizeof(address.sun_path))) return;
        std::memcpy(address.sun_path, encoded.constData(), size_t(encoded.size()) + 1);
        const int listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0 && ::listen(listener, 1) == 0) {
            client = ::socket(AF_UNIX, SOCK_STREAM, 0);
            if (::connect(client, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0) {
                server = ::accept(listener, nullptr, nullptr);
            }
        }
        ::close(listener);
    }
    bool valid() const { return server >= 0 && client >= 0; }
};
```

Replace `autotests/PlatformPrimitivesTest.cpp` with:

`autotests/PlatformPrimitivesTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "LocalPair.h"
#include "PlatformPrimitives.h"

using namespace KRdp;

class PlatformPrimitivesTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void secureZeroClearsTheBuffer()
    {
        char secret[] = "hunter2";
        Platform::secureZero(secret, sizeof(secret));
        for (const char c : secret) {
            QCOMPARE(c, '\0');
        }
    }

    void peerOfALocalPairIsUs()
    {
        // A listen/connect pair: macOS records no peer credentials for socketpair().
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = Platform::peerUserId(pair.server);
        ::close(pair.server);
        ::close(pair.client);
        QVERIFY(peer);
        QCOMPARE(*peer, uint32_t(::getuid()));
    }

    void invalidSocketHasNoPeer()
    {
        QVERIFY(!Platform::peerUserId(-1));
    }

    void listenerSocketIsNonBlockingAndCloseOnExec()
    {
        const int fd = Platform::listenerSocket();
        QVERIFY(fd >= 0);
        QVERIFY(::fcntl(fd, F_GETFL) & O_NONBLOCK);
        QVERIFY(::fcntl(fd, F_GETFD) & FD_CLOEXEC);
        ::close(fd);
    }

    void bindsInTheHeldDirectoryNotAtItsPath()
    {
        QTemporaryDir base;
        const QByteArray held = QFile::encodeName(base.filePath(QStringLiteral("held")));
        const QByteArray moved = QFile::encodeName(base.filePath(QStringLiteral("moved")));
        QCOMPARE(::mkdir(held.constData(), 0700), 0);
        const int directory = ::open(held.constData(), O_RDONLY | O_DIRECTORY);
        QVERIFY(directory >= 0);
        QCOMPARE(::rename(held.constData(), moved.constData()), 0);
        QCOMPARE(::mkdir(held.constData(), 0700), 0); // a decoy at the old path
        const int listener = Platform::listenerSocket();
        QVERIFY(listener >= 0);
        QCOMPARE(Platform::bindInDirectory(listener, directory, "worker"), 0);
        struct stat info{};
        QCOMPARE(::lstat(QByteArray(moved + "/worker").constData(), &info), 0);
        QVERIFY(S_ISSOCK(info.st_mode));
        QVERIFY(::lstat(QByteArray(held + "/worker").constData(), &info) != 0);

        const int second = Platform::listenerSocket();
        QCOMPARE(Platform::bindInDirectory(second, directory, "worker"), EADDRINUSE);
        QCOMPARE(Platform::bindInDirectory(second, directory, "a/b"), ENAMETOOLONG);
        QCOMPARE(Platform::bindInDirectory(second, directory, QByteArray(200, 'x')), ENAMETOOLONG);
        ::close(second);
        ::close(listener);
        ::close(directory);
    }

    void countsOpenDescriptors()
    {
        const Platform::DescriptorCounter counter;
        const int before = counter.count();
        QVERIFY(before > 0);
        const int fd = ::open("/dev/null", O_RDONLY);
        QCOMPARE(counter.count(), before + 1);
        ::close(fd);
        QCOMPARE(counter.count(), before);
    }

    void stallSignalMatchesItsName()
    {
#ifdef Q_OS_LINUX
        QCOMPARE(Platform::stallBacktraceSignal(), SIGRTMIN + 5);
        QCOMPARE(QByteArray(Platform::stallBacktraceSignalName()), QByteArray("SIGRTMIN+5"));
#else
        QCOMPARE(Platform::stallBacktraceSignal(), SIGUSR2);
        QCOMPARE(QByteArray(Platform::stallBacktraceSignalName()), QByteArray("SIGUSR2"));
#endif
    }
};

QTEST_GUILESS_MAIN(PlatformPrimitivesTest)
#include "PlatformPrimitivesTest.moc"
```

Add to `autotests/WorkerSocketBindingTest.cpp`:

`autotests/WorkerSocketBindingTest.cpp`:

```diff
--- a/autotests/WorkerSocketBindingTest.cpp
+++ b/autotests/WorkerSocketBindingTest.cpp
@@ -48,6 +48,21 @@
         QVERIFY(WorkerSocketBinding::directoryAcceptable(dir, 1000, 1000)); // unprivileged broker: nothing to escalate
     }
 
+    void aServiceDirectoryIsOneOnlyItsOwnerCanChange()
+    {
+        struct stat dir{};
+        dir.st_mode = S_IFDIR | 0755;
+        dir.st_uid = 0;
+        QVERIFY(WorkerSocketBinding::serviceDirectoryAcceptable(dir, 0));
+        QVERIFY(!WorkerSocketBinding::serviceDirectoryAcceptable(dir, 501));
+        dir.st_mode = S_IFDIR | 0775;
+        QVERIFY(!WorkerSocketBinding::serviceDirectoryAcceptable(dir, 0)); // a group may replace the socket
+        dir.st_mode = S_IFDIR | 0757;
+        QVERIFY(!WorkerSocketBinding::serviceDirectoryAcceptable(dir, 0));
+        dir.st_mode = S_IFLNK | 0755;
+        QVERIFY(!WorkerSocketBinding::serviceDirectoryAcceptable(dir, 0));
+    }
+
     void tokenComparisonIsExactAndLengthChecked()
     {
         using WorkerSocketBinding::constantTimeEqual;
```

Replace `test_stale_pending_entry_fails` (it relies on the real PENDING list being non-empty):

`scripts/test_check_platform_boundary.py`:

```diff
--- a/scripts/test_check_platform_boundary.py
+++ b/scripts/test_check_platform_boundary.py
@@ -2,11 +2,15 @@
 # SPDX-FileCopyrightText: 2026 Steve Westers
 # SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
 """The boundary check must fail on planted leaks and pass on look-alikes."""
+import contextlib
+import importlib.util
+import io
 import subprocess
 import sys
 import tempfile
 import unittest
 from pathlib import Path
+from unittest import mock
 
 SCRIPT = Path(__file__).resolve().with_name("check-platform-boundary.py")
 
@@ -54,12 +58,18 @@
         self.assertEqual(code, 0, out)
 
     def test_stale_pending_entry_fails(self):
-        # Without --no-pending the real PENDING list applies, and nothing in an empty tree matches it.
+        # A pending entry that matches nothing must fail, whatever the real list holds today.
+        sys.dont_write_bytecode = True
+        spec = importlib.util.spec_from_file_location("boundary", SCRIPT)
+        module = importlib.util.module_from_spec(spec)
+        spec.loader.exec_module(module)
+        module.PENDING = {"src/Gone.cpp": ["/proc/"]}
+        output = io.StringIO()
         with tempfile.TemporaryDirectory() as directory:
-            result = subprocess.run([sys.executable, "-I", str(SCRIPT), "--root", directory],
-                                    capture_output=True, text=True)
-        self.assertEqual(result.returncode, 1)
-        self.assertIn("STALE PENDING ENTRY", result.stdout)
+            with mock.patch.object(sys, "argv", [str(SCRIPT), "--root", directory]), contextlib.redirect_stdout(output):
+                code = module.main()
+        self.assertEqual(code, 1)
+        self.assertIn("STALE PENDING ENTRY", output.getvalue())
 
 
 if __name__ == "__main__":
```

- [ ] **Step 2: Build and see the failure**

Build as in Common commands. Expected: compile errors, `'bindInDirectory' is not a member of 'KRdp::Platform'` and `serviceDirectoryAcceptable` undeclared.

- [ ] **Step 3: Add the Linux primitives and the service-notify seam**

`src/platform/linux/PlatformPrimitives.h`:

```diff
--- a/src/platform/linux/PlatformPrimitives.h
+++ b/src/platform/linux/PlatformPrimitives.h
@@ -6,13 +6,18 @@
 
 #include <QByteArray>
 
+#include <cerrno>
 #include <csignal>
 #include <cstddef>
 #include <cstdint>
 #include <optional>
 
+#include <dirent.h>
+#include <pthread.h>
 #include <string.h>
 #include <sys/socket.h>
+#include <sys/stat.h>
+#include <sys/un.h>
 
 namespace KRdp::Platform
 {
@@ -38,10 +43,26 @@
     return ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
 }
 
-/** A bindable path to \a name inside the directory held open as \a directoryFd. */
-inline QByteArray pathInDirectory(int directoryFd, const QByteArray &name)
+/**
+ * Binds \a listener to \a name inside the directory held by \a directoryFd, whatever has happened to the
+ * directory's path since it was opened. Returns 0 or an errno value.
+ */
+inline int bindInDirectory(int listener, int directoryFd, const QByteArray &name)
+{
+    const QByteArray path = QByteArray("/proc/self/fd/") + QByteArray::number(directoryFd) + '/' + name;
+    sockaddr_un address{};
+    address.sun_family = AF_UNIX;
+    if (name.isEmpty() || name.contains('/') || path.size() >= qsizetype(sizeof(address.sun_path))) {
+        return ENAMETOOLONG;
+    }
+    ::memcpy(address.sun_path, path.constData(), size_t(path.size()) + 1);
+    return ::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0 ? 0 : errno;
+}
+
+/** True when two stats of one file show the same modification and status-change times. */
+inline bool sameFileTimes(const struct stat &a, const struct stat &b)
 {
-    return "/proc/self/fd/" + QByteArray::number(directoryFd) + "/" + name;
+    return a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec && a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
 }
 
 /** The signal that makes a blocked main thread print its backtrace. */
@@ -49,4 +70,49 @@
 {
     return SIGRTMIN + 5;
 }
+
+inline const char *stallBacktraceSignalName()
+{
+    return "SIGRTMIN+5";
+}
+
+inline void nameCurrentThread(const char *name)
+{
+    ::pthread_setname_np(::pthread_self(), name);
+}
+
+/** Open file descriptors of this process. */
+class DescriptorCounter
+{
+public:
+    DescriptorCounter()
+        : m_directory(::opendir("/proc/self/fd")) // kept open: it cannot be opened at EMFILE
+    {
+    }
+    ~DescriptorCounter()
+    {
+        if (m_directory) {
+            ::closedir(m_directory);
+        }
+    }
+    DescriptorCounter(const DescriptorCounter &) = delete;
+    DescriptorCounter &operator=(const DescriptorCounter &) = delete;
+
+    /** -1 when unknown. */
+    int count() const
+    {
+        if (!m_directory) {
+            return -1;
+        }
+        ::rewinddir(m_directory);
+        int entries = 0;
+        while (::readdir(m_directory)) {
+            ++entries;
+        }
+        return entries - 3; // ".", ".." and the directory stream itself
+    }
+
+private:
+    DIR *m_directory = nullptr;
+};
 }
```

`src/platform/ServiceNotify.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <chrono>

namespace KRdp::Platform
{
/** The service manager's watchdog period for this process, or zero when none is armed. */
std::chrono::microseconds serviceWatchdogPeriod();
/** One keep-alive to the service manager. False when it could not be sent. */
bool serviceWatchdogPing();
}
```

`src/platform/linux/ServiceNotifyLinux.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../ServiceNotify.h"

#ifdef KRDP_HAVE_SYSTEMD
#include <systemd/sd-daemon.h>
#endif

#include <cstdint>

namespace KRdp::Platform
{
std::chrono::microseconds serviceWatchdogPeriod()
{
#ifdef KRDP_HAVE_SYSTEMD
    uint64_t usec = 0;
    // 0: keep the variables, so later checks and child processes still see them.
    if (sd_watchdog_enabled(0, &usec) > 0 && usec > 0) {
        return std::chrono::microseconds(static_cast<std::chrono::microseconds::rep>(usec));
    }
#endif
    return std::chrono::microseconds::zero();
}

bool serviceWatchdogPing()
{
#ifdef KRDP_HAVE_SYSTEMD
    return sd_notify(0, "WATCHDOG=1") > 0;
#else
    return false;
#endif
}
}
```

`src/SystemdNotify.cpp`:

```diff
--- a/src/SystemdNotify.cpp
+++ b/src/SystemdNotify.cpp
@@ -3,9 +3,7 @@
 
 #include "SystemdNotify.h"
 
-#ifdef KRDP_HAVE_SYSTEMD
-#include <systemd/sd-daemon.h>
-#endif
+#include "platform/ServiceNotify.h"
 
 #include <algorithm>
 
@@ -20,14 +18,7 @@
 
 std::chrono::microseconds SystemdNotify::watchdogPeriod()
 {
-#ifdef KRDP_HAVE_SYSTEMD
-    uint64_t usec = 0;
-    // 0: keep the variables, so later checks and child processes still see them.
-    if (sd_watchdog_enabled(0, &usec) > 0 && usec > 0) {
-        return std::chrono::microseconds(static_cast<std::chrono::microseconds::rep>(usec));
-    }
-#endif
-    return std::chrono::microseconds::zero();
+    return Platform::serviceWatchdogPeriod();
 }
 
 std::chrono::milliseconds SystemdNotify::pingInterval(std::chrono::microseconds period)
@@ -39,14 +30,10 @@
 
 bool SystemdNotify::ping()
 {
-#ifdef KRDP_HAVE_SYSTEMD
     if (watchdogPeriod() == std::chrono::microseconds::zero()) {
         return false;
     }
-    return sd_notify(0, "WATCHDOG=1") > 0;
-#else
-    return false;
-#endif
+    return Platform::serviceWatchdogPing();
 }
 
 bool SystemdNotify::start()
```

`src/platform/linux/platform.cmake`:

```diff
--- a/src/platform/linux/platform.cmake
+++ b/src/platform/linux/platform.cmake
@@ -26,8 +26,14 @@
     ${CMAKE_CURRENT_LIST_DIR}/PipeWireAudioPlayback.cpp
     ${CMAKE_CURRENT_LIST_DIR}/MediaEndpointsLinux.cpp
     ${CMAKE_CURRENT_LIST_DIR}/CameraAvailabilityLinux.cpp
+    ${CMAKE_CURRENT_LIST_DIR}/ServiceNotifyLinux.cpp
 )
 
+if(Systemd_FOUND)
+    target_link_libraries(KRdp PRIVATE Systemd::systemd)
+    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/ServiceNotifyLinux.cpp PROPERTIES COMPILE_DEFINITIONS KRDP_HAVE_SYSTEMD)
+endif()
+
 target_link_libraries(KRdp PUBLIC
     Qt::DBus
     Qt::WaylandClient
```

`src/CMakeLists.txt`:

```diff
--- a/src/CMakeLists.txt
+++ b/src/CMakeLists.txt
@@ -70,10 +70,6 @@
 # OPT-055 K6: the tree is -fno-exceptions. These two translation units catch or read exceptions
 # (a failed pthread_create, an exception that reached std::terminate), so they keep them.
 set_source_files_properties(TerminateHandler.cpp SafeThread.cpp PROPERTIES COMPILE_OPTIONS -fexceptions)
-if(Systemd_FOUND)
-    target_link_libraries(KRdp PRIVATE Systemd::systemd)
-    set_source_files_properties(SystemdNotify.cpp PROPERTIES COMPILE_DEFINITIONS KRDP_HAVE_SYSTEMD)
-endif()
 
 ecm_qt_declare_logging_category(KRdp
     HEADER krdp_logging.h
```

`autotests/CMakeLists.txt`:

```diff
--- a/autotests/CMakeLists.txt
+++ b/autotests/CMakeLists.txt
@@ -1248,7 +1248,8 @@
 
 # --- OPT-055 K6: krdp safety net ---
 set(_krdp_k6_src ${CMAKE_SOURCE_DIR}/src)
-add_executable(SystemdNotifyTest SystemdNotifyTest.cpp ${_krdp_k6_src}/SystemdNotify.cpp)
+add_executable(SystemdNotifyTest SystemdNotifyTest.cpp ${_krdp_k6_src}/SystemdNotify.cpp
+    ${_krdp_k6_src}/platform/linux/ServiceNotifyLinux.cpp)
 target_include_directories(SystemdNotifyTest PRIVATE ${_krdp_k6_src} ${CMAKE_BINARY_DIR}/src)
 target_link_libraries(SystemdNotifyTest PRIVATE Qt6::Test Qt6::Core)
 if(Systemd_FOUND)
@@ -1280,6 +1281,7 @@
 add_test(NAME SafeThreadTest COMMAND SafeThreadTest)
 # T-K6e helper (run only in a transient unit on Sol): the daemon wiring plus an optional forced stall.
 add_executable(SystemdWatchdogProbe SystemdWatchdogProbe.cpp ${_krdp_k6_src}/SystemdNotify.cpp
+    ${_krdp_k6_src}/platform/linux/ServiceNotifyLinux.cpp
     ${_krdp_k6_src}/StallDetector.cpp ${_krdp_k6_src}/TerminateHandler.cpp)
 target_include_directories(SystemdWatchdogProbe PRIVATE ${_krdp_k6_src} ${CMAKE_BINARY_DIR}/src)
 target_link_libraries(SystemdWatchdogProbe PRIVATE Qt6::Core)
```

- [ ] **Step 4: Use the primitives in shared code**

`src/Server.cpp`:

```diff
--- a/src/Server.cpp
+++ b/src/Server.cpp
@@ -7,7 +7,6 @@
 
 #include <atomic>
 #include <chrono>
-#include <dirent.h>
 #include <fcntl.h>
 #include <netinet/in.h>
 #include <sys/resource.h>
@@ -18,6 +17,8 @@
 #include <unordered_map>
 #include <vector>
 
+#include "PlatformPrimitives.h"
+
 #include <QCoreApplication>
 #include <QSocketNotifier>
 #include <QTimer>
@@ -84,7 +85,7 @@
             watchDuplicate = -1;
         }
     }
-    DIR *fdDir = nullptr; // kept open: /proc/self/fd cannot be opened at EMFILE
+    Platform::DescriptorCounter descriptors;
 
     void endAcceptEpisode()
     {
@@ -122,19 +123,6 @@
 constexpr std::chrono::seconds kAcceptBackoffReset = std::chrono::seconds(60);
 constexpr std::chrono::minutes kPressureWarningInterval = std::chrono::minutes(10);
 
-int openFileDescriptorCount(DIR *dir)
-{
-    if (!dir) {
-        return -1;
-    }
-    ::rewinddir(dir);
-    int count = 0;
-    while (::readdir(dir)) {
-        ++count;
-    }
-    return count - 3; // ".", ".." and the directory stream itself
-}
-
 rlim_t softFileLimit()
 {
     rlimit limit{};
@@ -149,7 +137,6 @@
     winpr_InitializeSSL(WINPR_SSL_INIT_DEFAULT);
     WTSRegisterWtsApiFunctionTable(FreeRDP_InitWtsApi());
 
-    d->fdDir = ::opendir("/proc/self/fd");
     d->acceptRetry.setSingleShot(true);
     connect(&d->acceptRetry, &QTimer::timeout, this, [this]() {
         d->acceptResumed = true;
@@ -182,7 +169,7 @@
         // K3.2: warn once per interval when descriptors run short.
         const rlim_t limit = softFileLimit();
         if (limit != RLIM_INFINITY && limit > 0) {
-            const int open = openFileDescriptorCount(d->fdDir);
+            const int open = d->descriptors.count();
             if (open >= 0 && qulonglong(open) * 10 >= qulonglong(limit) * 8 && (!d->pressureWarned || now - d->lastPressureWarning >= kPressureWarningInterval)) {
                 d->pressureWarned = true;
                 d->lastPressureWarning = now;
@@ -201,7 +188,7 @@
         // error this is not EMFILE: Qt 6 reports a stale error after draining
         // the backlog that followed an earlier one, and pauses again. Resume
         // soon and silently; an open episode is over.
-        const int openFds = openFileDescriptorCount(d->fdDir);
+        const int openFds = d->descriptors.count();
         const rlim_t limit = softFileLimit();
         const bool headroom = openFds >= 0 && limit != RLIM_INFINITY && qulonglong(openFds) + 4 <= qulonglong(limit);
         if (d->acceptedSinceError > 0 && headroom) {
@@ -246,7 +233,7 @@
         // Cheap when descriptors are available. A failing accept needs one
         // free descriptor for the connection (Qt's reserved spare is not ours
         // to count on).
-        const int openFds = openFileDescriptorCount(d->fdDir);
+        const int openFds = d->descriptors.count();
         const rlim_t limit = softFileLimit();
         if (openFds < 0 || limit == RLIM_INFINITY || qulonglong(openFds) + 2 <= qulonglong(limit)) {
             return;
@@ -289,10 +276,6 @@
     StallPhase stallPhase("~Server");
     stop();
     d->acceptRetry.stop();
-    if (d->fdDir) {
-        ::closedir(d->fdDir);
-        d->fdDir = nullptr;
-    }
     // Join every session first: each one hands its playback endpoint to the
     // background stop queue on close (AUD-D1). Then let those jobs restore
     // the host's default sink before the process can exit.
```

`src/RdpConnection.cpp`:

```diff
--- a/src/RdpConnection.cpp
+++ b/src/RdpConnection.cpp
@@ -66,6 +66,7 @@
 #include "VideoStream.h"
 
 #include <KUser>
+#include "PlatformPrimitives.h"
 #include <QScopeGuard>
 #include "SafeThread.h"
 #include "StallPhase.h"
@@ -1501,13 +1502,23 @@
         return;
     }
     fail.dismiss();
-    pthread_setname_np(d->thread.native_handle(), "krdp_session");
+}
+
+/**
+ * Services the channel manager. drdynvc is opened only once the client has joined it: an earlier automatic open
+ * leaves the manager in INITIALIZED without ever sending the capability request (seen on macOS).
+ */
+static BOOL checkChannelManager(HANDLE manager)
+{
+    return WTSVirtualChannelManagerCheckFileDescriptorEx(manager, WTSVirtualChannelManagerIsChannelJoined(manager, DRDYNVC_SVC_CHANNEL_NAME));
 }
 
 void RdpConnection::run(std::stop_token stopToken)
 {
     auto context = reinterpret_cast<PeerContext *>(d->peer->context);
     auto channelEvent = WTSVirtualChannelManagerGetEventHandle(context->virtualChannelManager);
+    // macOS can only name the calling thread, so the session thread names itself.
+    Platform::nameCurrentThread("krdp_session");
 
     d->sessionThreadId.store(std::this_thread::get_id());
     setState(State::Running);
@@ -1548,7 +1559,7 @@
         // Its channel PDUs never got past the gate, so there is nothing to
         // read; only the channel manager's own queue is still serviced.
         if (!d->authenticated.load()) {
-            if (WaitForSingleObject(channelEvent, 0) == WAIT_OBJECT_0 && WTSVirtualChannelManagerCheckFileDescriptor(context->virtualChannelManager) != TRUE) {
+            if (WaitForSingleObject(channelEvent, 0) == WAIT_OBJECT_0 && checkChannelManager(context->virtualChannelManager) != TRUE) {
                 qCWarning(KRDP) << "Unable to check Virtual Channel Manager file descriptor, closing connection";
                 break;
             }
@@ -1573,7 +1584,7 @@
             }
         }
 
-        if (WaitForSingleObject(channelEvent, 0) == WAIT_OBJECT_0 && WTSVirtualChannelManagerCheckFileDescriptor(context->virtualChannelManager) != TRUE) {
+        if (WaitForSingleObject(channelEvent, 0) == WAIT_OBJECT_0 && checkChannelManager(context->virtualChannelManager) != TRUE) {
             qCWarning(KRDP) << "Unable to check Virtual Channel Manager file descriptor, closing connection";
             break;
         }
```

`src/StallDetector.cpp`:

```diff
--- a/src/StallDetector.cpp
+++ b/src/StallDetector.cpp
@@ -92,7 +92,7 @@
         mine.sa_flags = SA_RESTART;
         m_signalInstalled = ::sigaction(backtraceSignal(), &mine, nullptr) == 0;
     } else {
-        qWarning() << "main-thread stall detector: SIGRTMIN+5 already has a handler; backtraces disabled";
+        qWarning().nospace() << "main-thread stall detector: " << Platform::stallBacktraceSignalName() << " already has a handler; backtraces disabled";
     }
     g_backtraceFd.store(m_config.backtraceFd);
 
```

`server/WorkerSocketBinding.h`:

```diff
--- a/server/WorkerSocketBinding.h
+++ b/server/WorkerSocketBinding.h
@@ -16,6 +16,8 @@
 #include <QFile>
 #include <QString>
 
+#include <functional>
+
 #include "PlatformPrimitives.h"
 #include "SafeTreeRemoval.h"
 
@@ -39,6 +41,13 @@
     return info.st_uid == workerUid && (info.st_mode & 077) == 0;
 }
 
+/// A directory a system service owns and serves a socket from (macOS): it belongs to \a owner and nobody else may
+/// create, remove or rename entries in it.
+inline bool serviceDirectoryAcceptable(const struct stat &info, uid_t owner)
+{
+    return S_ISDIR(info.st_mode) && info.st_uid == owner && (info.st_mode & 022) == 0;
+}
+
 /// Constant-time equality of two byte strings (the worker token). Lengths are not secret (the token is fixed size).
 inline bool constantTimeEqual(const QByteArray &a, const QByteArray &b)
 {
@@ -55,6 +64,17 @@
     /// Opens the parent of \a socketPath without following a final link and verifies it. False with \a error set otherwise.
     bool open(const QString &socketPath, uid_t workerUid, QString *error)
     {
+        return openIf(socketPath,
+                      [workerUid](const struct stat &info) {
+                          return directoryAcceptable(info, ::geteuid(), workerUid);
+                      },
+                      QStringLiteral("the worker socket directory is not private to the worker's user"),
+                      error);
+    }
+
+    /// open() with another ownership rule; \a refusal is the error text when \a acceptable says no.
+    bool openIf(const QString &socketPath, const std::function<bool(const struct stat &)> &acceptable, const QString &refusal, QString *error)
+    {
         close();
         const QByteArray encoded = QFile::encodeName(socketPath);
         const qsizetype slash = encoded.lastIndexOf('/');
@@ -64,7 +84,7 @@
         m_fd = SafeTreeRemoval::Fd(::open(encoded.left(slash).constData(), SafeTreeRemoval::DirFlags));
         struct stat info{};
         if (!m_fd.valid() || ::fstat(m_fd, &info) != 0) return fail(error, QStringLiteral("cannot open the worker socket directory"));
-        if (!directoryAcceptable(info, ::geteuid(), workerUid)) return fail(error, QStringLiteral("the worker socket directory is not private to the worker's user"));
+        if (!acceptable(info)) return fail(error, refusal);
         return true;
     }
 
@@ -72,9 +92,6 @@
     int fd() const { return m_fd; }
     const QByteArray &name() const { return m_name; }
 
-    /// The directory reached through the descriptor, whatever happened to its path since it was opened.
-    QByteArray socketPathViaDescriptor() const { return Platform::pathInDirectory(int(m_fd), m_name); }
-
     /// Removes a previous entry of that name (never following a link). Not an error when nothing is there.
     bool removeStale() const
     {
@@ -95,22 +112,15 @@
             fail(error, QStringLiteral("cannot remove the previous worker socket"));
             return -1;
         }
-        const QByteArray path = socketPathViaDescriptor();
-        sockaddr_un address{};
-        address.sun_family = AF_UNIX;
-        if (path.size() >= qsizetype(sizeof(address.sun_path))) {
-            fail(error, QStringLiteral("worker socket name too long"));
-            return -1;
-        }
-        std::memcpy(address.sun_path, path.constData(), size_t(path.size()) + 1);
         const int listener = Platform::listenerSocket();
         if (listener < 0) {
             fail(error, QStringLiteral("cannot create the worker socket"));
             return -1;
         }
         struct stat bound{};
-        bool ok = ::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0;
-        const int bindError = errno;
+        // Bound through the held descriptor (per platform), never through the directory's path.
+        const int bindError = Platform::bindInDirectory(listener, int(m_fd), m_name);
+        bool ok = bindError == 0;
         if (ok) {
             // From here a socket file of ours exists: remember which one so every failure (and close()) removes only that.
             ok = ::fstatat(m_fd, m_name.constData(), &bound, AT_SYMLINK_NOFOLLOW) == 0 && S_ISSOCK(bound.st_mode);
```

`server/BrokerAuthentication.cpp`:

```diff
--- a/server/BrokerAuthentication.cpp
+++ b/server/BrokerAuthentication.cpp
@@ -2,6 +2,7 @@
 // SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
 #include "BrokerAuthentication.h"
 #include <Server.h>
+#include "PlatformPrimitives.h"
 #include <QFile>
 #include <QJsonArray>
 #include <QJsonDocument>
@@ -175,9 +176,7 @@
     }
     struct stat after{};
     if (::fstat(fd, &after) || after.st_size != before.st_size || after.st_uid != before.st_uid
-        || after.st_mode != before.st_mode || after.st_mtim.tv_sec != before.st_mtim.tv_sec
-        || after.st_mtim.tv_nsec != before.st_mtim.tv_nsec || after.st_ctim.tv_sec != before.st_ctim.tv_sec
-        || after.st_ctim.tv_nsec != before.st_ctim.tv_nsec) return failed();
+        || after.st_mode != before.st_mode || !Platform::sameFileTimes(after, before)) return failed();
     auto result = parse(contents, resolveAccount);
     if (result.policy) result.document = contents;
     return result;
```

`scripts/check-platform-boundary.py`:

```diff
--- a/scripts/check-platform-boundary.py
+++ b/scripts/check-platform-boundary.py
@@ -31,12 +31,7 @@
 TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
 
 # Known uses that are allowed for now. An entry that no longer matches anything is an error, so the list only shrinks.
-PENDING = {
-    # plan 2: descriptor-pressure count; a platform without /proc reports "unknown".
-    "src/Server.cpp": ["/proc/"],
-    # plan 2: already guarded by KRDP_HAVE_SYSTEMD.
-    "src/SystemdNotify.cpp": ["systemd/sd-daemon.h"],
-}
+PENDING = {}
 
 
 def split(text):
```

- [ ] **Step 5: Run the Linux sets**

Expected: all pass, including `PlatformPrimitivesTest`, `WorkerSocketBindingTest`, `StallDetectorTest`, `SystemdNotifyTest`, `ServerAcceptRecoveryTest`, `RdpPreAuthLoopbackTest`, `VideoFlowLoopbackTest`; the check prints `platform boundary: clean (0 pending)`; `python3 -I scripts/test_check_platform_boundary.py` runs 6 tests, OK.

- [ ] **Step 6: Commit**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git add src server/WorkerSocketBinding.h server/BrokerAuthentication.cpp scripts autotests
git commit -m "Platform seams for thread name, descriptor count, bind-in-directory and service notify" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 2: Move the Linux-only leftovers out of shared places

**Built and tested:** Linux (Hal), unit and loopback. **Untested:** `RenderAccessTest` and `WorkerEndToEndTest` (daemon/gpu) run only in Task 10 on Sol.

**Files:**
- Move: `src/RenderNodes.h` to `src/platform/linux/RenderNodes.h` (its includers `server/RenderAccess.h`, `src/platform/linux/EncoderProbeLinux.cpp`, `autotests/RenderAccessTest.cpp` and `autotests/WorkerEndToEndTest.cpp` need no edit: the platform directory is on the include path)
- Create: `autotests/PipeWireCursorTest.cpp`
- Modify: `autotests/AbstractSessionHooksTest.cpp`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake`, `src/platform/MediaEndpoints.h`

**Interfaces:**
- Produces: `AbstractSessionHooksTest` no longer includes `PipeWireSession.h`; complete `MicrophoneSink` and `CameraSink` contracts, which Task 5's Mac stubs satisfy.

- [ ] **Step 1: Move the header**

```bash
cd /home/westers/dev/krdp/.work/macos-server
git mv src/RenderNodes.h src/platform/linux/RenderNodes.h
```

- [ ] **Step 2: Split the cursor test**

`autotests/PipeWireCursorTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Linux only: the conversion from KPipeWire's cursor to the platform-neutral CursorSample.
#include <QTest>

#include "PipeWireSession.h"

using namespace KRdp;

class PipeWireCursorTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void cursorConversionKeepsVisibility()
    {
        PipeWireCursor cursor;
        cursor.position = QPoint(3, 4);
        cursor.hotspot = QPoint(1, 2);
        // Generic lambdas: the stock KPipeWire cursor has no `visible`, and stays visible.
        bool expected = true;
        [&expected](auto &c) {
            if constexpr (requires { c.visible; }) {
                c.visible = false;
                expected = false;
            }
        }(cursor);
        const CursorSample sample = toCursorSample(cursor);
        QCOMPARE(sample.position, QPoint(3, 4));
        QCOMPARE(sample.hotspot, QPoint(1, 2));
        QCOMPARE(sample.visible, expected);
        QVERIFY(sample.texture.isNull());
        QVERIFY(CursorSample{}.visible);
    }
};

QTEST_GUILESS_MAIN(PipeWireCursorTest)
#include "PipeWireCursorTest.moc"
```

`autotests/AbstractSessionHooksTest.cpp`:

```diff
--- a/autotests/AbstractSessionHooksTest.cpp
+++ b/autotests/AbstractSessionHooksTest.cpp
@@ -5,7 +5,6 @@
 #include <QTest>
 
 #include "AbstractSession.h"
-#include "PipeWireSession.h"
 
 using namespace KRdp;
 
@@ -92,27 +91,6 @@
         QCOMPARE(session.calls, (QStringList{QStringLiteral("settings 0"), QStringLiteral("settings 1"), QStringLiteral("settings 0")}));
         QCOMPARE(session.encoderHardware(), std::optional<bool>(false));
     }
-
-    void cursorConversionKeepsVisibility()
-    {
-        PipeWireCursor cursor;
-        cursor.position = QPoint(3, 4);
-        cursor.hotspot = QPoint(1, 2);
-        // Generic lambdas: the stock KPipeWire cursor has no `visible`, and stays visible.
-        bool expected = true;
-        [&expected](auto &c) {
-            if constexpr (requires { c.visible; }) {
-                c.visible = false;
-                expected = false;
-            }
-        }(cursor);
-        const CursorSample sample = toCursorSample(cursor);
-        QCOMPARE(sample.position, QPoint(3, 4));
-        QCOMPARE(sample.hotspot, QPoint(1, 2));
-        QCOMPARE(sample.visible, expected);
-        QVERIFY(sample.texture.isNull());
-        QVERIFY(CursorSample{}.visible);
-    }
 };
 
 QTEST_GUILESS_MAIN(AbstractSessionHooksTest)
```

In `autotests/CMakeLists.txt`, directly after the `AbstractSessionHooksTest` block:

```cmake
add_executable(PipeWireCursorTest PipeWireCursorTest.cpp)
target_link_libraries(PipeWireCursorTest PRIVATE Qt6::Test Qt6::Core Qt6::Gui KRdp)
add_test(NAME PipeWireCursorTest COMMAND PipeWireCursorTest)
```

In `autotests/TestLabels.cmake`, add `PipeWireCursorTest` to `KRDP_TEST_LABEL_unit`.

- [ ] **Step 3: Complete the sink contracts (comments only)**

`src/platform/MediaEndpoints.h`:

```diff
--- a/src/platform/MediaEndpoints.h
+++ b/src/platform/MediaEndpoints.h
@@ -29,12 +29,19 @@
 class MicrophoneSink
 {
 public:
+    /** Starting until the host has set the source up, then Ready; Failed when it could not. */
     enum class State { Stopped, Starting, Ready, Failed };
     virtual ~MicrophoneSink() = default;
+    /** Publishes the source under \a id and returns without waiting for Ready. True also when already started. */
     virtual bool start(const QString &id) = 0;
+    /** Any thread. */
     virtual State state() const = 0;
     /** A host application is recording from the source. Any thread. */
     virtual bool consumerActive() const = 0;
+    /**
+     * 48 kHz stereo signed 16-bit little-endian PCM. Any thread; ignored until started. The queue is bounded
+     * (about half a second): when it is full the oldest audio is dropped.
+     */
     virtual void write(const QByteArray &pcm) = 0;
 };
 
@@ -43,15 +50,26 @@
 {
 public:
     virtual ~CameraSink() = default;
+    /**
+     * Publishes a source of \a width x \a height; true also when already started. False for a zero size or when
+     * \a loopbackDevice cannot be used, in which case error() says why.
+     */
     virtual bool start(const QString &id, uint32_t width, uint32_t height, uint32_t fps, const QString &loopbackDevice = {}) = 0;
-    /** Decode outside the real-time callback and retain only the newest frame, to keep latency bounded. */
+    /**
+     * Decode outside the real-time callback and retain only the newest frame, to keep latency bounded. A picture
+     * that does not decode, or has another size than start() was given, is dropped.
+     */
     virtual void writeMjpeg(const QByteArray &jpeg) = 0;
-    /** A local application has linked this source. The RDP session thread consumes this flag. */
+    /**
+     * A local application has linked this source, or reads the loopback device. The RDP session thread consumes
+     * this flag.
+     */
     virtual bool captureRequested() const = 0;
     /** The source exists on the host. Any thread. */
     virtual bool ready() const = 0;
     /** Startup or producer failure, read by the session thread. */
     virtual QString error() const = 0;
+    /** A host application is using the camera now. */
     virtual bool consumerActive() const = 0;
 };
 
```

- [ ] **Step 4: Run the Linux sets**

Expected: all pass; `PipeWireCursorTest` and `AbstractSessionHooksTest` both run under `unit`; boundary check clean.

- [ ] **Step 5: Commit**

```bash
git add -A src autotests
git commit -m "Move render-node and PipeWire cursor code to the Linux side; complete the sink contracts" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 3: The endpoint accepts a worker it did not launch

**Built and tested:** Linux (Hal), unit. **Untested:** `adopt()` with a macOS descriptor (Task 5 runs the same test on the Mac).

**Files:**
- Modify: `server/ConsoleWorkerEndpoint.h`, `server/ConsoleWorkerEndpoint.cpp`
- Test: `autotests/ConsoleWorkerEndpointTest.cpp`

**Interfaces:**
- Consumes: `LocalPair` (Task 1), `Platform::peerUserId(int)`.
- Produces: `bool ConsoleWorkerEndpoint::expect(const QString &launchName, const ConsoleHandoff::Target &target, const QByteArray &token, QString *error = nullptr)` and `bool ConsoleWorkerEndpoint::adopt(qintptr socketDescriptor)`. `adopt` owns the descriptor whether or not it succeeds.

- [ ] **Step 1: Write the failing tests**

`autotests/ConsoleWorkerEndpointTest.cpp`:

```diff
--- a/autotests/ConsoleWorkerEndpointTest.cpp
+++ b/autotests/ConsoleWorkerEndpointTest.cpp
@@ -9,6 +9,7 @@
 #include <unistd.h>
 
 #include "ConsoleWorkerEndpoint.h"
+#include "LocalPair.h"
 
 using namespace KRdp;
 
@@ -35,8 +36,52 @@
     void filePushRecordsCrossOnlyWhenThePolicyAllowsAndAreBounded();
     void hostPointerIsRelayedAfterReadyAndForgottenWithTheWorker();
     void hostPointerBeforeReadyOrMalformedFailsTheWorker();
+    void adoptsOnlyTheExpectedWorker();
+    void adoptRefusesAnotherUsersProcess();
 };
 
+void ConsoleWorkerEndpointTest::adoptsOnlyTheExpectedWorker()
+{
+    QTemporaryDir directory;
+    ConsoleWorkerEndpoint endpoint;
+    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
+    const QByteArray token(24, 'e');
+
+    LocalPair early(directory.filePath(QStringLiteral("a")));
+    QVERIFY(early.valid());
+    QVERIFY(!endpoint.adopt(early.server)); // nothing is expected: the descriptor is closed
+    char byte = 0;
+    QCOMPARE(::read(early.client, &byte, 1), ssize_t(0));
+
+    QVERIFY(endpoint.expect(QStringLiteral("launchd-1"), target, token));
+    QCOMPARE(endpoint.socketName(), QStringLiteral("launchd-1"));
+    LocalPair pair(directory.filePath(QStringLiteral("b")));
+    QVERIFY(endpoint.adopt(pair.server));
+    LocalPair second(directory.filePath(QStringLiteral("c")));
+    QVERIFY(!endpoint.adopt(second.server)); // one worker per launch
+    QLocalSocket worker;
+    QVERIFY(worker.setSocketDescriptor(pair.client));
+    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target.sessionId, target.uid, token}));
+    worker.flush();
+    QTRY_VERIFY(endpoint.authenticated());
+    ::close(early.client);
+    ::close(second.client);
+}
+
+void ConsoleWorkerEndpointTest::adoptRefusesAnotherUsersProcess()
+{
+    QTemporaryDir directory;
+    ConsoleWorkerEndpoint endpoint;
+    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid()) + 1};
+    QVERIFY(endpoint.expect(QStringLiteral("launchd-1"), target, QByteArray(24, 'e')));
+    QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
+    LocalPair pair(directory.filePath(QStringLiteral("a")));
+    QVERIFY(!endpoint.adopt(pair.server));
+    QCOMPARE(errors.size(), 0); // a stranger never ends the launch
+    QCOMPARE(endpoint.socketName(), QStringLiteral("launchd-1"));
+    ::close(pair.client);
+}
+
 void ConsoleWorkerEndpointTest::reportsWorkerFailures_data()
 {
     QTest::addColumn<bool>("ready");
```

- [ ] **Step 2: Build, expect failure**

Expected: `'class KRdp::ConsoleWorkerEndpoint' has no member named 'expect'`.

- [ ] **Step 3: Implement**

`server/ConsoleWorkerEndpoint.h`:

```diff
--- a/server/ConsoleWorkerEndpoint.h
+++ b/server/ConsoleWorkerEndpoint.h
@@ -48,6 +48,17 @@
     static constexpr qsizetype MaxEarlyReports = 64;
 
     bool listen(const QString &socketName, const ConsoleHandoff::Target &target, const QByteArray &token, QString *error = nullptr);
+    /**
+     * Wait for a worker the platform admits itself (macOS, where launchd starts it): no socket is created here.
+     * \a launchName is what socketName() reports for this launch. The worker still has to send a Hello with
+     * \a target's session id and uid and \a token.
+     */
+    bool expect(const QString &launchName, const ConsoleHandoff::Target &target, const QByteArray &token, QString *error = nullptr);
+    /**
+     * Take over a connected worker socket after expect(). The endpoint owns the descriptor from this call on,
+     * also when it returns false (no launch expected, a worker already attached, or another user's process).
+     */
+    bool adopt(qintptr socketDescriptor);
     void close();
     bool ready() const;
     bool authenticated() const;
@@ -232,6 +243,7 @@
     friend class ::ConsoleWorkerEndpointHardeningTest;
     quint64 requestClipboardKind(quint32 maxBytes, ConsoleWorkerWire::ClipboardKind kind);
     void acceptConnection();
+    void attachWorker(QLocalSocket *candidate);
     void readWorker();
     bool processRecords();
     void workerDisconnected();
```

`server/ConsoleWorkerEndpoint.cpp`:

```diff
--- a/server/ConsoleWorkerEndpoint.cpp
+++ b/server/ConsoleWorkerEndpoint.cpp
@@ -104,6 +104,50 @@
     return true;
 }
 
+bool ConsoleWorkerEndpoint::expect(const QString &launchName, const ConsoleHandoff::Target &target, const QByteArray &token, QString *error)
+{
+    close();
+    if (error) {
+        error->clear();
+    }
+    if (launchName.isEmpty() || !target.valid() || token.size() < 16) {
+        if (error) {
+            *error = QStringLiteral("invalid worker endpoint parameters");
+        }
+        return false;
+    }
+    m_socketName = launchName;
+    m_target = target;
+    m_token = token;
+    return true;
+}
+
+bool ConsoleWorkerEndpoint::adopt(qintptr socketDescriptor)
+{
+    auto *candidate = new QLocalSocket(this);
+    if (!candidate->setSocketDescriptor(socketDescriptor)) {
+        ::close(int(socketDescriptor));
+        delete candidate;
+        return false;
+    }
+    const auto peer = Platform::peerUserId(int(socketDescriptor));
+    if (!m_target.valid() || m_server->isListening() || m_worker || !peer || *peer != m_target.uid) {
+        candidate->abort();
+        candidate->deleteLater();
+        return false;
+    }
+    attachWorker(candidate);
+    return true;
+}
+
+void ConsoleWorkerEndpoint::attachWorker(QLocalSocket *candidate)
+{
+    m_worker = candidate;
+    connect(candidate, &QLocalSocket::readyRead, this, &ConsoleWorkerEndpoint::readWorker);
+    connect(candidate, &QLocalSocket::disconnected, this, &ConsoleWorkerEndpoint::workerDisconnected);
+    m_authenticationDeadline.start();
+}
+
 void ConsoleWorkerEndpoint::dropWorker()
 {
     m_pointerState = {}; m_pointerControl = {};
@@ -547,10 +591,7 @@
         Q_EMIT protocolError(QStringLiteral("worker peer credentials do not match the selected session"));
         return;
     }
-    m_worker = candidate;
-    connect(candidate, &QLocalSocket::readyRead, this, &ConsoleWorkerEndpoint::readWorker);
-    connect(candidate, &QLocalSocket::disconnected, this, &ConsoleWorkerEndpoint::workerDisconnected);
-    m_authenticationDeadline.start();
+    attachWorker(candidate);
 }
 
 void ConsoleWorkerEndpoint::readWorker()
```

- [ ] **Step 4: Run the Linux sets**

Expected: all pass, including `ConsoleWorkerEndpointTest` and `ConsoleWorkerEndpointHardeningTest`.

- [ ] **Step 5: Commit**

```bash
git add server/ConsoleWorkerEndpoint.h server/ConsoleWorkerEndpoint.cpp autotests/ConsoleWorkerEndpointTest.cpp
git commit -m "Let the worker endpoint adopt a connection admitted by the platform" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 4: Controller: awaited workers, owner-only admission, ready limit, feature switches

All four are off by default, so the Linux broker behaves as before.

**Built and tested:** Linux (Hal), unit and loopback. **Untested:** the capability record with features switched off has no unit test; Task 10 checks it with a real client.

**Files:**
- Modify: `server/ConsoleAdmission.h`, `server/ConsoleHostController.h`, `server/ConsoleHostController.cpp`
- Test: `autotests/ConsoleHostLifecycleTest.cpp`

**Interfaces:**
- Consumes: `ConsoleWorkerEndpoint::expect` (Task 3).
- Produces: `ConsoleHostController::WorkerLauncher::await`, a `std::function<bool(const ConsoleHandoff::Target &, ConsoleWorkerEndpoint &, QString *launchName, QString *error)>`; `struct ConsoleHostController::HostFeatures { bool devices, pointerCapture, replaceScreens, deskActivity, topology; }` (all true by default); `void setOwnerOnly(bool)`, `void setWorkerReadyLimit(int milliseconds)`, `void setHostFeatures(const HostFeatures &)`; `bool ConsoleAdmission::ownerOnly(const ConsoleHandoff::Target &, std::optional<quint32>)`.

- [ ] **Step 1: Write the failing tests**

`autotests/ConsoleHostLifecycleTest.cpp`:

```diff
--- a/autotests/ConsoleHostLifecycleTest.cpp
+++ b/autotests/ConsoleHostLifecycleTest.cpp
@@ -503,6 +503,142 @@
         QTRY_COMPARE(refused, (QList<RdpConnection *>{&visitor}));
     }
 
+    // The macOS rule: only the user on the console, locked or not, and nobody without one.
+    void ownerOnlyRefusesEveryoneButTheConsoleUser()
+    {
+        Server server;
+        ConsoleHostController host(&server, {}, {});
+        host.setOwnerOnly(true);
+        quint32 uid = 1001;
+        host.setUidResolver([&uid](RdpConnection *) -> std::optional<quint32> { return uid; });
+        QList<quint32> refused;
+        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
+
+        RdpConnection nobodySignedIn(&server, -1);
+        host.addClient(&nobodySignedIn);
+        Q_EMIT nobodySignedIn.stateChanged(RdpConnection::State::Streaming);
+        QTRY_COMPARE(refused.size(), 1);
+
+        host.setSeatSessions({user(QStringLiteral("3"), 1000, true)});
+        RdpConnection other(&server, -1);
+        host.addClient(&other);
+        Q_EMIT other.stateChanged(RdpConnection::State::Streaming);
+        QTRY_COMPARE(refused.size(), 2); // Linux would admit this user to a locked desktop
+
+        uid = 1000;
+        RdpConnection owner(&server, -1);
+        host.addClient(&owner);
+        const auto ownerId = host.m_clients.back()->id;
+        Q_EMIT owner.stateChanged(RdpConnection::State::Streaming);
+        QVERIFY(host.m_control.admitted(ownerId));
+
+        host.setSeatSessions({}); // signed out
+        QTRY_COMPARE(refused.size(), 3);
+        QCOMPARE(refused.last(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
+        QCOMPARE(host.refusalMessage(false), QStringLiteral("only the user who is signed in at this computer may connect, and someone has to be signed in"));
+        host.setOwnerOnly(false);
+        QCOMPARE(host.refusalMessage(false), QStringLiteral("this account may not use the physical console now: an unlocked desktop belongs to its own user"));
+        QCOMPARE(host.refusalMessage(true), QStringLiteral("the physical console now shows another account's unlocked desktop"));
+    }
+
+    // Never a black screen: without a ready worker the client is told, not left waiting.
+    void aClientIsRefusedWhenNoWorkerBecomesReady()
+    {
+        QTemporaryDir runtime;
+        Server server;
+        FakeLauncher launcher;
+        ConsoleHostController host(&server, launcher.functions(), runtime.path());
+        host.setWorkerReadyLimit(50);
+        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
+        QList<quint32> refused;
+        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
+        host.setSeatSessions({user(QStringLiteral("3"), Me)});
+        RdpConnection client(&server, -1);
+        host.addClient(&client);
+        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
+        QTRY_COMPARE(refused.size(), 1);
+        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_DENIED_CONNECTION));
+    }
+
+    void theNextClientGetsTheWholeReadyLimit()
+    {
+        QTemporaryDir runtime;
+        Server server;
+        FakeLauncher launcher;
+        ConsoleHostController host(&server, launcher.functions(), runtime.path());
+        host.setWorkerReadyLimit(600);
+        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
+        QList<quint32> refused;
+        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
+        host.setSeatSessions({user(QStringLiteral("3"), Me)});
+        RdpConnection first(&server, -1);
+        host.addClient(&first);
+        Q_EMIT first.stateChanged(RdpConnection::State::Streaming);
+        QTest::qWait(400);
+        host.removeClient(&first, 0);
+        RdpConnection second(&server, -1);
+        host.addClient(&second);
+        Q_EMIT second.stateChanged(RdpConnection::State::Streaming);
+        QTest::qWait(400); // past the first client's deadline
+        QVERIFY(refused.isEmpty());
+        QTRY_COMPARE(refused.size(), 1);
+    }
+
+    void aReadyWorkerEndsTheWait()
+    {
+        QTemporaryDir runtime;
+        Server server;
+        FakeLauncher launcher;
+        ConsoleHostController host(&server, launcher.functions(), runtime.path());
+        host.setWorkerReadyLimit(200);
+        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
+        QList<quint32> refused;
+        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
+        host.setSeatSessions({user(QStringLiteral("3"), Me)});
+        RdpConnection client(&server, -1);
+        host.addClient(&client);
+        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
+        QLocalSocket worker;
+        worker.connectToServer(launcher.launches.first().socket);
+        QVERIFY(worker.waitForConnected(1000));
+        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), Me, launcher.launches.first().token}));
+        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
+        QVERIFY(worker.waitForBytesWritten(1000));
+        QTRY_VERIFY(host.m_inputEnabled);
+        QTest::qWait(400);
+        QVERIFY(refused.isEmpty());
+    }
+
+    void aPlatformThatAwaitsItsWorkerGetsNoSocketDirectory()
+    {
+        QTemporaryDir runtime;
+        Server server;
+        QStringList awaited;
+        ConsoleHostController::WorkerLauncher launcher;
+        launcher.signal = [](const QString &, int) {};
+        launcher.await = [&awaited](const ConsoleHandoff::Target &target, ConsoleWorkerEndpoint &endpoint, QString *name, QString *error) {
+            *name = QStringLiteral("launchd-%1").arg(awaited.size() + 1);
+            awaited.append(*name);
+            return endpoint.expect(*name, target, QByteArray(24, 'm'), error);
+        };
+        ConsoleHostController host(&server, launcher, runtime.path());
+        host.setSeatSessions({user(QStringLiteral("3"), Me)});
+        QCOMPARE(awaited.size(), 1);
+        QVERIFY(QDir(runtime.path()).isEmpty());
+        host.workerExited(QStringLiteral("launchd-1"));
+        QTRY_COMPARE_WITH_TIMEOUT(awaited.size(), 2, 10000); // the usual back-off, then a new launch
+    }
+
+    void switchedOffFeaturesAreNotOffered()
+    {
+        Server server;
+        ConsoleHostController host(&server, {}, {});
+        host.m_deviceSessionForTest = true;
+        QVERIFY(host.deviceSessionAvailable());
+        host.setHostFeatures({false, false, false, false, false});
+        QVERIFY(!host.deviceSessionAvailable());
+    }
+
     void unadmittedClientReceivesNoConsoleContent()
     {
         Server server;
```

- [ ] **Step 2: Build, expect failure**

Expected: `no member named 'setOwnerOnly'`.

- [ ] **Step 3: Implement**

`server/ConsoleAdmission.h`:

```diff
--- a/server/ConsoleAdmission.h
+++ b/server/ConsoleAdmission.h
@@ -39,4 +39,13 @@
     }
     return false;
 }
+
+/**
+ * The stricter rule of a platform without a greeter or shared lock screen (macOS): only the user whose desktop
+ * is on the console, locked or not, and nobody while no one is signed in.
+ */
+inline bool ownerOnly(const ConsoleHandoff::Target &seat, std::optional<quint32> clientUid)
+{
+    return clientUid && seat.adapter == ConsoleSeat::Adapter::PhysicalUser && *clientUid == seat.uid;
+}
 }
```

`server/ConsoleHostController.h`:

```diff
--- a/server/ConsoleHostController.h
+++ b/server/ConsoleHostController.h
@@ -65,6 +65,20 @@
         std::function<bool(const ConsoleHandoff::Target &, const QString &socketName, const QByteArray &token, QString *error)> launch;
         /** Deliver `signal` (SIGTERM/SIGKILL) to the still-running launch `socketName`. */
         std::function<void(const QString &socketName, int signal)> signal;
+        /**
+         * Set by a platform whose service manager starts the worker (macOS launchd). The controller then creates
+         * no socket directory and never calls launch(): the platform prepares \a endpoint with expect(), hands it
+         * the worker's connection later, and names the launch in \a launchName for workerExited() and signal().
+         */
+        std::function<bool(const ConsoleHandoff::Target &, ConsoleWorkerEndpoint &endpoint, QString *launchName, QString *error)> await = {};
+    };
+    /** What this host offers beyond picture and input. Everything by default (Linux). */
+    struct HostFeatures {
+        bool devices = true; ///< sound, microphone, camera
+        bool pointerCapture = true;
+        bool replaceScreens = true; ///< temporary virtual outputs in place of the host's screens
+        bool deskActivity = true;
+        bool topology = true; ///< monitor arrangement queries and changes
     };
     /** PAM uid of an authenticated connection; injectable for tests. */
     using UidResolver = std::function<std::optional<quint32>(RdpConnection *)>;
@@ -95,6 +109,12 @@
     /** A launched worker process exited (reaped). The only event that ends a drain. */
     void workerExited(const QString &socketName);
     void setUidResolver(UidResolver resolver);
+    /** Only the console user may connect (ConsoleAdmission::ownerOnly). Set before clients connect. */
+    void setOwnerOnly(bool ownerOnly) { m_ownerOnly = ownerOnly; }
+    /** Refuse an admitted client when no capture worker is ready after this long; 0 (default) waits for ever. */
+    void setWorkerReadyLimit(int milliseconds);
+    /** Set before clients connect. */
+    void setHostFeatures(const HostFeatures &features) { m_features = features; }
     /** The monitor block of a connection (default: RdpConnection::clientDisplayInfo()); a test seam. */
     using DisplayInfoProvider = std::function<ClientDisplay::Info(RdpConnection *)>;
     void setDisplayInfoProvider(DisplayInfoProvider provider) { m_displayInfoOf = std::move(provider); }
@@ -237,7 +257,10 @@
     void clearPhysicalLease(const char *why);
     void enforceAdmission();
     bool admissible(const Client &client) const;
-    void evictClient(ConsoleControl::Id id, const QString &message);
+    void evictClient(ConsoleControl::Id id, const QString &message, quint32 errorInfo, const QString &code);
+    QString refusalMessage(bool seatChanged) const;
+    void armReadyDeadline();
+    void workerReadyDeadlineElapsed();
     void setWorkerActive(bool active);
     void removeClient(RdpConnection *connection, ConsoleControl::Id id = 0);
     void addClient(RdpConnection *connection);
@@ -344,6 +367,9 @@
     bool m_deferredStart = false;
     std::vector<std::unique_ptr<Client>> m_clients;
     bool m_inputEnabled = false;
+    bool m_ownerOnly = false;
+    HostFeatures m_features;
+    QTimer m_readyDeadline;
     /** OPT-058: whether camera/microphone can start (a ready logged-in desktop); the last state pushed. */
     bool deviceSessionAvailable() const;
     void publishDeviceAvailability();
```

`server/ConsoleHostController.cpp`:

```diff
--- a/server/ConsoleHostController.cpp
+++ b/server/ConsoleHostController.cpp
@@ -151,6 +151,9 @@
         qWarning().noquote() << "Console worker" << m_workerSocket << "ignored SIGTERM for" << KillDeadlineMs << "ms; sending SIGKILL";
         if (m_launchWorker.signal) m_launchWorker.signal(m_workerSocket, SIGKILL);
     });
+    m_readyDeadline.setSingleShot(true);
+    m_readyDeadline.setInterval(0);
+    connect(&m_readyDeadline, &QTimer::timeout, this, &ConsoleHostController::workerReadyDeadlineElapsed);
     m_leaseRefusalTimer.setSingleShot(true);
     m_leaseRefusalTimer.setInterval(10000);
     connect(&m_leaseRefusalTimer, &QTimer::timeout, this, &ConsoleHostController::leaseRefusalElapsed);
@@ -811,6 +814,9 @@
 bool ConsoleHostController::admissible(const Client &client) const
 {
     const auto seat = ConsoleHandoff::targetFor(m_sessions);
+    if (m_ownerOnly) {
+        return ConsoleAdmission::ownerOnly(seat, client.uid);
+    }
     const auto session = ConsoleSeat::find(m_sessions, seat.sessionId);
     return ConsoleAdmission::allowed(seat, session && session->locked, client.uid);
 }
@@ -824,11 +830,52 @@
         }
     }
     for (const auto id : evicted) {
-        evictClient(id, u"the physical console now shows another account's unlocked desktop"_s);
+        evictClient(id, refusalMessage(true), ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES, u"not-owner"_s);
+    }
+}
+
+QString ConsoleHostController::refusalMessage(bool seatChanged) const
+{
+    if (m_ownerOnly) {
+        return u"only the user who is signed in at this computer may connect, and someone has to be signed in"_s;
+    }
+    return seatChanged ? u"the physical console now shows another account's unlocked desktop"_s
+                       : u"this account may not use the physical console now: an unlocked desktop belongs to its own user"_s;
+}
+
+void ConsoleHostController::setWorkerReadyLimit(int milliseconds)
+{
+    m_readyDeadline.setInterval(milliseconds);
+}
+
+void ConsoleHostController::armReadyDeadline()
+{
+    if (m_readyDeadline.interval() <= 0 || m_inputEnabled || m_readyDeadline.isActive()) {
+        return;
+    }
+    const bool waiting = std::any_of(m_clients.cbegin(), m_clients.cend(), [this](const auto &client) { return m_control.admitted(client->id); });
+    if (waiting) {
+        m_readyDeadline.start();
+    }
+}
+
+void ConsoleHostController::workerReadyDeadlineElapsed()
+{
+    if (m_inputEnabled) {
+        return;
+    }
+    QList<ConsoleControl::Id> waiting;
+    for (const auto &client : m_clients) {
+        if (m_control.admitted(client->id)) {
+            waiting.append(client->id);
+        }
+    }
+    for (const auto id : waiting) {
+        evictClient(id, u"the screen of this computer cannot be captured right now"_s, ERRINFO_SERVER_DENIED_CONNECTION, u"unavailable"_s);
     }
 }
 
-void ConsoleHostController::evictClient(ConsoleControl::Id id, const QString &message)
+void ConsoleHostController::evictClient(ConsoleControl::Id id, const QString &message, quint32 errorInfo, const QString &code)
 {
     const auto found = std::find_if(m_clients.cbegin(), m_clients.cend(), [id](const auto &client) { return client->id == id; });
     if (found == m_clients.cend()) {
@@ -839,13 +886,13 @@
     if (connection) {
         if (connection->hasControlChannel()) {
             // Own client only: a readable reason in its UI. Never required.
-            connection->sendControlRecord(BrokerControlRecords::requestError(u"console"_s, u"not-owner"_s, message));
+            connection->sendControlRecord(BrokerControlRecords::requestError(u"console"_s, code, message));
         }
-        // The standard path every RDP client understands: disconnect with
-        // ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES. Queued: Server deletes the
+        // The standard path every RDP client understands: disconnect with an
+        // ERRINFO reason. Queued: Server deletes the
         // connection when it closes; never inside its own emission or our loops.
-        QMetaObject::invokeMethod(this, [this, connection] {
-            if (connection && m_refuse) m_refuse(connection, ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES);
+        QMetaObject::invokeMethod(this, [this, connection, errorInfo] {
+            if (connection && m_refuse) m_refuse(connection, errorInfo);
         }, Qt::QueuedConnection);
     }
     removeClient(connection.data(), id);
@@ -909,6 +956,17 @@
     finishTopologyQueries(u"capture-failed"_s);
     m_outputs = {}; // Never describe the prior greeter/user's outputs during handoff.
     QString error;
+    if (m_launchWorker.await) {
+        QString launchName;
+        if (!m_launchWorker.await(target, m_endpoint, &launchName, &error)) {
+            qWarning().noquote() << "Cannot wait for a console worker for session" << target.sessionId << ':' << error;
+            workerFailed();
+            return;
+        }
+        m_workerAlive = true;
+        m_workerSocket = launchName;
+        return;
+    }
     // One private directory per launch, mode 0700 and owned by the worker's
     // uid: no other local account can reach, pre-empt or replace the socket
     // (AUD-C-9). The endpoint additionally checks SO_PEERCRED and the token.
@@ -983,6 +1041,11 @@
         releaseInput();
     }
     m_inputEnabled = active;
+    if (active) {
+        m_readyDeadline.stop();
+    } else {
+        armReadyDeadline();
+    }
     for (const auto &client : m_clients) {
         client->session->setWorkerActive(active);
     }
@@ -1024,6 +1087,7 @@
 
 bool ConsoleHostController::deviceSessionAvailable() const
 {
+    if (!m_features.devices) return false;
     if (m_deviceSessionForTest) return *m_deviceSessionForTest;
     return m_inputEnabled && m_endpoint.ready() && m_endpoint.target().adapter == ConsoleSeat::Adapter::PhysicalUser;
 }
@@ -1224,11 +1288,12 @@
             if (self == m_clients.end()) return;
             (*self)->uid = m_uidOf(connection);
             if (!admissible(**self)) {
-                evictClient(id, u"this account may not use the physical console now: an unlocked desktop belongs to its own user"_s);
+                evictClient(id, refusalMessage(false), ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES, u"not-owner"_s);
                 return;
             }
             loadUserSettings(**self);
             m_control.admit(id);
+            armReadyDeadline();
             if (const auto shape = m_endpoint.cursorShape()) CursorTracker::apply(*connection->cursor(), *shape);
             syncControlState();
             sendLayouts();
@@ -1293,7 +1358,7 @@
     // RDP display information can arrive before authentication. Only this
     // connection's admitted identity/preferences may supply a policy; the
     // bridge transmits it only while bound to the current control generation.
-    if (!client.preferencesLoaded || !client.connection || !client.codec) return;
+    if (!m_features.replaceScreens || !client.preferencesLoaded || !client.connection || !client.codec) return;
     const auto uid = m_uidOf(client.connection);
     if (!uid || !*uid || (client.uid && client.uid != uid)) return;
     const auto &p = client.preferences;
@@ -2280,6 +2345,10 @@
         }
         m_control.remove(client->id);
     }
+    // Nobody is waiting for a picture any more: whoever connects next gets the whole ready limit.
+    if (std::none_of(m_clients.cbegin(), m_clients.cend(), [this](const auto &client) { return m_control.admitted(client->id); })) {
+        m_readyDeadline.stop();
+    }
     syncControlState();
     updateMedia();
     sendLayouts();
@@ -2326,15 +2395,17 @@
     client.capabilitiesSent = true;
     LayoutControl::ChannelCapabilities capabilities;
     capabilities.host = u"console"_s;
-    capabilities.pointerCaptureSync = true;
+    capabilities.pointerCaptureSync = m_features.pointerCapture;
     capabilities.layoutQuery = true; // `query`/`attach` describe the physical desktop; `apply` is refused
-    capabilities.topologyQuery = true;
+    capabilities.topologyQuery = m_features.topology;
     const auto capture = capturePolicy();
     const bool fullCapture = capture.mode != MonitorCapturePolicy::Mode::Primary && capture.mode != MonitorCapturePolicy::Mode::Specific;
     capabilities.topologyPreview = fullCapture && (m_experimentalPhysicalTopology || m_experimentalConsoleVirtual);
     capabilities.topologyApply = capabilities.topologyPreview;
-    capabilities.devices = CameraAvailability::capabilities(ConsoleDeviceCapabilities,
-        CameraAvailability::reason(m_server->cameraLoopbackDevice()));
+    if (m_features.devices) {
+        capabilities.devices = CameraAvailability::capabilities(ConsoleDeviceCapabilities,
+            CameraAvailability::reason(m_server->cameraLoopbackDevice()));
+    }
     if (capabilities.devices) {
         const bool available = deviceSessionAvailable();
         capabilities.devices->availabilityPush = true;
@@ -2348,11 +2419,13 @@
     capabilities.clipboard = BrokerControlRecords::clipboardCapabilities(m_clipboardDirection, m_clipboardFiles, m_clipboardFileCeiling);
     capabilities.stats = LayoutControl::StatsCapabilities{};
     // OPT-071: the physical desk exists on this route only. Old clients ignore the group and never subscribe.
-    capabilities.deskActivity = LayoutControl::DeskActivityCapabilities{true, DeskActivity::MaxRateHz, int(DeskActivity::IdleMs)};
+    if (m_features.deskActivity) {
+        capabilities.deskActivity = LayoutControl::DeskActivityCapabilities{true, DeskActivity::MaxRateHz, int(DeskActivity::IdleMs)};
+    }
     // OPT-060: advertised only when this connection's user allows Replace; the client still has to ask
     // with its monitor block. Old clients ignore the group and the `console-screens` records.
     const auto permission = ConsoleVirtualOutputPolicy::permissionOf(client.preferences.virtualMonitorPolicy.value_or(u"replace"_s));
-    if (permission == ConsoleVirtualOutputPolicy::Permission::Ask) {
+    if (m_features.replaceScreens && permission == ConsoleVirtualOutputPolicy::Permission::Ask) {
         capabilities.consoleScreens = LayoutControl::ConsoleScreensCapabilities{true, true, true, true, ConsoleVirtualOutputPolicy::MaxMappedScreens, true};
         client.screensAdvertised = true;
     }
```

- [ ] **Step 4: Run the Linux sets**

Expected: all pass, including `ConsoleHostControllerTest`, `ConsoleHostLifecycleTest` and `ConsoleRefusalLoopbackTest` with their existing strings.

- [ ] **Step 5: Commit**

```bash
git add server autotests/ConsoleHostLifecycleTest.cpp
git commit -m "Console broker: awaited workers, owner-only admission, ready limit and feature switches" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 5: The shared code builds and passes its tests on macOS

**Built and tested:** Mac (build and ctest), then Linux (Hal) unit and loopback. **Untested:** media, camera and clipboard paths (stubbed or unused on macOS). `ConsoleHostControllerTest` and `ConsoleHostLifecycleTest` are not built on macOS (D-Bus, camera and PipeWire assumptions), so controller behaviour is covered by the Linux tests and the live gate only.

**Files:**
- Create: `src/platform/mac/{platform.cmake,PlatformPrimitives.h,PlatformKeysym.h,EncoderProbeMac.cpp,LinkStatisticsMac.cpp,MediaEndpointsMac.cpp,CameraAvailabilityMac.cpp,ServiceNotifyMac.cpp}`, `server/mac/CMakeLists.txt`, `server/mac/UserConfigurationMac.cpp`, `autotests/MacTests.cmake`
- Modify: `CMakeLists.txt`, `src/CMakeLists.txt`, `server/CMakeLists.txt`, `examples/CMakeLists.txt`, `autotests/CMakeLists.txt`

**Interfaces:**
- Consumes: the seam signatures of Task 1; `src/platform/{LinkStatistics.h,MediaEndpoints.h}`, `src/CameraAvailability.h`, `server/UserConfiguration.h`.
- Produces: CMake targets `KRdp`, `krdpctl-probe`, `KRdpWorkerEndpoint`, `KRdpWorkerSession`, `KRdpHostTls`, `KRdpServerCertificate`, `KRdpBrokerAuthentication`, `KRdpBrokerUserSettings`, `KRdpConsoleHost`; `krdp_server_library(name sources...)` in `server/mac/`; `krdp_mac_test(name [SOURCES ...] [LINK ...])` in `MacTests.cmake`; `EncoderSupport::probe()` reporting H.264 and HEVC hardware with `renderNode` `"VideoToolbox"`.

- [ ] **Step 1: Gate the build for macOS**

`CMakeLists.txt`:

```diff
--- a/CMakeLists.txt
+++ b/CMakeLists.txt
@@ -36,33 +36,38 @@
 option(INSTALL_DIAGNOSTIC_PROBES "Install the krdp-*-probe diagnostic tools (they are always built)" OFF)
 option(KRDP_BUILD_SYSTEM_PACKAGE "Install layout of the farside-server system deb (set only by scripts/package-farside.sh)" OFF)
 
-find_package(Qt6 ${QT_MIN_VERSION} CONFIG REQUIRED Core Quick Gui Network DBus WaylandClient Qml)
-
-if (Qt6Gui_VERSION VERSION_GREATER_EQUAL "6.10.0")
-    find_package(Qt6GuiPrivate REQUIRED NO_MODULE)
+if(APPLE)
+    find_package(Qt6 ${QT_MIN_VERSION} CONFIG REQUIRED Core Gui Network)
+    find_package(KF6 ${KF6_MIN_VERSION} REQUIRED COMPONENTS Config CoreAddons)
+else()
+    find_package(Qt6 ${QT_MIN_VERSION} CONFIG REQUIRED Core Quick Gui Network DBus WaylandClient Qml)
+    if (Qt6Gui_VERSION VERSION_GREATER_EQUAL "6.10.0")
+        find_package(Qt6GuiPrivate REQUIRED NO_MODULE)
+    endif()
+    find_package(KF6 ${KF6_MIN_VERSION} REQUIRED COMPONENTS Config KCMUtils I18n CoreAddons GuiAddons GlobalAccel)
 endif()
 
-find_package(KF6 ${KF6_MIN_VERSION} REQUIRED COMPONENTS Config KCMUtils I18n CoreAddons GuiAddons GlobalAccel)
-
 find_package(FreeRDP 3.1 REQUIRED)
 find_package(WinPR 3.1 REQUIRED)
 find_package(FreeRDP-Server 3.1 REQUIRED)
-find_package(KPipeWire 5.27.80 REQUIRED)
-find_package(XKB REQUIRED)
+if(NOT APPLE)
+    find_package(KPipeWire 5.27.80 REQUIRED)
+    find_package(XKB REQUIRED)
+
+    find_package(Qt6Keychain CONFIG)
+    set_package_properties(Qt6Keychain PROPERTIES
+        DESCRIPTION "Provides support for secure credentials storage"
+        URL "https://github.com/frankosterfeld/qtkeychain"
+        TYPE REQUIRED)
 
-find_package(Qt6Keychain CONFIG)
-set_package_properties(Qt6Keychain PROPERTIES
-                                   DESCRIPTION "Provides support for secure credentials storage"
-                                   URL "https://github.com/frankosterfeld/qtkeychain"
-				   TYPE REQUIRED)
+    if(BUILD_PLASMA_SESSION)
+        find_package(PlasmaWaylandProtocols REQUIRED)
+    endif()
 
-if(BUILD_PLASMA_SESSION)
-    find_package(PlasmaWaylandProtocols REQUIRED)
+    find_package(Systemd 254 QUIET)
+    set_package_properties(Systemd PROPERTIES TYPE OPTIONAL PURPOSE "If available, used by KCM to integrate with systemd to enable/disable the service and show logs")
 endif()
 
-find_package(Systemd 254 QUIET)
-set_package_properties(Systemd PROPERTIES TYPE OPTIONAL PURPOSE "If available, used by KCM to integrate with systemd to enable/disable the service and show logs")
-
 # The system package keeps libKRdp and the private KPipeWire out of the public
 # library path: both are fork-private ABIs that must not shadow the distro's
 # libKPipeWire*.so.6 for other applications. Binaries reach them via RUNPATH.
@@ -91,9 +96,11 @@
                        TYPE REQUIRED
                        PURPOSE "Required for authentication"
                       )
-find_package(PkgConfig REQUIRED)
-pkg_check_modules(PipeWire REQUIRED IMPORTED_TARGET libpipewire-0.3)
-pkg_check_modules(AVCodec REQUIRED IMPORTED_TARGET libavcodec libavutil)
+if(NOT APPLE)
+    find_package(PkgConfig REQUIRED)
+    pkg_check_modules(PipeWire REQUIRED IMPORTED_TARGET libpipewire-0.3)
+    pkg_check_modules(AVCodec REQUIRED IMPORTED_TARGET libavcodec libavutil)
+endif()
 
 set(EXCLUDE_DEPRECATED_BEFORE_AND_AT 0 CACHE STRING "Control the range of deprecated API excluded from the build [default=0].")
 
```

`src/CMakeLists.txt`:

```diff
--- a/src/CMakeLists.txt
+++ b/src/CMakeLists.txt
@@ -117,4 +117,6 @@
 
 ecm_qt_install_logging_categories(EXPORT KRdp FILE farside.categories DESTINATION ${KDE_INSTALL_LOGGINGCATEGORIESDIR})
 
-add_subdirectory(kcm)
+if(NOT APPLE)
+    add_subdirectory(kcm)
+endif()
```

`server/CMakeLists.txt`:

```diff
--- a/server/CMakeLists.txt
+++ b/server/CMakeLists.txt
@@ -3,6 +3,12 @@
 
 add_definitions(-DTRANSLATION_DOMAIN=\"farside-server\")
 
+if(APPLE)
+    # The macOS broker and worker; the shared sources of this directory are compiled from there.
+    add_subdirectory(mac)
+    return()
+endif()
+
 add_library(KRdpBrokerHostSettings STATIC BrokerHostSettings.cpp)
 set_target_properties(KRdpBrokerHostSettings PROPERTIES POSITION_INDEPENDENT_CODE ON)
 target_include_directories(KRdpBrokerHostSettings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
```

`examples/CMakeLists.txt`:

```diff
--- a/examples/CMakeLists.txt
+++ b/examples/CMakeLists.txt
@@ -2,6 +2,9 @@
 # SPDX-License-Identifier: BSD-2-Clause
 
 add_subdirectory(krdpctl-probe)
+if(APPLE)
+    return()
+endif()
 add_subdirectory(avc444probe)
 
 if(BUILD_PLASMA_SESSION)
```

`autotests/CMakeLists.txt`:

```diff
--- a/autotests/CMakeLists.txt
+++ b/autotests/CMakeLists.txt
@@ -1,3 +1,9 @@
+if(APPLE)
+    include(MacTests.cmake)
+    include(TestLabels.cmake)
+    return()
+endif()
+
 add_executable(ClientQualityTest ClientQualityTest.cpp)
 target_include_directories(ClientQualityTest PRIVATE ${CMAKE_SOURCE_DIR}/src)
 target_link_libraries(ClientQualityTest PRIVATE Qt6::Test Qt6::Core)
```

`autotests/MacTests.cmake`:

```cmake
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# The tests built on macOS. Everything else in CMakeLists.txt needs Linux (--wrap, PipeWire, logind, D-Bus).

function(krdp_mac_test name)
    cmake_parse_arguments(T "" "" "SOURCES;LINK" ${ARGN})
    add_executable(${name} ${name}.cpp ${T_SOURCES})
    target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/server ${CMAKE_SOURCE_DIR}/server/mac ${CMAKE_BINARY_DIR}/src)
    target_include_directories(${name} SYSTEM PRIVATE ${FreeRDP_INCLUDE_DIR} ${WinPR_INCLUDE_DIR})
    target_link_libraries(${name} PRIVATE Qt6::Test Qt6::Core ${T_LINK})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 180)
endfunction()

foreach(name ClientQualityTest AdaptiveQualityTest CodecPolicyTest CodecSelectionTest PamConversationTest SessionCloseGateTest
        ConsoleHandoffTest EncoderSelectionTest LinkEvidenceTest SlowLinkReplayTest PlatformPrimitivesTest)
    krdp_mac_test(${name})
endforeach()
foreach(name KrdpctlV2Test DeviceControlTest CodecRequestTest VideoCodecHostTest VideoStreamCodecTest StatsRequestTest MediaEndpointsTest)
    krdp_mac_test(${name} LINK KRdp)
endforeach()
krdp_mac_test(LayoutControlTest SOURCES ${CMAKE_SOURCE_DIR}/src/LayoutControl.cpp)
krdp_mac_test(SafeThreadTest SOURCES ${CMAKE_SOURCE_DIR}/src/SafeThread.cpp)
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/SafeThread.cpp PROPERTIES COMPILE_OPTIONS -fexceptions)
krdp_mac_test(PasswordScrubTest LINK freerdp winpr)
krdp_mac_test(PreAuthChannelGateTest LINK KRdp freerdp winpr)
krdp_mac_test(ConnectionAdmissionTest LINK Qt6::Network)
krdp_mac_test(ConsoleWorkerWireTest LINK Qt6::Gui)
krdp_mac_test(ConsoleInputStateTest LINK Qt6::Gui)
krdp_mac_test(BrokerControlRecordsTest LINK Qt6::Gui KRdp)
krdp_mac_test(BrokerStartupChecksTest LINK KRdpHostTls Qt6::Network OpenSSL::Crypto)
krdp_mac_test(BrokerAuthenticationTest LINK KRdpBrokerAuthentication)
krdp_mac_test(ServerCertificateTest LINK KRdpServerCertificate freerdp winpr)
krdp_mac_test(ConsoleWorkerEndpointTest LINK KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
krdp_mac_test(WorkerSocketBindingTest LINK KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
krdp_mac_test(LinkStatisticsTest LINK KRdp Qt6::Network)

# A real libfreerdp client against the real Server on 127.0.0.1: TLS, channels (drdynvc), video, cursor.
if(TARGET krdpctl-probe)
    foreach(name RdpPreAuthLoopbackTest ServerConnectionAdmissionTest VideoFlowLoopbackTest CursorLoopbackTest)
        krdp_mac_test(${name} LINK KRdpWorkerEndpoint KRdp Qt6::Gui Qt6::Network)
        target_compile_definitions(${name} PRIVATE KRDPCTL_PROBE="$<TARGET_FILE:krdpctl-probe>")
        add_dependencies(${name} krdpctl-probe)
    endforeach()
endif()
```

`server/mac/CMakeLists.txt`:

```cmake
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# The macOS server. Shared server sources are compiled from the directory above.

set(SERVER ${CMAKE_SOURCE_DIR}/server)

function(krdp_server_library name)
    add_library(${name} STATIC ${ARGN})
    target_include_directories(${name} PUBLIC ${CMAKE_SOURCE_DIR}/server ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/src)
    target_include_directories(${name} SYSTEM PUBLIC ${FreeRDP_INCLUDE_DIR} ${WinPR_INCLUDE_DIR})
endfunction()

krdp_server_library(KRdpWorkerEndpoint ${SERVER}/ConsoleWorkerEndpoint.cpp)
target_link_libraries(KRdpWorkerEndpoint PUBLIC Qt6::Core Qt6::Gui Qt6::Network)
krdp_server_library(KRdpWorkerSession ${SERVER}/ConsoleWorkerSession.cpp ${SERVER}/WorkerCodecBridge.cpp)
target_link_libraries(KRdpWorkerSession PUBLIC KRdpWorkerEndpoint KRdp Qt6::Core Qt6::Gui)
krdp_server_library(KRdpHostTls ${SERVER}/VirtualHostTls.cpp)
target_link_libraries(KRdpHostTls PUBLIC Qt6::Core Qt6::Network OpenSSL::Crypto)
krdp_server_library(KRdpServerCertificate ${SERVER}/ServerCertificate.cpp)
target_link_libraries(KRdpServerCertificate PUBLIC Qt6::Core PRIVATE OpenSSL::Crypto)
krdp_server_library(KRdpBrokerAuthentication ${SERVER}/BrokerAuthentication.cpp ${SERVER}/BrokerAuthenticationAdmin.cpp)
target_link_libraries(KRdpBrokerAuthentication PUBLIC Qt6::Core KRdp PRIVATE OpenSSL::Crypto)
krdp_server_library(KRdpBrokerUserSettings ${SERVER}/BrokerUserSettings.cpp UserConfigurationMac.cpp)
target_link_libraries(KRdpBrokerUserSettings PUBLIC Qt6::Core)
krdp_server_library(KRdpConsoleHost ${SERVER}/ConsoleHostController.cpp)
target_link_libraries(KRdpConsoleHost PUBLIC KRdpWorkerSession KRdpBrokerUserSettings KRdp Qt6::Core Qt6::Gui Qt6::Network)
```

- [ ] **Step 2: Check Linux, then see the Mac fail**

Run the Linux sets: all pass. Then sync, configure and build on the Mac. Expected: `Farside has no platform layer for mac`.

- [ ] **Step 3: Write the macOS platform layer**

`src/platform/mac/platform.cmake`:

```cmake
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# macOS sources and frameworks of the KRdp target.

target_sources(KRdp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/EncoderProbeMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LinkStatisticsMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/MediaEndpointsMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/CameraAvailabilityMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ServiceNotifyMac.cpp
)

target_link_libraries(KRdp PRIVATE
    "-framework CoreFoundation"
    "-framework CoreMedia"
    "-framework VideoToolbox"
)
```

`src/platform/mac/PlatformPrimitives.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <fcntl.h>
#include <libproc.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <QByteArray>

namespace KRdp::Platform
{
inline void secureZero(void *data, size_t size)
{
    ::memset(data, 0, size);
    __asm__ __volatile__("" : : "r"(data) : "memory");
}
inline std::optional<uint32_t> peerUserId(int socket)
{
    uid_t uid = 0;
    gid_t gid = 0;
    if (::getpeereid(socket, &uid, &gid) != 0) return std::nullopt;
    return uint32_t(uid);
}
/** An AF_UNIX stream socket, non-blocking and close-on-exec, or -1. */
inline int listenerSocket()
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (::fcntl(fd, F_SETFD, FD_CLOEXEC) != 0 || ::fcntl(fd, F_SETFL, O_NONBLOCK) != 0) { ::close(fd); return -1; }
    return fd;
}
/**
 * Binds \a listener to \a name inside the directory held by \a directoryFd, whatever has happened to the
 * directory's path since it was opened. macOS has no bindat() and no per-descriptor path, so a short-lived
 * child changes into the descriptor and binds the relative name. Only async-signal-safe calls run in the
 * child. Returns 0 or an errno value.
 */
inline int bindInDirectory(int listener, int directoryFd, const QByteArray &name)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (name.isEmpty() || name.contains('/') || name.size() >= qsizetype(sizeof(address.sun_path))) return ENAMETOOLONG;
    ::memcpy(address.sun_path, name.constData(), size_t(name.size()) + 1);
    const pid_t child = ::fork();
    if (child < 0) return errno;
    if (child == 0) {
        if (::fchdir(directoryFd) != 0) ::_exit(errno);
        if (::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) ::_exit(errno);
        ::_exit(0);
    }
    int status = 0;
    while (::waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) return errno;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : EIO;
}
/** True when two stats of one file show the same modification and status-change times. */
inline bool sameFileTimes(const struct stat &a, const struct stat &b)
{
    return a.st_mtimespec.tv_sec == b.st_mtimespec.tv_sec && a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec && a.st_ctimespec.tv_sec == b.st_ctimespec.tv_sec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
}

inline int stallBacktraceSignal() { return SIGUSR2; }
inline const char *stallBacktraceSignalName() { return "SIGUSR2"; }
inline void nameCurrentThread(const char *name) { ::pthread_setname_np(name); }

/** Open file descriptors of this process; needs no descriptor itself, so it works at EMFILE. */
class DescriptorCounter
{
public:
    /** -1 when unknown. */
    int count() const
    {
        const int needed = ::proc_pidinfo(::getpid(), PROC_PIDLISTFDS, 0, nullptr, 0);
        if (needed <= 0) return -1;
        QByteArray buffer(needed, Qt::Uninitialized);
        const int written = ::proc_pidinfo(::getpid(), PROC_PIDLISTFDS, 0, buffer.data(), needed);
        return written <= 0 ? -1 : int(written / PROC_PIDLISTFD_SIZE);
    }
};
}
```

`src/platform/mac/PlatformKeysym.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once
#include <cstdint>
namespace KRdp::Platform
{
/** The X11 keysym of \a character (what the wire carries on every platform), or 0 when it has none. */
inline uint32_t keysymForCharacter(char32_t character)
{
    switch (character) {
    case 0x08: return 0xff08;
    case 0x09: return 0xff09;
    case 0x0a:
    case 0x0d: return 0xff0d;
    case 0x1b: return 0xff1b;
    case 0x7f: return 0xffff;
    default: break;
    }
    if (character < 0x20 || (character > 0x7e && character < 0xa0) || (character >= 0xd800 && character <= 0xdfff) || character > 0x10ffff) return 0;
    if (character <= 0xff) return uint32_t(character);
    return 0x01000000u | uint32_t(character);
}
}
```

`src/platform/mac/ServiceNotifyMac.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../ServiceNotify.h"

namespace KRdp::Platform
{
// launchd has no watchdog protocol; it restarts a process that exits.
std::chrono::microseconds serviceWatchdogPeriod()
{
    return std::chrono::microseconds::zero();
}

bool serviceWatchdogPing()
{
    return false;
}
}
```

`src/platform/mac/LinkStatisticsMac.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../LinkStatistics.h"

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

namespace KRdp::Platform
{
qint64 socketQueuedBytes(qintptr socket)
{
    int queued = 0;
    socklen_t length = sizeof(queued);
    if (socket < 0 || ::getsockopt(int(socket), SOL_SOCKET, SO_NWRITE, &queued, &length) != 0) {
        return -1;
    }
    return queued;
}

std::optional<TcpInfo> tcpInfo(qintptr socket)
{
    tcp_connection_info raw{};
    socklen_t length = sizeof(raw);
    if (socket < 0 || ::getsockopt(int(socket), IPPROTO_TCP, TCP_CONNECTION_INFO, &raw, &length) != 0) {
        return std::nullopt;
    }
    TcpInfo info;
    // Milliseconds here; a round trip below the resolution reads 0, which would mean "unknown".
    info.rttUs = raw.tcpi_srtt ? qint64(raw.tcpi_srtt) * 1000 : 500;
    info.rttVarUs = qint64(raw.tcpi_rttvar) * 1000;
    info.totalRetransmits = raw.tcpi_txretransmitpackets;
    return info; // no delivery rate, minimum RTT or busy times on macOS
}
}
```

`src/platform/mac/MediaEndpointsMac.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../MediaEndpoints.h"

namespace KRdp::Platform
{
namespace
{
// No audio, microphone or camera in this build: every start() fails and nothing is ever produced.
class NoPlayback final : public AudioPlaybackSource
{
public:
    bool start(const QString &) override { return false; }
    bool startIsolated(const QString &) override { return false; }
    QByteArray take() override { return {}; }
    void setCounters(std::shared_ptr<Stats::AudioFlowCounters>) override {}
};

class NoMicrophone final : public MicrophoneSink
{
public:
    bool start(const QString &) override { return false; }
    State state() const override { return State::Stopped; }
    bool consumerActive() const override { return false; }
    void write(const QByteArray &) override {}
};

class NoCamera final : public CameraSink
{
public:
    bool start(const QString &, uint32_t, uint32_t, uint32_t, const QString &) override { return false; }
    void writeMjpeg(const QByteArray &) override {}
    bool captureRequested() const override { return false; }
    bool ready() const override { return false; }
    QString error() const override { return {}; }
    bool consumerActive() const override { return false; }
};
}

std::unique_ptr<AudioPlaybackSource> createAudioPlaybackSource()
{
    return std::make_unique<NoPlayback>();
}
void stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource>) {}
bool waitForAudioStops(int)
{
    return true;
}
std::unique_ptr<MicrophoneSink> createMicrophoneSink()
{
    return std::make_unique<NoMicrophone>();
}
std::unique_ptr<CameraSink> createCameraSink()
{
    return std::make_unique<NoCamera>();
}
}
```

`src/platform/mac/CameraAvailabilityMac.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CameraAvailability.h"

namespace KRdp::CameraAvailability
{
QString reason(const QString &)
{
    return QStringLiteral("Camera sharing is not available when the remote computer is a Mac.");
}
}
```

`src/platform/mac/EncoderProbeMac.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "EncoderSupport.h"

#include "krdp_logging.h"

#include <VideoToolbox/VideoToolbox.h>

namespace KRdp
{
void selectVaapiDriver()
{
    // VA-API does not exist on macOS.
}

namespace EncoderSupport
{
namespace
{
bool hardwareEncoder(CMVideoCodecType type)
{
    const void *keys[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder};
    const void *values[] = {kCFBooleanTrue};
    CFDictionaryRef specification =
        CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTCompressionSessionRef session = nullptr;
    const OSStatus status = VTCompressionSessionCreate(nullptr, 1920, 1080, type, specification, nullptr, nullptr, nullptr, nullptr, &session);
    CFRelease(specification);
    if (session) {
        VTCompressionSessionInvalidate(session);
        CFRelease(session);
    }
    return status == noErr;
}
}

void applyProcessOverrides()
{
}

Probe probeUncached()
{
    Probe result;
    const bool avc = hardwareEncoder(kCMVideoCodecType_H264);
    const bool hevc = hardwareEncoder(kCMVideoCodecType_HEVC);
    result.encoders.avc.hardware = avc;
    result.encoders.hevc.hardware = hevc;
    // VideoToolbox changes the bit rate of a running session in place.
    const QString via = QStringLiteral("videotoolbox");
    if (avc) {
        result.avcHardwareVia = via;
        result.labels.hardware[0] = {via, {}, {}};
    }
    if (hevc) {
        result.hevcHardwareVia = via;
        result.labels.hardware[1] = {via, {}, {}};
    }
    result.renderNode = QStringLiteral("VideoToolbox");
    const QString override = qEnvironmentVariable("FARSIDE_ENCODERS");
    if (!override.isEmpty() && !applyOverride(result.encoders, override)) {
        qCWarning(KRDP) << "Ignoring an invalid FARSIDE_ENCODERS value:" << override;
    }
    return result;
}

const Probe &probe()
{
    static const Probe result = probeUncached();
    return result;
}
}
}
```

`server/mac/UserConfigurationMac.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "UserConfiguration.h"

// Per-user server preferences are not read on macOS yet: every account gets the host's own settings.
namespace KRdp::UserConfiguration
{
std::optional<QByteArray> readFile(const QString &, quint32)
{
    return std::nullopt;
}
std::optional<QString> userPath(quint32)
{
    return std::nullopt;
}
std::optional<QByteArray> readUser(quint32)
{
    return std::nullopt;
}
}
```

- [ ] **Step 4: Sync, build and test on the Mac**

Expected: configure and build succeed; every test in `MacTests.cmake` passes.

Stop and report instead of improvising if ECM's warnings-as-errors fail inside third-party headers, a loopback test cannot start the probe, or a listed test fails for a Linux-specific reason.

- [ ] **Step 5: Run the Linux sets again, then commit**

```bash
git add CMakeLists.txt src server examples autotests
git commit -m "macOS platform layer and CMake: the shared server code builds and tests on macOS" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 6: Worker admission: gate, code check and the worker's own checks

**Built and tested:** Mac. **Untested:** root ownership (the tests stand in for root with the current uid), a real process of another uid, and acceptance of a hardened-runtime bundle (Task 10).

**Files:**
- Create: `server/mac/{PeerCodeCheck.h,PeerCodeCheck.cpp,MacWorkerGate.h,MacWorkerGate.cpp,BrokerLink.h,BrokerLink.cpp}`, `autotests/{MacPeerCodeCheckTest.cpp,MacWorkerGateTest.cpp}`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: `ConsoleWorkerEndpoint::expect/adopt` (Task 3), `WorkerSocketBinding::Directory::openIf/bindListening` and `serviceDirectoryAcceptable` (Task 1), `Platform::peerUserId`.
- Produces: `std::optional<PeerCodeCheck::Peer> PeerCodeCheck::peerOf(int socket)`, `bool PeerCodeCheck::matches(const Peer &, const QString &referencePath, bool requireHardenedRuntime, QString *error)`; `class MacWorkerGate` with `MacWorkerGate(QString directory, uid_t directoryOwner, PeerCheck check, QObject *parent = nullptr)`, `bool listen(QString *error)`, `QString socketPath() const`, `await(...)` (the `WorkerLauncher::await` signature), `void signalWorker(const QString &launchName, int signal)`, signal `workerExited(const QString &)`, static `QByteArray helloToken()`; `int BrokerLink::connectToBroker(const QString &directory, uid_t brokerUid, QString *error)`; targets `KRdpMacHost` and `KRdpMacWorker`.

- [ ] **Step 1: Write the failing tests**

`autotests/MacPeerCodeCheckTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

#include "LocalPair.h"
#include "PeerCodeCheck.h"

using namespace KRdp;

class MacPeerCodeCheckTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void thePeerIsReadFromTheKernel()
    {
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = PeerCodeCheck::peerOf(pair.server);
        QVERIFY(peer);
        QCOMPARE(peer->uid, ::getuid());
        QCOMPARE(peer->pid, ::getpid());
        QVERIFY(!peer->auditToken.isEmpty());
        ::close(pair.server);
        ::close(pair.client);
    }

    void onlyTheReferenceProgramMatches()
    {
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = PeerCodeCheck::peerOf(pair.server);
        QVERIFY(peer);
        QString error;
        QVERIFY2(PeerCodeCheck::matches(*peer, QCoreApplication::applicationFilePath(), false, &error), qPrintable(error));
        QVERIFY(!PeerCodeCheck::matches(*peer, QStringLiteral("/bin/ls"), false, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!PeerCodeCheck::matches(*peer, directory.filePath(QStringLiteral("missing")), false, &error));
        // This test binary is only linker-signed: the hardened-runtime requirement must refuse it.
        QVERIFY(!PeerCodeCheck::matches(*peer, QCoreApplication::applicationFilePath(), true, &error));
        QVERIFY(error.contains(QStringLiteral("hardened")));
        ::close(pair.server);
        ::close(pair.client);
    }

    void notASocketHasNoPeer()
    {
        QVERIFY(!PeerCodeCheck::peerOf(-1));
    }
};

QTEST_GUILESS_MAIN(MacPeerCodeCheckTest)
#include "MacPeerCodeCheckTest.moc"
```

`autotests/MacWorkerGateTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>

#include <sys/stat.h>
#include <unistd.h>

#include "BrokerLink.h"
#include "ConsoleWorkerEndpoint.h"
#include "MacWorkerGate.h"

using namespace KRdp;

namespace
{
ConsoleHandoff::Target target(quint32 uid)
{
    ConsoleHandoff::Target result;
    result.sessionId = QStringLiteral("console-%1").arg(uid);
    result.uid = uid;
    result.adapter = ConsoleSeat::Adapter::PhysicalUser;
    return result;
}
const quint32 Me = quint32(::getuid());
}

class MacWorkerGateTest : public QObject
{
    Q_OBJECT

    // The tests stand in for root: the directory owner and the broker uid are this user.
    static std::unique_ptr<MacWorkerGate> gate(const QTemporaryDir &base, bool accept)
    {
        auto result = std::make_unique<MacWorkerGate>(base.filePath(QStringLiteral("run")), ::getuid(),
                                                      [accept](const PeerCodeCheck::Peer &, QString *why) {
                                                          if (!accept) *why = QStringLiteral("test refusal");
                                                          return accept;
                                                      });
        QString error;
        if (!result->listen(&error)) qWarning().noquote() << error;
        return result;
    }

private Q_SLOTS:
    void theDirectoryAndSocketAreReachableByTheConsoleUser()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        struct stat info{};
        QCOMPARE(::stat(QFile::encodeName(base.filePath(QStringLiteral("run"))).constData(), &info), 0);
        QCOMPARE(info.st_mode & 0777, mode_t(0755));
        QCOMPARE(::stat(QFile::encodeName(subject->socketPath()).constData(), &info), 0);
        QVERIFY(S_ISSOCK(info.st_mode));
    }

    void aWritableDirectoryIsRefused()
    {
        QTemporaryDir base;
        const QByteArray run = QFile::encodeName(base.filePath(QStringLiteral("run")));
        QCOMPARE(::mkdir(run.constData(), 0777), 0);
        QCOMPARE(::chmod(run.constData(), 0777), 0);
        MacWorkerGate subject(QFile::decodeName(run), ::getuid(), {});
        QString error;
        QVERIFY(!subject.listen(&error));
        QVERIFY(!error.isEmpty());
    }

    void anExpectedWorkerIsAdoptedAndAuthenticates()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        QString name;
        QString error;
        QVERIFY2(subject->await(target(Me), endpoint, &name, &error), qPrintable(error));
        QCOMPARE(endpoint.socketName(), name);
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), &error);
        QVERIFY2(fd >= 0, qPrintable(error));
        QLocalSocket worker;
        QVERIFY(worker.setSocketDescriptor(fd));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target(Me).sessionId, Me, MacWorkerGate::helloToken()}));
        QTRY_VERIFY(endpoint.authenticated());
    }

    void aRefusedProgramDoesNotDisturbTheLaunch()
    {
        QTemporaryDir base;
        const auto subject = gate(base, false);
        ConsoleWorkerEndpoint endpoint;
        QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QString error;
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), &error);
        QVERIFY2(fd >= 0, qPrintable(error));
        QLocalSocket stranger;
        QVERIFY(stranger.setSocketDescriptor(fd));
        QTRY_COMPARE(stranger.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(errors.size(), 0);
        QCOMPARE(endpoint.socketName(), name);
        QVERIFY(!endpoint.authenticated());
    }

    void anotherUsersLaunchRefusesUs()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        QVERIFY(subject->await(target(Me + 1), endpoint, nullptr, nullptr));
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), nullptr);
        QVERIFY(fd >= 0);
        QLocalSocket stranger;
        QVERIFY(stranger.setSocketDescriptor(fd));
        QTRY_COMPARE(stranger.state(), QLocalSocket::UnconnectedState);
    }

    void signallingALaunchNobodyJoinedReportsItExited()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        subject->signalWorker(QStringLiteral("launchd-99"), SIGTERM);
        subject->signalWorker(name, SIGTERM);
        QTRY_COMPARE(exited.size(), 1);
        QCOMPARE(exited.first().first().toString(), name);
    }

    void theWorkerDistrustsAForeignDirectory()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        QString error;
        QVERIFY(BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid() + 1, &error) < 0);
        QVERIFY(!error.isEmpty());
        QVERIFY(BrokerLink::connectToBroker(base.filePath(QStringLiteral("nothing")), ::getuid(), &error) < 0);
    }
};

QTEST_GUILESS_MAIN(MacWorkerGateTest)
#include "MacWorkerGateTest.moc"
```

Append to `autotests/MacTests.cmake`:

```cmake
krdp_mac_test(MacPeerCodeCheckTest LINK KRdpMacHost)
krdp_mac_test(MacWorkerGateTest LINK KRdpMacHost KRdpMacWorker Qt6::Gui Qt6::Network)
```

Add `MacPeerCodeCheckTest MacWorkerGateTest` to `KRDP_TEST_LABEL_unit` in `autotests/TestLabels.cmake`.

Append to `server/mac/CMakeLists.txt`:

```cmake
krdp_server_library(KRdpMacHost PeerCodeCheck.cpp MacWorkerGate.cpp)
target_link_libraries(KRdpMacHost PUBLIC KRdpWorkerEndpoint Qt6::Core PRIVATE "-framework CoreFoundation" "-framework Security" bsm)
krdp_server_library(KRdpMacWorker BrokerLink.cpp)
target_link_libraries(KRdpMacWorker PUBLIC Qt6::Core)
```

- [ ] **Step 2: Sync and build on the Mac, expect failure**

Expected: CMake cannot find `PeerCodeCheck.cpp`.

- [ ] **Step 3: Implement**

`server/mac/PeerCodeCheck.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

#include <sys/types.h>

namespace KRdp::PeerCodeCheck
{
/** The process at the other end of a connected local socket, as the kernel reports it. */
struct Peer {
    uid_t uid = 0;
    pid_t pid = 0;
    QByteArray auditToken; ///< identifies this very process, not a later one with the same pid
};

std::optional<Peer> peerOf(int socket);

/**
 * True when the running code of \a peer satisfies the designated requirement of the signed code at
 * \a referencePath and, when \a requireHardenedRuntime, runs with the hardened runtime (which ignores
 * DYLD_ environment variables). False with \a error set otherwise.
 */
bool matches(const Peer &peer, const QString &referencePath, bool requireHardenedRuntime, QString *error);
}
```

`server/mac/PeerCodeCheck.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "PeerCodeCheck.h"

#include <QFile>

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <bsm/libbsm.h>
#include <sys/socket.h>
#include <sys/un.h>

namespace KRdp::PeerCodeCheck
{
namespace
{
template<typename T>
struct Ref {
    T value = nullptr;
    ~Ref()
    {
        if (value) CFRelease(value);
    }
};

bool fail(QString *error, const QString &what, OSStatus status)
{
    if (error) *error = QStringLiteral("%1 (status %2)").arg(what).arg(int(status));
    return false;
}
}

std::optional<Peer> peerOf(int socket)
{
    audit_token_t token{};
    socklen_t length = sizeof(token);
    if (::getsockopt(socket, SOL_LOCAL, LOCAL_PEERTOKEN, &token, &length) != 0 || length != sizeof(token)) {
        return std::nullopt;
    }
    Peer peer;
    peer.uid = audit_token_to_euid(token);
    peer.pid = audit_token_to_pid(token);
    peer.auditToken = QByteArray(reinterpret_cast<const char *>(&token), sizeof(token));
    return peer;
}

bool matches(const Peer &peer, const QString &referencePath, bool requireHardenedRuntime, QString *error)
{
    const QByteArray path = QFile::encodeName(referencePath);
    Ref<CFURLRef> url{CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()), path.size(), false)};
    Ref<SecStaticCodeRef> reference;
    OSStatus status = url.value ? SecStaticCodeCreateWithPath(url.value, kSecCSDefaultFlags, &reference.value) : errSecParam;
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the signature of %1").arg(referencePath), status);
    Ref<SecRequirementRef> requirement;
    status = SecCodeCopyDesignatedRequirement(reference.value, kSecCSDefaultFlags, &requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 is not signed").arg(referencePath), status);

    Ref<CFDataRef> token{CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(peer.auditToken.constData()), peer.auditToken.size())};
    const void *keys[] = {kSecGuestAttributeAudit};
    const void *values[] = {token.value};
    Ref<CFDictionaryRef> attributes{
        CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)};
    Ref<SecCodeRef> code;
    status = SecCodeCopyGuestWithAttributes(nullptr, attributes.value, kSecCSDefaultFlags, &code.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot identify the connecting process"), status);
    status = SecCodeCheckValidity(code.value, kSecCSDefaultFlags, requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("the connecting program is not the paired worker"), status);

    if (requireHardenedRuntime) {
        Ref<CFDictionaryRef> information;
        status = SecCodeCopySigningInformation(reinterpret_cast<SecStaticCodeRef>(code.value), kSecCSDynamicInformation | kSecCSSigningInformation, &information.value);
        if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the connecting program's signing flags"), status);
        const auto number = static_cast<CFNumberRef>(CFDictionaryGetValue(information.value, kSecCodeInfoFlags));
        uint32_t flags = 0;
        if (!number || !CFNumberGetValue(number, kCFNumberSInt32Type, &flags) || !(flags & kSecCodeSignatureRuntime)) {
            return fail(error, QStringLiteral("the connecting program does not use the hardened runtime"), errSecCSReqFailed);
        }
    }
    return true;
}
}
```

`server/mac/MacWorkerGate.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QObject>
#include <QPointer>
#include <QSocketNotifier>
#include <QTimer>

#include <functional>
#include <memory>

#include "ConsoleHandoff.h"
#include "PeerCodeCheck.h"
#include "WorkerSocketBinding.h"

namespace KRdp
{
class ConsoleWorkerEndpoint;

/**
 * Admission of the capture worker on macOS. launchd starts the worker in the user's session; the worker connects
 * here. A connection is handed to the broker's endpoint only while the broker expects a worker, from the console
 * user's uid, and from a process that satisfies the paired worker's code signature. Anyone else is closed without
 * touching the broker's state: the socket is open to every local account.
 */
class MacWorkerGate : public QObject
{
    Q_OBJECT
public:
    /** The fixed token a launchd-started worker puts in its Hello; the signature check is what authenticates it. */
    static QByteArray helloToken() { return QByteArrayLiteral("farside-launchd-worker"); }

    using PeerCheck = std::function<bool(const PeerCodeCheck::Peer &, QString *why)>;

    /** \a directory is created when missing and must belong to \a directoryOwner (root) and be writable by nobody else. */
    MacWorkerGate(QString directory, uid_t directoryOwner, PeerCheck check, QObject *parent = nullptr);
    ~MacWorkerGate() override;

    QString socketPath() const;
    bool listen(QString *error);
    /** ConsoleHostController::WorkerLauncher::await. */
    bool await(const ConsoleHandoff::Target &target, ConsoleWorkerEndpoint &endpoint, QString *launchName, QString *error);
    /** ConsoleHostController::WorkerLauncher::signal. With no worker attached the launch is reported exited. */
    void signalWorker(const QString &launchName, int signal);

Q_SIGNALS:
    void workerExited(const QString &launchName);

private:
    void accept();
    void checkExit();
    void finishLaunch();

    QString m_directory;
    uid_t m_owner;
    PeerCheck m_check;
    WorkerSocketBinding::Directory m_socketDirectory;
    int m_listener = -1;
    std::unique_ptr<QSocketNotifier> m_notifier;
    QPointer<ConsoleWorkerEndpoint> m_endpoint;
    ConsoleHandoff::Target m_target;
    QString m_launchName;
    quint64 m_launches = 0;
    pid_t m_pid = 0;
    int m_kqueue = -1;
    QTimer m_exitPoll;
    QString m_lastRefusal;
};
}
```

`server/mac/MacWorkerGate.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacWorkerGate.h"

#include <QDebug>
#include <QFile>

#include <cerrno>
#include <csignal>
#include <cstring>

#include <fcntl.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ConsoleWorkerEndpoint.h"

namespace KRdp
{
MacWorkerGate::MacWorkerGate(QString directory, uid_t directoryOwner, PeerCheck check, QObject *parent)
    : QObject(parent)
    , m_directory(std::move(directory))
    , m_owner(directoryOwner)
    , m_check(std::move(check))
{
    m_exitPoll.setInterval(100);
    connect(&m_exitPoll, &QTimer::timeout, this, &MacWorkerGate::checkExit);
}

MacWorkerGate::~MacWorkerGate()
{
    m_notifier.reset();
    if (m_listener >= 0) ::close(m_listener);
    if (m_kqueue >= 0) ::close(m_kqueue);
    m_socketDirectory.close();
}

QString MacWorkerGate::socketPath() const
{
    return m_directory + QStringLiteral("/worker.sock");
}

bool MacWorkerGate::listen(QString *error)
{
    const QByteArray directory = QFile::encodeName(m_directory);
    if (::mkdir(directory.constData(), 0755) == 0) {
        // The service umask must not narrow it: the console user has to reach the socket.
        ::chmod(directory.constData(), 0755);
    } else if (errno != EEXIST) {
        if (error) *error = QStringLiteral("cannot create %1: %2").arg(m_directory, QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    const uid_t owner = m_owner;
    if (!m_socketDirectory.openIf(socketPath(),
                                  [owner](const struct stat &info) {
                                      return WorkerSocketBinding::serviceDirectoryAcceptable(info, owner);
                                  },
                                  QStringLiteral("%1 is not owned by the service, or others may write to it").arg(m_directory),
                                  error)) {
        return false;
    }
    m_listener = m_socketDirectory.bindListening(error);
    if (m_listener < 0) return false;
    m_notifier = std::make_unique<QSocketNotifier>(m_listener, QSocketNotifier::Read);
    connect(m_notifier.get(), &QSocketNotifier::activated, this, &MacWorkerGate::accept);
    return true;
}

bool MacWorkerGate::await(const ConsoleHandoff::Target &target, ConsoleWorkerEndpoint &endpoint, QString *launchName, QString *error)
{
    const QString name = QStringLiteral("launchd-%1").arg(++m_launches);
    if (!endpoint.expect(name, target, helloToken(), error)) return false;
    finishLaunch();
    m_endpoint = &endpoint;
    m_target = target;
    m_launchName = name;
    if (launchName) *launchName = name;
    return true;
}

void MacWorkerGate::accept()
{
    const int fd = ::accept(m_listener, nullptr, nullptr);
    if (fd < 0) return;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    QString why;
    const auto peer = PeerCodeCheck::peerOf(fd);
    if (!m_endpoint || m_launchName.isEmpty()) {
        why = QStringLiteral("no worker is expected");
    } else if (m_pid > 0) {
        why = QStringLiteral("a worker is already attached");
    } else if (!peer || peer->uid != m_target.uid) {
        why = QStringLiteral("it does not run as the console user");
    } else if (!m_check(*peer, &why)) {
        if (why.isEmpty()) why = QStringLiteral("its code signature was refused");
    } else {
        // Watch the process before the endpoint sees a byte: "exited" is what ends this launch.
        m_kqueue = ::kqueue();
        struct kevent change {};
        EV_SET(&change, peer->pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
        if (m_kqueue < 0 || ::kevent(m_kqueue, &change, 1, nullptr, 0, nullptr) != 0) {
            why = QStringLiteral("it cannot be watched");
            if (m_kqueue >= 0) ::close(m_kqueue);
            m_kqueue = -1;
        } else if (!m_endpoint->adopt(fd)) { // owns fd from here, success or not
            ::close(m_kqueue);
            m_kqueue = -1;
            qWarning() << "The broker did not take the worker connection";
            return;
        } else {
            m_pid = peer->pid;
            m_lastRefusal.clear();
            m_exitPoll.start();
            qInfo() << "Console worker connected: pid" << peer->pid << "uid" << peer->uid;
            return;
        }
    }
    ::close(fd);
    if (why != m_lastRefusal) {
        m_lastRefusal = why; // a rejected worker retries every second
        qWarning().noquote() << "Refused a worker connection:" << why;
    }
}

void MacWorkerGate::checkExit()
{
    struct kevent event {};
    const timespec now{0, 0};
    if (m_kqueue < 0 || ::kevent(m_kqueue, nullptr, 0, &event, 1, &now) != 1) return;
    const QString name = m_launchName;
    finishLaunch();
    Q_EMIT workerExited(name);
}

void MacWorkerGate::signalWorker(const QString &launchName, int signal)
{
    if (launchName != m_launchName || m_launchName.isEmpty()) return;
    if (m_pid > 0) {
        ::kill(m_pid, signal);
        return;
    }
    // Nothing ever connected: there is no process to wait for.
    finishLaunch();
    QMetaObject::invokeMethod(this, [this, launchName] { Q_EMIT workerExited(launchName); }, Qt::QueuedConnection);
}

void MacWorkerGate::finishLaunch()
{
    m_exitPoll.stop();
    if (m_kqueue >= 0) ::close(m_kqueue);
    m_kqueue = -1;
    m_pid = 0;
    m_launchName.clear();
    m_endpoint = nullptr;
    m_target = {};
}
}
```

`server/mac/BrokerLink.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include <sys/types.h>

namespace KRdp::BrokerLink
{
/**
 * The worker's side of admission: connects to \a directory/worker.sock only when the directory and the socket
 * belong to \a brokerUid (root), nobody else can write to the directory, and the listening process runs as
 * \a brokerUid. Returns the connected descriptor, or -1 with \a error set.
 */
int connectToBroker(const QString &directory, uid_t brokerUid, QString *error);
}
```

`server/mac/BrokerLink.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "BrokerLink.h"

#include <QFile>

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "PlatformPrimitives.h"
#include "WorkerSocketBinding.h"

namespace KRdp::BrokerLink
{
namespace
{
int fail(QString *error, const QString &message, int fd = -1)
{
    if (fd >= 0) ::close(fd);
    if (error) *error = message;
    return -1;
}
}

int connectToBroker(const QString &directory, uid_t brokerUid, QString *error)
{
    const QByteArray path = QFile::encodeName(directory);
    const QByteArray socketPath = path + "/worker.sock";
    struct stat info{};
    if (::lstat(path.constData(), &info) != 0 || !WorkerSocketBinding::serviceDirectoryAcceptable(info, brokerUid)) {
        return fail(error, QStringLiteral("the broker's socket directory is missing or not the service's own"));
    }
    if (::lstat(socketPath.constData(), &info) != 0 || !S_ISSOCK(info.st_mode) || info.st_uid != brokerUid) {
        return fail(error, QStringLiteral("the broker's socket is not there"));
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socketPath.size() >= qsizetype(sizeof(address.sun_path))) return fail(error, QStringLiteral("socket path too long"));
    ::memcpy(address.sun_path, socketPath.constData(), size_t(socketPath.size()) + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return fail(error, QStringLiteral("cannot create a socket"));
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
        return fail(error, QStringLiteral("cannot connect: %1").arg(QString::fromLocal8Bit(std::strerror(errno))), fd);
    }
    const auto peer = Platform::peerUserId(fd);
    if (!peer || *peer != brokerUid) return fail(error, QStringLiteral("the listening process is not the broker"), fd);
    return fd;
}
}
```

- [ ] **Step 4: Sync, build and test on the Mac**

Expected: both new tests pass. If `onlyTheReferenceProgramMatches` cannot validate the test binary itself, run `codesign -dv --verbose=4` on it and report the output; do not relax the check.

- [ ] **Step 5: Commit**

```bash
git add server/mac autotests
git commit -m "macOS worker admission: root-owned socket, peer audit token and code signature" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 7: Console user watcher and the broker executable

**Built and tested:** Mac (unit test; the executable is built, its `--help` and non-root refusal run). **Untested:** the broker as root, `SCDynamicStoreCopyConsoleUser` across sign-out and fast user switching, PAM (Task 10 covers sign-in).

**Files:**
- Create: `server/mac/{MacConsoleSeat.h,MacConsoleSeat.cpp,consolehost.cpp}`, `autotests/MacConsoleSeatTest.cpp`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: Task 4's controller setters, Task 6's `MacWorkerGate` and `PeerCodeCheck`, `BrokerCommandLine`, `BrokerStartupChecks`, `BrokerAuthentication`, `ensureHostCertificate`.
- Produces: `QString MacConsoleSeat::sessionId(quint32 uid)` (`"console-<uid>"`), `QList<ConsoleSeat::Session> MacConsoleSeat::sessionsFor(const QString &user, quint32 uid)`, `class MacConsoleSeat::Watcher` (`start()`, `poll()`, signal `sessionsChanged`); executable `farside-console-host --worker <bundle> --certificate <path> --certificate-key <path> [--port 3391] [--runtime-directory /private/var/run/farside]`.

- [ ] **Step 1: Write the failing test**

`autotests/MacConsoleSeatTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSignalSpy>
#include <QTest>

#include "ConsoleHandoff.h"
#include "MacConsoleSeat.h"

using namespace KRdp;

class MacConsoleSeatTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theLoginWindowIsNobody()
    {
        QVERIFY(MacConsoleSeat::sessionsFor({}, 0).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("loginwindow"), 88).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("root"), 0).isEmpty());
    }

    void aSignedInUserIsTheTarget()
    {
        const auto sessions = MacConsoleSeat::sessionsFor(QStringLiteral("steve"), 501);
        QCOMPARE(sessions.size(), 1);
        const auto target = ConsoleHandoff::targetFor(sessions);
        QVERIFY(target.valid());
        QCOMPARE(target.adapter, ConsoleSeat::Adapter::PhysicalUser);
        QCOMPARE(target.uid, 501u);
        QCOMPARE(target.sessionId, QStringLiteral("console-501"));
    }

    void onlyChangesArePublished()
    {
        MacConsoleSeat::Watcher::ConsoleUser now{QStringLiteral("steve"), 501};
        MacConsoleSeat::Watcher watcher([&now] { return now; });
        QSignalSpy spy(&watcher, &MacConsoleSeat::Watcher::sessionsChanged);
        watcher.poll();
        watcher.poll();
        QCOMPARE(spy.size(), 1);
        now = {};
        watcher.poll();
        QCOMPARE(spy.size(), 2);
    }
};

QTEST_GUILESS_MAIN(MacConsoleSeatTest)
#include "MacConsoleSeatTest.moc"
```

Append to `autotests/MacTests.cmake`:

```cmake
krdp_mac_test(MacConsoleSeatTest LINK KRdpMacHost)
```

Add `MacConsoleSeatTest` to `KRDP_TEST_LABEL_unit`.

Append to `server/mac/CMakeLists.txt`:

```cmake
target_sources(KRdpMacHost PRIVATE MacConsoleSeat.cpp)
target_link_libraries(KRdpMacHost PRIVATE "-framework SystemConfiguration")

add_executable(farside-console-host consolehost.cpp)
target_link_libraries(farside-console-host PRIVATE KRdpMacHost KRdpConsoleHost KRdpBrokerAuthentication KRdpServerCertificate KRdpHostTls KRdp Qt6::Core Qt6::Network)
```

- [ ] **Step 2: Sync and build on the Mac, expect failure**

Expected: CMake cannot find `MacConsoleSeat.cpp`.

- [ ] **Step 3: Implement**

`server/mac/MacConsoleSeat.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

#include "ConsoleSeat.h"

namespace KRdp::MacConsoleSeat
{
/** The synthetic session id of \a uid's desktop; the broker and the worker compute the same one. */
inline QString sessionId(quint32 uid)
{
    return QStringLiteral("console-%1").arg(uid);
}

/**
 * The console user as the seat list the broker understands: one active session, or none at the login window
 * (\a user empty or "loginwindow", or uid 0). The type field says "wayland" because that is what
 * ConsoleSeat::isPhysicalUser() asks for; it means "a graphical desktop".
 */
QList<ConsoleSeat::Session> sessionsFor(const QString &user, quint32 uid);

/** Who owns the console now, asked once a second. */
class Watcher : public QObject
{
    Q_OBJECT
public:
    struct ConsoleUser {
        QString name;
        quint32 uid = 0;
    };
    using Query = std::function<ConsoleUser()>;

    explicit Watcher(QObject *parent = nullptr);
    Watcher(Query query, QObject *parent = nullptr);
    void start();
    void poll();

Q_SIGNALS:
    void sessionsChanged(const QList<KRdp::ConsoleSeat::Session> &sessions);

private:
    Query m_query;
    QTimer m_timer;
    QList<ConsoleSeat::Session> m_sessions;
    bool m_published = false;
};
}
```

`server/mac/MacConsoleSeat.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacConsoleSeat.h"

#include <CoreFoundation/CoreFoundation.h>
#include <SystemConfiguration/SystemConfiguration.h>

namespace KRdp::MacConsoleSeat
{
namespace
{
Watcher::ConsoleUser systemConsoleUser()
{
    uid_t uid = 0;
    gid_t gid = 0;
    CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid);
    Watcher::ConsoleUser result;
    if (name) {
        result.name = QString::fromCFString(name);
        result.uid = uid;
        CFRelease(name);
    }
    return result;
}
}

QList<ConsoleSeat::Session> sessionsFor(const QString &user, quint32 uid)
{
    if (user.isEmpty() || user == QLatin1String("loginwindow") || uid == 0) {
        return {};
    }
    ConsoleSeat::Session session;
    session.id = sessionId(uid);
    session.user = user;
    session.uid = uid;
    session.seat = QStringLiteral("seat0");
    session.type = QStringLiteral("wayland");
    session.sessionClass = QStringLiteral("user");
    session.state = QStringLiteral("active");
    session.active = true;
    return {session};
}

Watcher::Watcher(QObject *parent)
    : Watcher(systemConsoleUser, parent)
{
}

Watcher::Watcher(Query query, QObject *parent)
    : QObject(parent)
    , m_query(std::move(query))
{
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &Watcher::poll);
}

void Watcher::start()
{
    poll();
    m_timer.start();
}

void Watcher::poll()
{
    const auto user = m_query();
    const auto sessions = sessionsFor(user.name, user.uid);
    if (m_published && sessions == m_sessions) {
        return;
    }
    m_published = true;
    m_sessions = sessions;
    Q_EMIT sessionsChanged(m_sessions);
}
}
```

`server/mac/consolehost.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The Console broker on macOS: RDP, TLS and PAM sign-in as on Linux; the capture worker is started by launchd and
// connects to us (MacWorkerGate); only the user signed in at the console is admitted.
#include <cerrno>
#include <chrono>
#include <csignal>
#include <filesystem>

#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTimer>

#include <Server.h>

#include "BrokerAuthentication.h"
#include "BrokerCommandLine.h"
#include "BrokerStartupChecks.h"
#include "ConsoleHostController.h"
#include "HostCertificate.h"
#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"
#include "StallDetector.h"
#include "TerminateHandler.h"
#include "VideoCodecHost.h"

int main(int argc, char **argv)
{
    // This process holds sign-in passwords and the TLS key: no core file may contain them.
    const rlimit noCore{0, 0};
    ::setrlimit(RLIMIT_CORE, &noCore);
    QCoreApplication application(argc, argv);
    KRdp::installTerminateHandler("farside-console-host");
    KRdp::StallDetector stallDetector(&application);
    stallDetector.start();
    application.setApplicationName(QStringLiteral("farside-console-host"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Farside console host for macOS."));
    parser.addHelpOption();
    const QCommandLineOption workerOption(QStringLiteral("worker"), QStringLiteral("The paired worker bundle; only a process with its code signature is admitted."),
                                          QStringLiteral("path"));
    const QCommandLineOption runtimeOption(QStringLiteral("runtime-directory"), QStringLiteral("Root-owned worker socket directory."),
                                           QStringLiteral("path"), QStringLiteral("/private/var/run/farside"));
    parser.addOption(workerOption);
    KRdp::BrokerCommandLine::addCommonOptions(parser, KRdp::BrokerCommandLine::Route::Console, {runtimeOption});
    parser.process(application);

    if (geteuid() != 0) {
        qCritical("farside-console-host must run as root");
        return 1;
    }
    const auto authentication = KRdp::BrokerAuthentication::readFile(parser.value(QStringLiteral("authentication-policy")),
                                                                     parser.isSet(QStringLiteral("authentication-policy")));
    if (!authentication.policy) {
        qCritical().noquote() << authentication.error;
        return 1;
    }
    auto common = KRdp::BrokerCommandLine::parseCommonOptions(parser);
    if (!common || parser.value(workerOption).isEmpty() || common->certificate.isEmpty() || common->certificateKey.isEmpty()) {
        parser.showHelp(1);
    }
    // The shared option table still says 3389; the Console route is 3391.
    if (!parser.isSet(QStringLiteral("port"))) common->port = 3391;
    if (!KRdp::BrokerStartupChecks::validAddressAndTlsPaths(common->address, common->certificate, common->certificateKey)) {
        qCritical("%s", KRdp::BrokerStartupChecks::invalidOptionsMessage(false));
        return 1;
    }
    const KRdp::ServerCertificate::Paths certificatePaths{common->certificate, common->certificateKey};
    if (!KRdp::ensureHostCertificate(certificatePaths, "farside-console-host")) return 1;
    if (!KRdp::BrokerStartupChecks::tlsFilesUsable(false, common->certificate, common->certificateKey)) return 1;

    KRdp::Server server;
    server.setAddress(QHostAddress(common->address));
    server.setPort(common->port);
    server.setTlsCertificate(std::filesystem::path(common->certificate.toStdString()));
    server.setTlsCertificateKey(std::filesystem::path(common->certificateKey.toStdString()));
    if (!KRdp::BrokerAuthentication::apply(server, authentication.policy->route(KRdp::BrokerAuthentication::Desktop::Console))) return 1;
    server.setStandardClientMedia(false);

    const QString workerPath = parser.value(workerOption);
    KRdp::MacWorkerGate gate(parser.value(runtimeOption), 0, [workerPath](const KRdp::PeerCodeCheck::Peer &peer, QString *why) {
        return KRdp::PeerCodeCheck::matches(peer, workerPath, true, why);
    });
    QString error;
    if (!gate.listen(&error)) {
        qCritical().noquote() << error;
        return 1;
    }
    KRdp::ConsoleHostController::WorkerLauncher launcher;
    launcher.signal = [&gate](const QString &name, int signal) { gate.signalWorker(name, signal); };
    launcher.await = [&gate](const auto &target, auto &endpoint, QString *name, QString *why) { return gate.await(target, endpoint, name, why); };
    KRdp::ConsoleHostController host(&server, launcher, parser.value(runtimeOption));
    QObject::connect(&gate, &KRdp::MacWorkerGate::workerExited, &host, &KRdp::ConsoleHostController::workerExited, Qt::QueuedConnection);
    KRdp::MacConsoleSeat::Watcher seat;
    QObject::connect(&seat, &KRdp::MacConsoleSeat::Watcher::sessionsChanged, &host, &KRdp::ConsoleHostController::setSeatSessions);
    host.setOwnerOnly(true);
    host.setWorkerReadyLimit(15000);
    host.setHostFeatures({false, false, false, false, false});
    host.setClipboardDirection(KRdp::ConsoleClipboardPolicy::Direction::Off);
    host.setClipboardFiles(KRdp::ConsoleClipboardPolicy::Direction::Off);
    host.setVideoQualityPolicy(quint8(common->quality), common->adaptiveQuality);
    KRdp::VideoCodecHost videoHost{KRdp::EncoderSupport::probe(), common->softwareEncoding,
                                   KRdp::parseHostAv1Tiles(common->av1Tiles, "farside-console-host")};
    videoHost.ceiling = KRdp::resolveHostCeiling(common->softwareEncoding, common->ceilingAvc, common->ceilingHevc, common->ceilingAv1);
    videoHost.clientQualityMax = common->clientQualityMax;
    qInfo().noquote() << "Console host video encoders:" << KRdp::EncoderSupport::describe(videoHost.probe);
    host.setVideoCodecHost(videoHost);

    if (!server.start()) return 1;
    seat.start();
    host.start();
    QTimer certificateRenewal;
    certificateRenewal.setInterval(std::chrono::hours(12));
    QObject::connect(&certificateRenewal, &QTimer::timeout, &application, [certificatePaths] {
        KRdp::ensureHostCertificate(certificatePaths, "farside-console-host");
    });
    certificateRenewal.start();
    // Self-pipe: QCoreApplication::quit() is not async-signal-safe.
    static int signalPipe[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, signalPipe) == 0) {
        struct sigaction action{};
        action.sa_handler = [](int) {
            const int saved = errno;
            const char byte = 1;
            [[maybe_unused]] const auto written = ::write(signalPipe[1], &byte, 1);
            errno = saved;
        };
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESTART;
        ::sigaction(SIGINT, &action, nullptr);
        ::sigaction(SIGTERM, &action, nullptr);
        auto *notifier = new QSocketNotifier(signalPipe[0], QSocketNotifier::Read, &application);
        QObject::connect(notifier, &QSocketNotifier::activated, &application, [] { QCoreApplication::quit(); });
    }
    KRdp::StallDetector::setPhase("event loop");
    return application.exec();
}
```

- [ ] **Step 4: Sync, build, test, and run the safe checks on the Mac**

Expected: `MacConsoleSeatTest` passes. Then:

```bash
ssh -o BatchMode=yes $MAC 'cd ~/dev/farside-spike/m2/build/bin && ./farside-console-host --help | grep -E "worker|runtime-directory|port"; ./farside-console-host --worker /nonexistent --certificate /tmp/a --certificate-key /tmp/b; echo "exit $?"'
```

Expected: the options listed; then `farside-console-host must run as root` and `exit 1`. Nothing keeps running.

- [ ] **Step 5: Commit**

```bash
git add server/mac autotests
git commit -m "macOS Console broker: console-user watcher and executable on port 3391" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 8: VideoToolbox encoder and the test-card source

**Built and tested:** Mac (hardware encoder, over SSH). **Untested:** picture correctness (Task 10), bit-rate behaviour on a real link. If VideoToolbox refuses a hardware encoder from an SSH session, report the status number; do not drop `RequireHardwareAcceleratedVideoEncoder`.

**Files:**
- Create: `server/mac/{VtEncoder.h,VtEncoder.cpp,FrameSource.h,TestPatternSource.h,TestPatternSource.cpp}`, `autotests/MacVtEncoderTest.cpp`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Produces: `class VtEncoder` with `struct Config { QSize size; int frameRate; quint8 quality; VideoCodec codec; }`, `bool open(const Config &, Output, QString *)`, `close()`, `isOpen()`, `config()`, `bool encode(CVPixelBufferRef, qint64 timeUs)`, `requestKeyFrame()`, `setQuality(quint8)`, `setFrameRate(int)`, `flush()`, `static int bitRate(QSize, int, quint8)`. `Output` is `std::function<void(const QByteArray &annexB, bool keyFrame)>`, called on a VideoToolbox thread.
- Produces: `class FrameSource` (`struct Geometry { QSize pixels; QRect points; QString name; }`, `start(int frameRate, Frame, Failed)`, `stop()`), `class TestPatternSource : FrameSource` (`explicit TestPatternSource(QSize = {1920, 1080})`). Plan 2b's ScreenCaptureKit source implements `FrameSource`.

- [ ] **Step 1: Write the failing test**

`autotests/MacVtEncoderTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QElapsedTimer>
#include <QMutex>
#include <QTest>

#include "TestPatternSource.h"
#include "VtEncoder.h"

using namespace KRdp;

namespace
{
struct Packet {
    QByteArray data;
    bool key = false;
};

int firstNalType(const QByteArray &data, bool hevc)
{
    if (data.size() < 5 || !data.startsWith(QByteArray("\0\0\0\1", 4))) return -1;
    return hevc ? (quint8(data[4]) >> 1) & 0x3f : quint8(data[4]) & 0x1f;
}
}

class MacVtEncoderTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void bitRateFollowsQualityAndSize()
    {
        QVERIFY(VtEncoder::bitRate({1920, 1080}, 60, 100) > VtEncoder::bitRate({1920, 1080}, 60, 20));
        QVERIFY(VtEncoder::bitRate({3840, 2160}, 60, 80) > VtEncoder::bitRate({1920, 1080}, 60, 80));
        QCOMPARE(VtEncoder::bitRate({16, 16}, 1, 0), 500000);
    }

    void keyframesCarryParameterSets_data()
    {
        QTest::addColumn<bool>("hevc");
        QTest::newRow("h264") << false;
        QTest::newRow("hevc") << true;
    }

    void keyframesCarryParameterSets()
    {
        QFETCH(bool, hevc);
        QMutex mutex;
        QList<Packet> packets;
        VtEncoder encoder;
        QString error;
        QVERIFY2(encoder.open({QSize(640, 480), 30, 80, hevc ? VideoCodec::Hevc : VideoCodec::Avc420},
                              [&](const QByteArray &data, bool key) {
                                  QMutexLocker lock(&mutex);
                                  packets.append({data, key});
                              },
                              &error),
                 qPrintable(error));
        TestPatternSource source(QSize(640, 480));
        int sent = 0;
        source.start(
            30,
            [&](CVPixelBufferRef image, const FrameSource::Geometry &) {
                if (sent == 5) encoder.requestKeyFrame();
                if (sent < 8) encoder.encode(image, ++sent * 33333);
            },
            {});
        QTRY_COMPARE_WITH_TIMEOUT(sent, 8, 5000);
        source.stop();
        encoder.flush();
        QMutexLocker lock(&mutex);
        QCOMPARE(packets.size(), 8);
        const int parameterSet = hevc ? 32 : 7; // VPS, SPS
        QVERIFY(packets[0].key);
        QCOMPARE(firstNalType(packets[0].data, hevc), parameterSet);
        QVERIFY(!packets[1].key);
        QVERIFY(firstNalType(packets[1].data, hevc) >= 0);
        QVERIFY(firstNalType(packets[1].data, hevc) != parameterSet);
        QVERIFY(packets[5].key);
        QCOMPARE(firstNalType(packets[5].data, hevc), parameterSet);
    }

    void otherCodecsAreRefused()
    {
        VtEncoder encoder;
        QString error;
        QVERIFY(!encoder.open({QSize(640, 480), 30, 80, VideoCodec::Av1}, {}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!encoder.isOpen());
    }
};

QTEST_GUILESS_MAIN(MacVtEncoderTest)
#include "MacVtEncoderTest.moc"
```

Append to `autotests/MacTests.cmake`:

```cmake
krdp_mac_test(MacVtEncoderTest LINK KRdpMacWorker)
```

Add `MacVtEncoderTest` to `KRDP_TEST_LABEL_gpu`.

Append to `server/mac/CMakeLists.txt`:

```cmake
target_sources(KRdpMacWorker PRIVATE VtEncoder.cpp TestPatternSource.cpp)
target_link_libraries(KRdpMacWorker PUBLIC KRdp "-framework CoreFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox")
```

- [ ] **Step 2: Sync and build on the Mac, expect failure**

Expected: CMake cannot find `VtEncoder.cpp`.

- [ ] **Step 3: Implement**

`server/mac/VtEncoder.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QSize>
#include <QString>

#include <functional>

#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include "VideoCodec.h"

namespace KRdp
{
/** One hardware VideoToolbox encoder: H.264 or HEVC, no frame reordering, Annex B output. */
class VtEncoder
{
public:
    struct Config {
        QSize size;
        int frameRate = 60;
        quint8 quality = 80;
        VideoCodec codec = VideoCodec::Avc420; ///< Avc420 or Hevc
    };
    /** Called on a VideoToolbox thread. Keyframes start with their parameter sets. */
    using Output = std::function<void(const QByteArray &annexB, bool keyFrame)>;

    VtEncoder() = default;
    ~VtEncoder();
    VtEncoder(const VtEncoder &) = delete;
    VtEncoder &operator=(const VtEncoder &) = delete;

    bool open(const Config &config, Output output, QString *error);
    void close();
    bool isOpen() const { return m_session != nullptr; }
    Config config() const { return m_config; }

    /** \a image must have config().size. The first frame after open() is a keyframe. */
    bool encode(CVPixelBufferRef image, qint64 timeUs);
    void requestKeyFrame() { m_keyFrameWanted = true; }
    void setQuality(quint8 quality);
    void setFrameRate(int frameRate);
    /** Wait for every frame handed to encode() to reach the output. */
    void flush();

    /** The target bit rate for a size, rate and quality (0..100): 0.02 to 0.12 bits per pixel. */
    static int bitRate(QSize size, int frameRate, quint8 quality);

private:
    void setNumber(CFStringRef key, int value);

    VTCompressionSessionRef m_session = nullptr;
    Config m_config;
    Output m_output;
    bool m_keyFrameWanted = false;
};
}
```

`server/mac/VtEncoder.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "VtEncoder.h"

#include <CoreMedia/CoreMedia.h>

#include <algorithm>

namespace KRdp
{
namespace
{
const QByteArray StartCode = QByteArray::fromRawData("\0\0\0\1", 4);

bool isKeyFrame(CMSampleBufferRef sample)
{
    const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (!attachments || CFArrayGetCount(attachments) == 0) return true;
    const auto first = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
    return !CFDictionaryContainsKey(first, kCMSampleAttachmentKey_NotSync);
}

/** Length-prefixed (4 byte) NAL units to Annex B, parameter sets in front of a keyframe. */
QByteArray annexB(CMSampleBufferRef sample, bool hevc, bool keyFrame)
{
    QByteArray result;
    if (keyFrame) {
        const CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
        size_t count = 0;
        const auto read = [format, hevc](size_t index, const uint8_t **set, size_t *size, size_t *total) {
            return hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, index, set, size, total, nullptr)
                        : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, index, set, size, total, nullptr);
        };
        if (read(0, nullptr, nullptr, &count) != noErr) return {};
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
    while (offset + 4 <= data.size()) {
        quint32 length = 0;
        for (int i = 0; i < 4; ++i) length = (length << 8) | quint8(data[offset + i]);
        offset += 4;
        if (qsizetype(length) > data.size() - offset) return {};
        result += StartCode;
        result.append(data.constData() + offset, qsizetype(length));
        offset += qsizetype(length);
    }
    return result;
}
}

VtEncoder::~VtEncoder()
{
    close();
}

int VtEncoder::bitRate(QSize size, int frameRate, quint8 quality)
{
    const double bitsPerPixel = 0.02 + 0.10 * std::min<int>(quality, 100) / 100.0;
    const double rate = double(size.width()) * size.height() * std::max(frameRate, 1) * bitsPerPixel;
    return int(std::clamp(rate, 500000.0, 200000000.0));
}

void VtEncoder::setNumber(CFStringRef key, int value)
{
    if (!m_session) return;
    CFNumberRef number = CFNumberCreate(nullptr, kCFNumberIntType, &value);
    VTSessionSetProperty(m_session, key, number);
    CFRelease(number);
}

bool VtEncoder::open(const Config &config, Output output, QString *error)
{
    close();
    const bool hevc = config.codec == VideoCodec::Hevc;
    if ((!hevc && config.codec != VideoCodec::Avc420) || config.size.isEmpty()) {
        if (error) *error = QStringLiteral("unsupported encoder configuration");
        return false;
    }
    const void *keys[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder};
    const void *values[] = {kCFBooleanTrue};
    CFDictionaryRef specification = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = VTCompressionSessionCreate(nullptr, config.size.width(), config.size.height(),
                                                       hevc ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264, specification, nullptr,
                                                       nullptr, nullptr, nullptr, &m_session);
    CFRelease(specification);
    if (status != noErr) {
        m_session = nullptr;
        if (error) *error = QStringLiteral("VideoToolbox refused the encoder (status %1)").arg(int(status));
        return false;
    }
    m_config = config;
    m_output = std::move(output);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue);
    VTSessionSetProperty(m_session, kVTCompressionPropertyKey_ProfileLevel,
                         hevc ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel);
    // Keyframes come on request (a new client, a lost frame), with a slow refresh behind them.
    setNumber(kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, 60);
    setNumber(kVTCompressionPropertyKey_ExpectedFrameRate, config.frameRate);
    setNumber(kVTCompressionPropertyKey_AverageBitRate, bitRate(config.size, config.frameRate, config.quality));
    VTCompressionSessionPrepareToEncodeFrames(m_session);
    m_keyFrameWanted = true;
    return true;
}

void VtEncoder::close()
{
    if (!m_session) return;
    VTCompressionSessionCompleteFrames(m_session, kCMTimeInvalid); // no output callback runs after this
    VTCompressionSessionInvalidate(m_session);
    CFRelease(m_session);
    m_session = nullptr;
    m_output = {};
}

bool VtEncoder::encode(CVPixelBufferRef image, qint64 timeUs)
{
    if (!m_session || !image) return false;
    CFDictionaryRef options = nullptr;
    if (m_keyFrameWanted) {
        const void *keys[] = {kVTEncodeFrameOptionKey_ForceKeyFrame};
        const void *values[] = {kCFBooleanTrue};
        options = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    }
    const bool hevc = m_config.codec == VideoCodec::Hevc;
    const Output output = m_output;
    const OSStatus status = VTCompressionSessionEncodeFrameWithOutputHandler(
        m_session, image, CMTimeMake(timeUs, 1000000), kCMTimeInvalid, options, nullptr,
        ^(OSStatus result, VTEncodeInfoFlags, CMSampleBufferRef sample) {
            if (result != noErr || !sample || !output) return;
            const bool key = isKeyFrame(sample);
            const QByteArray data = annexB(sample, hevc, key);
            if (!data.isEmpty()) output(data, key);
        });
    if (options) CFRelease(options);
    if (status != noErr) return false;
    m_keyFrameWanted = false;
    return true;
}

void VtEncoder::setQuality(quint8 quality)
{
    if (quality == m_config.quality) return;
    m_config.quality = quality;
    setNumber(kVTCompressionPropertyKey_AverageBitRate, bitRate(m_config.size, m_config.frameRate, m_config.quality));
}

void VtEncoder::setFrameRate(int frameRate)
{
    if (frameRate == m_config.frameRate) return;
    m_config.frameRate = frameRate;
    setNumber(kVTCompressionPropertyKey_ExpectedFrameRate, frameRate);
    setNumber(kVTCompressionPropertyKey_AverageBitRate, bitRate(m_config.size, m_config.frameRate, m_config.quality));
}

void VtEncoder::flush()
{
    if (m_session) VTCompressionSessionCompleteFrames(m_session, kCMTimeInvalid);
}
}
```

`server/mac/FrameSource.h`:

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
 * run on the worker's main thread. A source that loses its screen keeps trying by itself and only reports the
 * reason once through \a failed.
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
    using Frame = std::function<void(CVPixelBufferRef image, const Geometry &geometry)>;
    using Failed = std::function<void(const QString &reason)>;

    virtual ~FrameSource() = default;
    virtual void start(int frameRate, Frame frame, Failed failed) = 0;
    virtual void stop() = 0;
};
}
```

`server/mac/TestPatternSource.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QTimer>

#include "FrameSource.h"

namespace KRdp
{
/** A test card with a moving bar, 1920x1080 NV12. Proves login, admission, encode and display without any
 * screen recording permission. */
class TestPatternSource : public QObject, public FrameSource
{
    Q_OBJECT
public:
    explicit TestPatternSource(QSize size = QSize(1920, 1080));
    ~TestPatternSource() override;
    void start(int frameRate, Frame frame, Failed failed) override;
    void stop() override;

private:
    void deliver();

    QSize m_size;
    QTimer m_timer;
    Frame m_frame;
    CVPixelBufferPoolRef m_pool = nullptr;
    int m_step = 0;
};
}
```

`server/mac/TestPatternSource.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "TestPatternSource.h"

#include <cstring>

namespace KRdp
{
namespace
{
CFNumberRef number(int value)
{
    return CFNumberCreate(nullptr, kCFNumberIntType, &value);
}
}

TestPatternSource::TestPatternSource(QSize size)
    : m_size(size)
{
    connect(&m_timer, &QTimer::timeout, this, &TestPatternSource::deliver);
    CFNumberRef width = number(size.width());
    CFNumberRef height = number(size.height());
    CFNumberRef format = number(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
    CFDictionaryRef surface = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *keys[] = {kCVPixelBufferWidthKey, kCVPixelBufferHeightKey, kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferIOSurfacePropertiesKey};
    const void *values[] = {width, height, format, surface};
    CFDictionaryRef attributes = CFDictionaryCreate(nullptr, keys, values, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CVPixelBufferPoolCreate(nullptr, nullptr, attributes, &m_pool);
    CFRelease(attributes);
    CFRelease(surface);
    CFRelease(format);
    CFRelease(height);
    CFRelease(width);
}

TestPatternSource::~TestPatternSource()
{
    if (m_pool) CVPixelBufferPoolRelease(m_pool);
}

void TestPatternSource::start(int frameRate, Frame frame, Failed failed)
{
    m_frame = std::move(frame);
    if (!m_pool) {
        if (failed) failed(QStringLiteral("cannot create pixel buffers"));
        return;
    }
    m_timer.start(1000 / qBound(1, frameRate, 60));
}

void TestPatternSource::stop()
{
    m_timer.stop();
}

void TestPatternSource::deliver()
{
    CVPixelBufferRef buffer = nullptr;
    if (CVPixelBufferPoolCreatePixelBuffer(nullptr, m_pool, &buffer) != kCVReturnSuccess) return;
    CVPixelBufferLockBaseAddress(buffer, 0);
    auto *luma = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0));
    const size_t lumaStride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
    const int width = m_size.width();
    const int bar = (m_step++ * 8) % width;
    for (int y = 0; y < m_size.height(); ++y) {
        // Eight grey steps, then the bar on top.
        for (int x = 0; x < width; ++x) luma[y * lumaStride + x] = uint8_t(16 + (x * 8 / width) * 27);
        std::memset(luma + y * lumaStride + bar, 235, size_t(qMin(16, width - bar)));
    }
    auto *chroma = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 1));
    std::memset(chroma, 128, CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) * size_t(m_size.height() / 2));
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    if (m_frame) m_frame(buffer, Geometry{m_size, QRect(QPoint(0, 0), m_size), QStringLiteral("TestCard")});
    CVPixelBufferRelease(buffer);
}
}
```

- [ ] **Step 4: Sync, build and test on the Mac**

Expected: `MacVtEncoderTest` passes for both rows (`h264`, `hevc`).

- [ ] **Step 5: Commit**

```bash
git add server/mac autotests
git commit -m "macOS VideoToolbox H.264/HEVC encoder and a test-card frame source" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 9: The capture worker and its signed app bundle

**Built and tested:** Mac. **Untested:** the worker against a root broker and the gate's signature check (Task 10); input injection (the 2a sink only counts events). `EncoderStats` is not sent, so the client's encoder timing figures stay empty.

**Files:**
- Create: `server/mac/{InputSink.h,MacWorker.h,MacWorker.cpp,workermain.cpp,worker-Info.plist.in,worker.entitlements}`, `autotests/MacWorkerTest.cpp`
- Modify: `server/mac/CMakeLists.txt`, `autotests/MacTests.cmake`, `autotests/TestLabels.cmake`

**Interfaces:**
- Consumes: `VtEncoder`, `FrameSource`, `TestPatternSource` (Task 8), `BrokerLink`, `MacWorkerGate::helloToken()` (Task 6), `MacConsoleSeat::sessionId()` (Task 7), `ConsoleWorkerOutbox`, `EncoderSupport::probe()`.
- Produces: `class InputSink { virtual void inject(const ConsoleWorkerWire::Input &, const QPointF &globalPoint) = 0; virtual void releaseAll() = 0; }`; `class MacWorker` (`MacWorker(std::unique_ptr<FrameSource>, std::unique_ptr<InputSink>, const ConsoleWorkerWire::EncoderCaps &, QObject * = nullptr)`, `bool start(qintptr socketDescriptor, quint32 uid)`, signal `finished(int)`); bundle `farside-worker.app` (identifier `io.github.westers.farside.worker`).

- [ ] **Step 1: Write the failing test**

`autotests/MacWorkerTest.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include <unistd.h>

#include "ConsoleWorkerEndpoint.h"
#include "LocalPair.h"
#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"
#include "MacWorker.h"
#include "TestPatternSource.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;

namespace
{
/** A 2x ("Retina") screen at (100, 50): 640x480 pixels shown as 320x240 points. */
class ScaledSource : public FrameSource
{
public:
    void start(int frameRate, Frame frame, Failed failed) override
    {
        m_pattern.start(
            frameRate,
            [frame](CVPixelBufferRef image, const Geometry &geometry) {
                frame(image, Geometry{geometry.pixels, QRect(100, 50, 320, 240), QStringLiteral("Scaled")});
            },
            std::move(failed));
    }
    void stop() override { m_pattern.stop(); }

private:
    TestPatternSource m_pattern{QSize(640, 480)};
};

struct InputLog {
    QList<QPointF> positions;
    int releases = 0;
};

class FakeInput : public InputSink
{
public:
    explicit FakeInput(InputLog &log)
        : m_log(log)
    {
    }
    void inject(const Wire::Input &, const QPointF &position) override { m_log.positions.append(position); }
    void releaseAll() override { ++m_log.releases; }

private:
    InputLog &m_log;
};

struct Rig {
    QTemporaryDir directory;
    InputLog input;
    QLocalSocket broker;
    Wire::Deframer deframer;
    QList<Wire::Record> records;
    std::unique_ptr<MacWorker> worker;

    Rig()
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<ScaledSource>(), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        worker->start(pair.client, 501);
    }
    void pump()
    {
        deframer.feed(broker.readAll());
        while (const auto record = deframer.next()) records.append(*record);
    }
    bool saw(Wire::Kind kind)
    {
        pump();
        return std::any_of(records.cbegin(), records.cend(), [kind](const auto &record) { return record.kind == kind; });
    }
    std::optional<VideoFrame> lastFrame()
    {
        pump();
        for (auto it = records.crbegin(); it != records.crend(); ++it) {
            if (const auto frame = Wire::videoFrame(*it)) return frame;
        }
        return std::nullopt;
    }
};
}

class MacWorkerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void greetsThenDescribesThenSendsPictures()
    {
        Rig rig;
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        for (const auto &record : rig.records) {
            if (record.kind == Wire::Kind::Ready) break;
            QVERIFY(!Wire::outputs(record));
        }
        const auto hello = Wire::hello(rig.records.first());
        QVERIFY(hello);
        QCOMPARE(hello->sessionId, QStringLiteral("console-501"));
        QCOMPARE(hello->uid, 501u);
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(rig.lastFrame()->size, QSize(640, 480));
        QCOMPARE(rig.lastFrame()->monitors.size(), 1);
        QCOMPARE(rig.lastFrame()->monitors.first().geometry, QRect(0, 0, 640, 480));
        bool described = false;
        for (const auto &record : rig.records) {
            if (const auto outputs = Wire::outputs(record)) {
                described = true;
                QCOMPARE(outputs->monitors.first().scale, 2.0);
                QCOMPARE(outputs->compositorOrigin, QPoint(100, 50));
            }
        }
        QVERIFY(described);
    }

    // The real broker side: it drops a worker that sends anything but capabilities and reports before Ready.
    void theBrokersEndpointAcceptsIt()
    {
        QTemporaryDir directory;
        const quint32 uid = quint32(::getuid());
        ConsoleWorkerEndpoint endpoint;
        QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
        QSignalSpy frames(&endpoint, &ConsoleWorkerEndpoint::frameReceived);
        QSignalSpy outputs(&endpoint, &ConsoleWorkerEndpoint::outputsReceived);
        const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, MacConsoleSeat::sessionId(uid), uid};
        QVERIFY(endpoint.expect(QStringLiteral("launchd-1"), target, MacWorkerGate::helloToken()));
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(endpoint.adopt(pair.server));
        InputLog input;
        MacWorker worker(std::make_unique<ScaledSource>(), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        QVERIFY(worker.start(pair.client, uid));
        QTRY_VERIFY(frames.size() > 0);
        QVERIFY(endpoint.ready());
        QCOMPARE(outputs.size(), 1);
        QCOMPARE(errors.size(), 0);
    }

    void followsTheEncoderConfigOnlyForTheActiveGeneration()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        Wire::EncoderConfig config;
        config.generation = 7;
        config.codec = VideoCodec::Hevc;
        rig.broker.write(Wire::frame(config)); // no controller yet: ignored
        rig.broker.write(Wire::frame(Wire::ControlState{7, true}));
        QTest::qWait(200);
        QCOMPARE(*rig.lastFrame()->codec, VideoCodec::Avc420);
        rig.broker.write(Wire::frame(config));
        QTRY_COMPARE(*rig.lastFrame()->codec, VideoCodec::Hevc);
    }

    void inputIsMappedToPointsAndNeedsControl()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        Wire::Input input;
        input.type = Wire::Input::Type::Mouse;
        input.eventType = QEvent::MouseMove;
        input.position = QPointF(200, 100);
        rig.broker.write(Wire::frame(input)); // nobody has control
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        rig.broker.write(Wire::frame(input));
        QTRY_COMPARE(rig.input.positions.size(), 1);
        QCOMPARE(rig.input.positions.first(), QPointF(200, 100)); // (100, 50) + (200, 100) / 2
        const int before = rig.input.releases;
        rig.broker.write(Wire::frame(Wire::ControlState{2, false}));
        QTRY_COMPARE(rig.input.releases, before + 1);
    }

    void featuresItDoesNotHaveDoNotEndIt()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::TopologyQuery));
        rig.broker.write(Wire::frame(Wire::Media{true, false}));
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        const qsizetype seen = rig.records.size();
        QTRY_VERIFY((rig.pump(), rig.records.size() > seen + 5));
        QCOMPARE(finished.size(), 0);
    }

    void stopAndALostBrokerEndIt()
    {
        {
            Rig rig;
            QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
            rig.broker.write(Wire::frame(Wire::Kind::Stop));
            QTRY_COMPARE(finished.size(), 1);
            QCOMPARE(finished.first().first().toInt(), 0);
        }
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.abort();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
    }
};

QTEST_GUILESS_MAIN(MacWorkerTest)
#include "MacWorkerTest.moc"
```

Append to `autotests/MacTests.cmake`:

```cmake
krdp_mac_test(MacWorkerTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
```

Add `MacWorkerTest` to `KRDP_TEST_LABEL_gpu`.

Append to `server/mac/CMakeLists.txt`:

```cmake
target_sources(KRdpMacWorker PRIVATE MacWorker.cpp)
target_link_libraries(KRdpMacWorker PUBLIC Qt6::Gui Qt6::Network)

set(FARSIDE_CODESIGN_IDENTITY "-" CACHE STRING "codesign identity of the capture worker (- = ad hoc)")
add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)
target_link_libraries(farside-worker PRIVATE KRdpMacWorker KRdp Qt6::Core)
set_target_properties(farside-worker PROPERTIES MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/worker-Info.plist.in)
add_custom_command(TARGET farside-worker POST_BUILD
    COMMAND codesign --force --sign "${FARSIDE_CODESIGN_IDENTITY}" --options runtime
            --entitlements ${CMAKE_CURRENT_SOURCE_DIR}/worker.entitlements $<TARGET_BUNDLE_DIR:farside-worker>
    VERBATIM)
```

- [ ] **Step 2: Sync and build on the Mac, expect failure**

Expected: CMake cannot find `MacWorker.cpp`.

- [ ] **Step 3: Implement**

`server/mac/InputSink.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QPointF>

#include "ConsoleWorkerWire.h"

namespace KRdp
{
/** Where the Mac worker puts the client's input. \a position is already in global points. */
class InputSink
{
public:
    virtual ~InputSink() = default;
    virtual void inject(const ConsoleWorkerWire::Input &input, const QPointF &position) = 0;
    /** Release every key and button still down. */
    virtual void releaseAll() = 0;
};
}
```

`server/mac/MacWorker.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QObject>
#include <QPointF>
#include <QTimer>

#include <memory>
#include <optional>

#include "ConsoleWorkerOutbox.h"
#include "ConsoleWorkerWire.h"
#include "FrameSource.h"
#include "InputSink.h"
#include "VtEncoder.h"

namespace KRdp
{
/**
 * The capture worker of a Mac desktop: the broker protocol of ConsoleWorkerWire over a connection that is already
 * established (BrokerLink), one screen from a FrameSource through a VtEncoder, input to an InputSink. Records for
 * features this worker does not have (clipboard, sound, devices, monitor changes) are ignored.
 */
class MacWorker : public QObject
{
    Q_OBJECT
public:
    MacWorker(std::unique_ptr<FrameSource> source, std::unique_ptr<InputSink> input, const ConsoleWorkerWire::EncoderCaps &caps,
              QObject *parent = nullptr);
    ~MacWorker() override;

    /** Takes over \a socketDescriptor and greets the broker as \a uid's desktop. False when it cannot be used. */
    bool start(qintptr socketDescriptor, quint32 uid);

Q_SIGNALS:
    /** The worker is done: 0 when the broker asked it to stop. The process exits and launchd starts a new one. */
    void finished(int exitCode);

private:
    void readBroker();
    void handle(const ConsoleWorkerWire::Record &record);
    void applyConfig(const ConsoleWorkerWire::EncoderConfig &config);
    void resetConfig();
    void capture(CVPixelBufferRef image, const FrameSource::Geometry &geometry);
    bool openEncoder(const FrameSource::Geometry &geometry);
    void send(const QByteArray &record);
    QPointF globalPoint(const QPointF &pixels) const;
    void finish(int exitCode);

    std::unique_ptr<FrameSource> m_source;
    std::unique_ptr<InputSink> m_input;
    ConsoleWorkerWire::EncoderCaps m_caps;
    QLocalSocket m_socket;
    ConsoleWorkerWire::Deframer m_deframer;
    ConsoleWorkerOutbox m_outbox;
    QTimer m_heartbeat;
    QElapsedTimer m_clock;
    VtEncoder m_encoder;
    quint64 m_encoderEpoch = 0; // frames of a closed encoder are dropped
    FrameSource::Geometry m_geometry;
    std::optional<ConsoleWorkerWire::Outputs> m_pendingOutputs;
    ConsoleWorkerWire::ControlState m_control;
    VideoCodec m_codec = VideoCodec::Avc420;
    int m_frameRate = 60;
    quint8 m_quality = 80;
    bool m_finished = false;
};
}
```

`server/mac/MacWorker.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacWorker.h"

#include <QDebug>

#include <unistd.h>

#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"

namespace KRdp
{
namespace
{
/** The broker's queue limit for video: past this the newest frame is dropped and a keyframe follows. */
constexpr qint64 MaxVideoBacklogBytes = 8 * 1024 * 1024;
}

MacWorker::MacWorker(std::unique_ptr<FrameSource> source, std::unique_ptr<InputSink> input, const ConsoleWorkerWire::EncoderCaps &caps, QObject *parent)
    : QObject(parent)
    , m_source(std::move(source))
    , m_input(std::move(input))
    , m_caps(caps)
    , m_outbox([this](const QByteArray &record) { send(record); })
{
    m_heartbeat.setInterval(ConsoleWorkerWire::HeartbeatIntervalMs);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] { m_outbox.heartbeat(); });
    connect(&m_socket, &QLocalSocket::readyRead, this, &MacWorker::readBroker);
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] { finish(1); });
}

MacWorker::~MacWorker()
{
    m_source->stop();
    m_encoder.close();
    m_socket.disconnect(this);
}

bool MacWorker::start(qintptr socketDescriptor, quint32 uid)
{
    if (!m_socket.setSocketDescriptor(socketDescriptor)) {
        ::close(int(socketDescriptor));
        return false;
    }
    m_clock.start();
    m_outbox.hello({MacConsoleSeat::sessionId(uid), uid, MacWorkerGate::helloToken()});
    m_outbox.caps(m_caps);
    m_heartbeat.start();
    m_source->start(
        m_frameRate,
        [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
        [](const QString &reason) { qWarning().noquote() << "Screen capture:" << reason; });
    return true;
}

void MacWorker::send(const QByteArray &record)
{
    if (m_socket.state() == QLocalSocket::ConnectedState) {
        m_socket.write(record);
    }
}

bool MacWorker::openEncoder(const FrameSource::Geometry &geometry)
{
    const quint64 epoch = ++m_encoderEpoch;
    const VideoCodec codec = m_codec;
    const QSize size = geometry.pixels;
    QString error;
    const bool opened = m_encoder.open(
        {size, m_frameRate, m_quality, codec},
        [this, epoch, codec, size](const QByteArray &data, bool keyFrame) {
            QMetaObject::invokeMethod(
                this,
                [this, epoch, codec, size, data, keyFrame] {
                    if (epoch != m_encoderEpoch || m_finished) return;
                    m_outbox.ready(); // the first encoded picture confirms capture
                    // The broker drops a worker that describes its screens before Ready.
                    if (m_pendingOutputs) {
                        send(ConsoleWorkerWire::frame(*std::exchange(m_pendingOutputs, std::nullopt)));
                    }
                    VideoFrame frame;
                    frame.size = size;
                    frame.data = data;
                    frame.isKeyFrame = keyFrame;
                    frame.codec = codec;
                    // RDPGFX monitor rectangles describe encoded pixels, not the screen's points.
                    frame.monitors = {{QRect(QPoint(0, 0), size), true}};
                    send(ConsoleWorkerWire::frame(frame));
                },
                Qt::QueuedConnection);
        },
        &error);
    if (!opened) {
        send(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error,
                                      QByteArray(ConsoleWorkerWire::EncoderFailedError.data()) + ": " + error.toUtf8()));
        return false;
    }
    m_outbox.report({ConsoleWorkerWire::EncoderReport::Event::Backend, codec, true});
    return true;
}

void MacWorker::capture(CVPixelBufferRef image, const FrameSource::Geometry &geometry)
{
    if (m_finished) return;
    const bool changed = geometry != m_geometry;
    if (changed) {
        m_geometry = geometry;
        ConsoleWorkerWire::Outputs outputs;
        outputs.monitors.append({geometry.name, QRect(QPoint(0, 0), geometry.points.size()),
                                 geometry.points.width() ? double(geometry.pixels.width()) / geometry.points.width() : 1.0, true});
        outputs.compositorOrigin = geometry.points.topLeft();
        m_pendingOutputs = outputs; // sent with the next picture
    }
    if (!m_encoder.isOpen() || m_encoder.config().size != geometry.pixels || m_encoder.config().codec != m_codec) {
        if (!openEncoder(geometry)) {
            finish(1);
            return;
        }
    }
    if (m_socket.bytesToWrite() > MaxVideoBacklogBytes) {
        m_encoder.requestKeyFrame();
        return;
    }
    m_encoder.encode(image, m_clock.nsecsElapsed() / 1000);
}

void MacWorker::readBroker()
{
    m_deframer.feed(m_socket.readAll());
    while (const auto record = m_deframer.next()) {
        handle(*record);
        if (m_finished) return;
    }
    if (m_deframer.overflowed() || m_deframer.takeInvalidCount() != 0) {
        qWarning() << "Invalid record from the broker (is it the paired version?)";
        finish(1);
    }
}

void MacWorker::handle(const ConsoleWorkerWire::Record &record)
{
    using ConsoleWorkerWire::Kind;
    if (record.kind == Kind::Stop) {
        finish(0);
    } else if (record.kind == Kind::RequestKeyFrame) {
        m_encoder.requestKeyFrame();
    } else if (const auto state = ConsoleWorkerWire::controlState(record)) {
        if (*state != m_control) {
            m_control = *state;
            m_input->releaseAll();
            resetConfig();
        }
    } else if (const auto config = ConsoleWorkerWire::encoderConfig(record)) {
        if (m_control.active && config->generation == m_control.generation) applyConfig(*config);
    } else if (const auto quality = ConsoleWorkerWire::videoQuality(record)) {
        if (m_control.active && quality->generation == m_control.generation) {
            m_quality = quality->quality;
            m_encoder.setQuality(m_quality);
        }
    } else if (const auto input = ConsoleWorkerWire::input(record)) {
        if (m_control.active) {
            m_input->inject(*input, globalPoint(input->position));
        }
    }
    // Everything else is a feature this worker does not have: ignored, never an error.
}

QPointF MacWorker::globalPoint(const QPointF &pixels) const
{
    // The client points at pixels of the picture; input is posted in the screen's global points.
    if (m_geometry.pixels.isEmpty()) {
        return {};
    }
    return QPointF(m_geometry.points.x() + pixels.x() * m_geometry.points.width() / m_geometry.pixels.width(),
                   m_geometry.points.y() + pixels.y() * m_geometry.points.height() / m_geometry.pixels.height());
}

void MacWorker::applyConfig(const ConsoleWorkerWire::EncoderConfig &config)
{
    const VideoCodec codec = config.codec == VideoCodec::Hevc ? VideoCodec::Hevc : VideoCodec::Avc420;
    int frameRate = qBound(1, int(config.frameRate), 60);
    if (config.settings && config.settings->maxFrameRate > 0) frameRate = qMin(frameRate, config.settings->maxFrameRate);
    if (codec != m_codec) {
        m_codec = codec; // the next picture reopens the encoder, starting with a keyframe
    }
    if (frameRate != m_frameRate) {
        m_frameRate = frameRate;
        m_encoder.setFrameRate(frameRate);
        m_source->start(
            m_frameRate,
            [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
            [](const QString &reason) { qWarning().noquote() << "Screen capture:" << reason; });
    }
}

void MacWorker::resetConfig()
{
    m_quality = 80;
    m_encoder.setQuality(m_quality);
    applyConfig({});
}

void MacWorker::finish(int exitCode)
{
    if (m_finished) return;
    m_finished = true;
    m_heartbeat.stop();
    m_source->stop();
    m_encoder.close();
    m_input->releaseAll();
    Q_EMIT finished(exitCode);
}
}
```

`server/mac/workermain.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// farside-worker: started by launchd in the console user's session, connects to the broker and retries until
// one is there that expects it.
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QTimer>

#include <memory>

#include <unistd.h>

#include "BrokerLink.h"
#include "EncoderSupport.h"
#include "MacWorker.h"
#include "TestPatternSource.h"

namespace
{
/** Input arrives with the screen capture work: this build only counts it. */
class LoggingInput final : public KRdp::InputSink
{
public:
    void inject(const KRdp::ConsoleWorkerWire::Input &input, const QPointF &) override
    {
        // Never the key or the text: a password is typed through here.
        if (++m_events % 100 == 1) qInfo() << "Input received; last type" << int(input.type) << "total" << m_events;
    }
    void releaseAll() override {}

private:
    quint64 m_events = 0;
};
}

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("farside-worker"));
    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption directoryOption(QStringLiteral("runtime-directory"), QStringLiteral("The broker's socket directory."),
                                             QStringLiteral("path"), QStringLiteral("/private/var/run/farside"));
    parser.addOption(directoryOption);
    parser.process(application);

    const KRdp::EncoderSupport::Probe &probe = KRdp::EncoderSupport::probe();
    std::unique_ptr<KRdp::MacWorker> worker;
    QTimer retry;
    retry.setInterval(1000);
    QString lastError;
    const auto attempt = [&] {
        QString error;
        const int fd = KRdp::BrokerLink::connectToBroker(parser.value(directoryOption), 0, &error);
        if (fd < 0) {
            if (error != lastError) qInfo().noquote() << "Waiting for the broker:" << error;
            lastError = error;
            return;
        }
        retry.stop();
        worker = std::make_unique<KRdp::MacWorker>(std::make_unique<KRdp::TestPatternSource>(), std::make_unique<LoggingInput>(),
                                                   KRdp::ConsoleWorkerWire::EncoderCaps{probe.encoders, false, probe.renderNode});
        QObject::connect(worker.get(), &KRdp::MacWorker::finished, &application, [&application](int code) {
            // A pause before launchd restarts us, so a refusing broker is not hammered.
            QTimer::singleShot(1000, &application, [code] { QCoreApplication::exit(code); });
        });
        if (!worker->start(fd, quint32(::getuid()))) QCoreApplication::exit(1);
    };
    QObject::connect(&retry, &QTimer::timeout, &application, attempt);
    retry.start();
    QTimer::singleShot(0, &application, attempt);
    return application.exec();
}
```

`server/mac/worker-Info.plist.in`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleIdentifier</key><string>io.github.westers.farside.worker</string>
    <key>CFBundleExecutable</key><string>${MACOSX_BUNDLE_EXECUTABLE_NAME}</string>
    <key>CFBundleName</key><string>Farside Worker</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>${PROJECT_VERSION}</string>
    <key>LSUIElement</key><true/>
    <key>NSScreenCaptureUsageDescription</key><string>Farside shows this Mac's screen to the computer you connect from.</string>
</dict>
</plist>
```

`server/mac/worker.entitlements`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <!-- Test builds load unsigned Homebrew and build-tree libraries. Plan 6 removes this. -->
    <key>com.apple.security.cs.disable-library-validation</key><true/>
</dict>
</plist>
```

- [ ] **Step 4: Sync, build, test and check the signature on the Mac**

Expected: `MacWorkerTest` passes. Then:

```bash
ssh -o BatchMode=yes $MAC 'cd ~/dev/farside-spike/m2/build/bin && codesign --verify --strict farside-worker.app && codesign -d --verbose=2 farside-worker.app 2>&1 | grep -E "Identifier|flags"; farside-worker.app/Contents/MacOS/farside-worker --help | grep runtime-directory'
```

Expected: `Identifier=io.github.westers.farside.worker`, flags containing `runtime`, and the option listed (the bundle loads its libraries under the hardened runtime). Do not start the worker without `--help`.

- [ ] **Step 5: Run the Linux sets once more, then commit**

```bash
git add server/mac autotests
git commit -m "macOS capture worker: broker protocol, test-card picture, signed app bundle" \
  -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

### Task 10: Gates: Sol full suite and the live test from Buzz

**Built and tested:** Sol (full Linux suite), Mac and Buzz (live, with Steve). **Untested after it:** everything under "What Steve still cannot do".

**Files:**
- Create (outside the repository): `/home/westers/dev/farside/evidence/2026-12-08-macos-2a/` with the Sol results, the Mac ctest output and the live results.

- [ ] **Step 1: Sol full suite**

Read `/home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer/sol-gate.sh` first, to confirm which tree it archives and how it takes the label. Then:

```bash
cd /home/westers/dev/krdp/.work/macos-server
ssh -o BatchMode=yes sol 'bash -s -- plan2a' < /home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer/sol-gate.sh
```

Copy `totals.txt` and `results.txt` from `sol:/var/tmp/farside-mac1/` to the evidence folder. Expected: no failure that the plan 1 gate did not also have. Then clean up on Sol: `rm -rf -- /tmp/fm1 /tmp/fm1t /var/tmp/farside-mac1`.

- [ ] **Step 2: Full Mac run**

Sync, build and test on the Mac into a fresh build directory. Save the ctest output to the evidence folder.

- [ ] **Step 3: Live test (Steve at the Mac and at Buzz)**

An agent prepares; **Steve** runs anything with `sudo`. Terminal 1 on the Mac, logged in as the console user:

```bash
sudo ~/dev/farside-spike/m2/build/bin/farside-console-host \
  --worker ~/dev/farside-spike/m2/build/bin/farside-worker.app \
  --certificate /private/var/root/farside-test/server.crt --certificate-key /private/var/root/farside-test/server.key \
  --address 192.168.48.20
```

`--address 192.168.48.20` is required (ruling C11): the live-test broker is a root process with PAM sign-in, no rate limit and an ad hoc signed worker, so it binds the Mac's LAN address only, never all interfaces. The port defaults to 3391.

Operating notes: start terminal 1 (the broker) before terminal 2 (the worker). Rebuilding the worker bundle changes its code hash (cdhash), so restart the broker after every rebuild. Per-user settings are off on macOS (no `setUserSettingsReader`), so the host-wide quality and codec policy applies. Check the first-picture delay at L3: the default `MonitorCapturePolicy` could hold frames for up to 3 s because the Mac worker never answers a `TopologyQuery`.

Terminal 2, same user, no `sudo` (the loop stands in for launchd, plan 3):

```bash
while true; do ~/dev/farside-spike/m2/build/bin/farside-worker.app/Contents/MacOS/farside-worker; sleep 1; done
```

If macOS asks whether to allow incoming connections, allow it. Compare the certificate fingerprint in the broker log with the client's prompt. From Buzz connect to `192.168.48.20:3391`.

| # | Check | Pass when |
|---|---|---|
| L1 | Broker start | log names `videotoolbox` encoders, listens on 3391, generated a certificate |
| L2 | Worker joins | broker logs `Console worker connected` and `Console worker ready` |
| L3 | Farside client, Mac account password | grey test card with a moving white bar; client reports HEVC |
| L4 | Stock client (`xfreerdp` with `/gfx:AVC420`) | same picture, H.264 |
| L5 | Wrong password | refused; broker keeps running |
| L6 | A second local account, only if one already exists | refused with the owner-only reason |
| L7 | Stop the worker loop, then connect | disconnected with a reason within about 20 s, never a black window |
| L8 | `nc -U /private/var/run/farside/worker.sock` while connected | closed at once, one "Refused a worker connection" line, picture unaffected |
| L9 | Move the mouse and type in the client | worker logs `Input received` counts, never keys or text |
| L10 | Client UI (spec 4.7) | no clipboard, sound, microphone, camera, monitor-arrangement or replace-screens feature appears usable; record any that does as a client change for plan 2b |
| L11 | Disconnect and reconnect twice | picture returns each time |
| L12 | Ctrl-C both terminals | `lsof -i :3391` shows nothing; no `farside` process left |

The password is typed into the client only. It never goes into a command line or a log.

- [ ] **Step 4: Record and clean up**

Write the table with pass or fail and short log excerpts (no secrets) to the evidence folder. Check for new crash reports (`ls ~/Library/Logs/DiagnosticReports | grep -i farside`). `/private/var/root/farside-test` holds the test certificate; Steve removes it or keeps it for 2b.

## Plan 2b outline: the real screen and keyboard

Write it as its own plan after 2a's live gate. It consumes `FrameSource`, `InputSink` and `MacWorker` unchanged.

1. **ScreenCaptureKit `FrameSource`** (from `server-probe/capture.m`): 420v, even sizes, queue depth 5, main display only; restart on stream stop and display reconfiguration, with a watchdog; keep the last picture and encode it again on a keyframe request (SCK delivers only changes, and a new client must not wait for one). Mac tests for the restart logic with a fake stream.
2. **Evdev to macOS virtual-key table** with unit tests: Ctrl to Control, Alt to Option, Super to Command (spec 4.5); keypad, function, navigation and non-US keys.
3. **CGEvent `InputSink`**: HID event source and tap (as in `unlock.m`), modifier flags, drag event types, click count for double-click, scroll units, relative motion, release of every held key and button on disconnect (`PressedInputTracker`), keysym-only text through `CGEventKeyboardSetUnicodeString` (untested on the lock screen).
4. **Cursor shape** to `ConsoleWorkerOutbox::cursor`. Open choice: `NSCursor.currentSystemCursor` is deprecated ("will always be nil in a future version"); the alternative is `showsCursor` in the capture with the client cursor hidden.
5. **Permissions**: the worker requests Screen Recording and Accessibility, and the broker refuses with a reason when they are missing. An ad hoc rebuild changes the cdhash and loses both grants, so decide there on a self-made signing certificate (it moves part of plan 6 earlier).
6. **A hand-loaded LaunchAgent for testing** (`LimitLoadToSessionType Aqua`, from the spike plist). The installed one is plan 3.
7. **Live gate with Steve** (plan 2's "done"): Buzz sees the desktop and types; lock the Mac, reconnect, type the real password, the desktop unlocks. Display wake is plan 3, so hold the display awake with `caffeinate -d` for the locked test.

## Spec coverage

| Spec item in plan 2's scope | Where |
|---|---|
| §3 broker and worker processes, paired versions | Tasks 3-9 (wire stays 24) |
| §3 worker admission, root-owned socket | Tasks 1, 6 |
| §3.1 no `#ifdef` in `consoleworker.cpp` | Task 9 (separate worker) |
| §4.1 PAM, TLS, console user only, clear refusal | Tasks 4, 7, 10 |
| §4.3 VideoToolbox, Annex B, HEVC or AVC420, keyframes, quality and frame rate, capability and failure reports, one surface | Tasks 5, 8, 9 |
| §4.3 ScreenCaptureKit, restart and watchdog | gap in 2a, 2b item 1 |
| §4.5 input | gap in 2a, 2b items 2-3 (2a delivers records to `InputSink`) |
| Stage 1 cursor shape | gap in 2a, 2b item 4 |
| §4.7 unsupported features not advertised; client check | Tasks 4, 7, 10 (L10) |
| §6 step 2 done: connect from Buzz, unlock with the real password | connect in Task 10; unlock in 2b item 7 |
| §6 platform interfaces tested with fakes | Tasks 4, 6, 9 |

Not in plan 2 (later plans): display wake, lock on disconnect, launchd plists (3); several or no monitors, resize (4); clipboard and sound (5); installer, signing certificate, root-owned bundle and configuration, permission refusal text, failed-login rate limit (6).

## What Steve can do when 2a is finished

- Build the server on the Mac, start broker and worker by hand, connect from Buzz with the Farside client or a stock RDP client, sign in with the Mac account password and see a moving test card in HEVC or H.264.
- Rely on two rules: only the signed-in console user gets in, and without a worker the client is told so.

## What Steve still cannot do

- See the Mac's screen, move its pointer, type on it or unlock it (2b).
- Connect unless broker and worker were started by hand: nothing starts at boot or restarts a crashed broker (3).
- Wake a sleeping display or have the Mac lock on disconnect (3); use several monitors or none, or resize (4); copy and paste or hear sound (5).
- Install it or safely leave it running: its libraries are user-writable and there is no login rate limit (6). Do not leave the 2a broker running or reachable from untrusted networks.
