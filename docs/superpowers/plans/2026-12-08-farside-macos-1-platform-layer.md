# Farside on macOS, plan 1 of 6: Linux platform layer

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Move every Linux-only dependency in the code a Mac broker and worker will share behind a platform layer, on Linux, with no behaviour change.

**Architecture:** Neutral contracts live in `src/` and `src/platform/`; Linux implementations in `src/platform/linux/`, selected by CMake. Contracts are link-time (functions) or small virtual interfaces; libc-level primitives are two header-only "seam" headers that each platform directory provides. A source check (`scripts/check-platform-boundary.py`) fails when shared code uses a Linux-only header, symbol or path again.

**Tech Stack:** C++20, Qt 6, CMake/ECM, FreeRDP 3.33, private KPipeWire `c8da9c6`, QtTest, Python 3 (stdlib) for the boundary check.

**Spec:** `docs/superpowers/specs/2026-12-08-farside-macos-server-design.md` (§3, §3.1, §6 step 1, §7).

## Global Constraints

- "Linux behaviour does not change." Log lines, user-visible strings, timing and device behaviour stay byte-identical.
- "The Mac worker is new and small. `consoleworker.cpp` does not gain `#ifdef`s." No `#ifdef __APPLE__` / platform `#ifdef` is added anywhere in this plan.
- "`InputHandler` emits evdev codes (kept as the neutral form)."
- No Mac code, no version bump (`PROJECT_VERSION` stays `0.18.0`), no packaging release, no rollout. `server/ConsoleWorkerWire.h` is not edited (worker wire stays 24).
- "Step 1 is on its own branch and is not released to any host without Steve's OK." Do not push or merge.
- Hal (this workstation) is Steve's work desktop: build and `ctest -L unit` / `-L loopback` only. Never `daemon`/`gpu`/full suite here. Never touch `~/dev/krdp/build`, `~/dev/krdp/.deps`, installed services or `~/.config`.
- Full suite runs on Sol only, with `ssh -o BatchMode=yes sol`. Never touch Sol's apt packages or holds. Never print or pass secrets.
- Every new test is added to `autotests/TestLabels.cmake` (`unit` or `loopback`).
- Every commit message ends with:
  ```
  Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
  Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM
  ```
- Branch note: `macos-server` is from `master` `5e6a62fd`. The packaging-only branch `pkg-kwin-6.6.7` (`da2280b2`, what the fleet's `1:0.18.0-2` was built from) is not in it. It touches only `scripts/package-farside.sh` and `server/kwin/`, so it does not conflict; merge it before anyone packages from this branch.

## Review Focus

- A broker proxy session (`ConsoleWorkerSession`, no local encoder) being enabled, disabled or told a new codec: no encoder calls, no `error()` (Task 4, `withoutAnEncoderNoHookRuns`).
- A cursor that is hidden on one output (`visible == false`, null texture) must still be hidden after the type change (Task 4, `cursorConversionKeepsVisibility`).
- Link statistics asked on a closed or invalid socket: "unknown" (`-1` / `nullopt`), never zeros that look like a perfect link (Task 6).
- A worker socket peer whose credentials cannot be read must be refused, not treated as uid 0 (Task 7, `invalidSocketHasNoPeer`).
- Disconnect before any audio started: stopping a null or never-started endpoint must not hang or crash shutdown (Task 3).

## Which spec §3.1 interfaces this plan builds, and which it does not

| Spec interface | This plan | Reason |
|---|---|---|
| capture+encode | Yes: `AbstractSession` hooks + `PipeWireSession`; encoder probe split | Linux types in a shared public header |
| cursor | Yes: `CursorSample` | `PipeWireCursor` reaches the broker |
| input | Evdev constants and Unicode keysym only | The injection itself is inside the Linux session/worker |
| audio | Yes: `platform/MediaEndpoints.h` (playback, microphone, camera) | `RdpConnection`/`Server` use PipeWire classes |
| link statistics | Yes: `platform/LinkStatistics.h` | `SIOCOUTQ`/`tcp_info` in `RdpConnection` |
| peer identity | uid only: `Platform::peerUserId` | Code-signature check is Mac-only; plan 2 |
| clipboard | Deferred to plan 5 | Shared `Clipboard.cpp` has no Linux code; the backend lives in the Linux worker. `HostFiles.h`/`HostFileStaging.h` (`O_PATH`, `renameat2`) are worker-only |
| displays | Deferred to plan 4 | `kscreen-doctor` use is all inside `consoleworker.cpp` |
| wake/lock | Deferred to plan 3 | Same: inside the Linux worker |
| session state | Deferred to plan 2 | Already a seam: `ConsoleSeat::Session` value + `setSeatSessions()`; logind code is in `ConsoleSeat.cpp` |
| worker lifecycle | Deferred to plan 2 | Already a seam: the controller never includes `ConsoleWorkerLauncher`; `consolehost.cpp` wires it |
| password check | Deferred to plan 2 | macOS has PAM; only the service name differs |

Two uses stay pending in the boundary check for plan 2: `Server.cpp`'s `/proc/self/fd` count (returns "unknown" where absent) and `SystemdNotify.cpp`'s include (already guarded by `KRDP_HAVE_SYSTEMD`).

## File structure

```
src/platform/MediaEndpoints.h          neutral: playback/microphone/camera interfaces + factories   (Task 3)
src/platform/LinkStatistics.h          neutral: TcpInfo, queued bytes                               (Task 6)
src/CursorSample.h                     neutral cursor report                                        (Task 4)
src/EvdevCodes.h                       neutral evdev numbers                                        (Task 7)
src/platform/linux/platform.cmake      Linux sources and link libraries for KRdp                    (Task 2)
src/platform/linux/PipeWire{AudioPlayback,Camera,Microphone}.*, PipeWireRuntime.h,
  PipeWireAudioRouting.h, PlasmaScreencastV1Session.*, screencasting*.                  (moved, Task 2)
src/platform/linux/{MediaEndpointsLinux,CameraAvailabilityLinux}.cpp                    (Task 3)
src/platform/linux/PipeWireSession.{h,cpp}                                              (Task 4)
src/platform/linux/EncoderProbeLinux.cpp                                                (Task 5)
src/platform/linux/LinkStatisticsLinux.cpp                                              (Task 6)
src/platform/linux/{PlatformPrimitives,PlatformKeysym}.h   seam headers                 (Task 7)
scripts/check-platform-boundary.py + test_check_platform_boundary.py                    (Task 1)
```

`server/` stays where it is: `consoleworker.cpp`, `consolehost.cpp`, `ConsoleSeat.cpp`, `ConsoleWorkerLauncher.cpp`, `UserConfiguration.cpp` are Linux implementations a Mac build simply does not compile.

## Common commands

Used by every task. `W` is the worktree.

```bash
export W=/home/westers/dev/krdp/.work/macos-server
export P=$W/.deps/kpipewire
# configure (once; again after adding files to CMake)
cmake -S $W -B $W/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON \
  -DBUILD_PLASMA_SESSION=ON -DCMAKE_PREFIX_PATH=$P -DKPipeWire_DIR=$P/lib/x86_64-linux-gnu/cmake/KPipeWire
# build
TMPDIR=/var/tmp nice -n 19 cmake --build $W/build -j8
# safe tests (unit, then loopback)
mkdir -p -m 700 /tmp/m1
ulimit -c 0
for L in unit loopback; do TMPDIR=/tmp/m1 QT_QPA_PLATFORM=offscreen KRDP_CLIENT_SRC=/home/westers/dev/krdp-client \
  LD_LIBRARY_PATH=$P/lib/x86_64-linux-gnu:$W/build/bin:$W/build/lib \
  ctest --test-dir $W/build -L $L --output-on-failure --timeout 300 -j1 || break; done
# boundary check alone
python3 -I $W/scripts/check-platform-boundary.py
```

"Build and run the safe tests" below means the build, test-loop and (from Task 1) boundary commands above, with expected result: build succeeds, every test passes, no new failure compared with Task 0's local baseline.

---

### Task 0: Baseline (before any code change)

**Files:**
- Create (outside the repo): `/home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer/{sol-gate.sh,base/}`
- Commit: this plan file.

**Interfaces:**
- Produces: `$W/.deps/kpipewire` prefix; `base/results.txt` and `base/totals.txt` that Task 8 diffs against.

- [ ] **Step 1: Build the private KPipeWire into the worktree**

Do not use `scripts/build-kpipewire.sh`: it builds whatever `~/dev/kpipewire` has checked out (currently `sw-encoders` `97913cc`, not the pinned commit) and writes into the shared `.deps`.

```bash
export W=/home/westers/dev/krdp/.work/macos-server
mkdir -p $W/.deps/kpipewire-src
git -C /home/westers/dev/kpipewire archive c8da9c6 | tar -x -C $W/.deps/kpipewire-src
cmake -S $W/.deps/kpipewire-src -B $W/.deps/kpipewire-build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_INSTALL_PREFIX=$W/.deps/kpipewire -DBUILD_TESTING=OFF -DKDE_INSTALL_USE_QT_SYS_PATHS=OFF
TMPDIR=/var/tmp nice -n 19 cmake --build $W/.deps/kpipewire-build -j8
cmake --install $W/.deps/kpipewire-build
```

Expected: `$W/.deps/kpipewire/lib/x86_64-linux-gnu/cmake/KPipeWire/KPipeWireConfig.cmake` exists.

- [ ] **Step 2: Local baseline**

Run the configure, build and safe-test commands from "Common commands" on the untouched tree. Save the ctest summaries as `evidence/2026-12-08-macos-platform-layer/base/local-unit.txt` and `local-loopback.txt`. If the untouched tree does not build, stop and report; do not fix master inside this plan.

- [ ] **Step 3: Write the Sol gate script**

`/home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer/sol-gate.sh`:

```bash
#!/usr/bin/env bash
# Runs ON Sol. usage: sol-gate.sh <label>   (sources already in /var/tmp/farside-mac1)
set -euo pipefail
label=${1:?label}
S=/var/tmp/farside-mac1; P=$S/kpw-prefix; B=/tmp/fm1/$label; T=/tmp/fm1t; L=$S/logs-$label
mkdir -p -m 700 /tmp/fm1 $T; mkdir -p $L
ulimit -c 0
slice() { nice -n 19 ionice -c3 systemd-run --user --scope -q -p MemoryMax=8G -p CPUQuota=400% "$@"; }
if [[ ! -f $P/lib/x86_64-linux-gnu/cmake/KPipeWire/KPipeWireConfig.cmake ]]; then
    slice cmake -S $S/kpipewire-src -B $S/kpw-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$P \
        -DBUILD_TESTING=OFF -DKDE_INSTALL_USE_QT_SYS_PATHS=OFF > $L/kpw.log 2>&1
    slice cmake --build $S/kpw-build -j4 >> $L/kpw.log 2>&1
    cmake --install $S/kpw-build >> $L/kpw.log 2>&1
fi
cmake -S $S/krdp-$label -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON \
    -DBUILD_PLASMA_SESSION=ON -DCMAKE_PREFIX_PATH=$P -DKPipeWire_DIR=$P/lib/x86_64-linux-gnu/cmake/KPipeWire > $L/configure.log 2>&1
slice cmake --build $B -j4 > $L/build.log 2>&1
export TMPDIR=$T QT_QPA_PLATFORM=offscreen KRDP_E2E_NVIDIA=1 KPIPEWIRE_DAEMON_TESTS=1 KRDP_CLIENT_SRC=$S/krdp-client
export LD_LIBRARY_PATH=$P/lib/x86_64-linux-gnu:$B/bin:$B/lib
timeout -s KILL 3600 ctest --test-dir $B --output-on-failure --timeout 300 -j1 > $L/ctest.txt 2>&1 || true
sed -nE 's/^ *[0-9]+\/[0-9]+ Test +#[0-9]+: ([^ ]+) \.+ *(.*[^ ]) +[0-9.]+ sec$/\1 \2/p' $L/ctest.txt | sort > $L/results.txt
awk '/^[0-9]+\/[0-9]+ Testing: /{t=$3} /^Totals: /{sub(/, [0-9]+ms$/,""); print t": "$0}' $B/Testing/Temporary/LastTest.log | sort > $L/totals.txt
tail -8 $L/ctest.txt
```

- [ ] **Step 4: Run the baseline on Sol**

```bash
export W=/home/westers/dev/krdp/.work/macos-server E=/home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer
ssh -o BatchMode=yes sol 'mkdir -p /var/tmp/farside-mac1/krdp-base /var/tmp/farside-mac1/kpipewire-src /var/tmp/farside-mac1/krdp-client'
git -C /home/westers/dev/kpipewire archive c8da9c6 | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/kpipewire-src'
git -C /home/westers/dev/krdp-client archive HEAD | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/krdp-client'
git -C $W archive 25f9fbbe | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/krdp-base'
ssh -o BatchMode=yes sol 'bash -s -- base' < $E/sol-gate.sh          # run in the background; 30+ minutes with the builds
mkdir -p $E/base && scp -o BatchMode=yes 'sol:/var/tmp/farside-mac1/logs-base/{results,totals,ctest}.txt' $E/base/
```

Expected: the last gate on this code was 199/199. Record whatever it is now; it is the reference. If tests fail, record which and continue (the criterion is "same results"), but report it.

- [ ] **Step 5: Commit the plan**

```bash
cd $W && git add docs/superpowers/plans/2026-12-08-farside-macos-1-platform-layer.md
git commit -m "docs: plan 1 of 6, Linux platform layer for the macOS server" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 1: The compile-boundary check

**Files:**
- Create: `scripts/check-platform-boundary.py`, `scripts/test_check_platform_boundary.py`
- Modify: `autotests/CMakeLists.txt` (before the final `include(... TestLabels.cmake)`, line 1328), `autotests/TestLabels.cmake` (`KRDP_TEST_LABEL_unit`)

**Interfaces:**
- Produces: the `PENDING` dict. Every later task first deletes its entries (the check then fails), then fixes the code until it passes. A stale entry is also a failure.
- Seam header names: `PlatformPrimitives.h`, `PlatformKeysym.h`.

- [ ] **Step 1: Write the self-test** (`scripts/test_check_platform_boundary.py`)

```python
#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
"""The boundary check must fail on planted leaks and pass on look-alikes."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().with_name("check-platform-boundary.py")


def check(files):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        for name, text in files.items():
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        result = subprocess.run([sys.executable, "-I", str(SCRIPT), "--root", str(root), "--no-pending"],
                                capture_output=True, text=True)
        return result.returncode, result.stdout


class BoundaryTest(unittest.TestCase):
    def test_linux_include_in_core_fails(self):
        code, out = check({"src/A.cpp": "#include <linux/sockios.h>\n"})
        self.assertEqual(code, 1)
        self.assertIn("src/A.cpp: linux/sockios.h", out)

    def test_leak_through_a_server_header_fails(self):
        code, out = check({"server/ConsoleWorkerEndpoint.cpp": '#include "Deep.h"\n',
                           "server/Deep.h": "int f() { return SO_PEERCRED; }\n"})
        self.assertEqual(code, 1)
        self.assertIn("server/Deep.h: SO_PEERCRED", out)

    def test_including_a_platform_implementation_header_fails(self):
        code, out = check({"src/A.cpp": '#include "PipeWireCamera.h"\n',
                           "src/platform/linux/PipeWireCamera.h": "\n"})
        self.assertEqual(code, 1)
        self.assertIn("src/A.cpp: PipeWireCamera.h", out)

    def test_proc_path_literal_fails(self):
        code, _ = check({"src/A.cpp": 'const char *p = "/proc/self/fd";\n'})
        self.assertEqual(code, 1)

    def test_comments_strings_and_seam_headers_pass(self):
        code, out = check({"src/A.cpp": '#include "PlatformPrimitives.h"\n'
                                        '// SIOCOUTQ and <linux/x.h>\n/* #include <pipewire/pipewire.h> */\n'
                                        'const char *m = "SIGRTMIN+5 is taken";\n',
                           "src/platform/linux/PlatformPrimitives.h": "#include <linux/x.h>\n",
                           "server/consoleworker.cpp": "#include <linux/input.h>\n"})
        self.assertEqual(code, 0, out)


if __name__ == "__main__":
    unittest.main()
```

- [ ] **Step 2: Run it, expect failure**

Run: `python3 -I $W/scripts/test_check_platform_boundary.py`
Expected: FAIL (the checker does not exist yet).

- [ ] **Step 3: Write the checker** (`scripts/check-platform-boundary.py`, `chmod 755` both)

```python
#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
"""Fails when platform-neutral code uses something only one platform has.

Roots are every file in src/ and src/platform/, and the server/ files a second platform's broker and
worker compile. Local includes are followed from there. Exit: 0 clean, 1 violation or stale PENDING entry.
"""
import argparse
import re
import sys
from pathlib import Path

SERVER_ROOTS = """BrokerUserSettings.h BrokerUserSettings.cpp ClientFileRelay.h ConsoleHostController.h
ConsoleHostController.cpp ConsoleInputState.h ConsoleSeat.h ConsoleWorkerEndpoint.h ConsoleWorkerEndpoint.cpp
ConsoleWorkerOutbox.h ConsoleWorkerSession.h ConsoleWorkerSession.cpp ConsoleWorkerWire.h CursorTracker.h
HostFileRelay.h WorkerCodecBridge.h WorkerCodecBridge.cpp""".split()

# The only per-platform headers neutral code may include by name: each platform directory provides them.
SEAM_HEADERS = {"PlatformPrimitives.h", "PlatformKeysym.h"}

INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.M)
FORBIDDEN_INCLUDE = re.compile(
    r"^(linux/|pipewire/|spa/|wayland|qwayland-|xkbcommon/|systemd/|qpa/|libudev|libdrm|xf86drm|va/"
    r"|sys/(fsuid|prctl|sysmacros|epoll|signalfd|timerfd|eventfd|inotify)\.h"
    r"|PipeWire(Encoded|Source|BaseEncoded|Record)|KPipeWire|KSystemClipboard|KGlobalAccel|QDBus|QtDBus)")
FORBIDDEN_SYMBOL = re.compile(
    r"\b(explicit_bzero|SO_PEERCRED|ucred|SIOCOUTQ|TCP_INFO|tcp_info|SIGRTMIN|SOCK_CLOEXEC|SOCK_NONBLOCK"
    r"|O_PATH|renameat2|setfsuid|setfsgid|PipeWireCursor|PipeWireEncodedStream)\b")
FORBIDDEN_PATH = re.compile(r"/proc/|/sys/class/")
TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)

# Known uses that are allowed for now. An entry that no longer matches anything is an error, so the list only shrinks.
PENDING = {
    "server/ConsoleWorkerEndpoint.cpp": ["SO_PEERCRED", "ucred"],
    "server/CursorTracker.h": ["PipeWireCursor", "PipeWireSourceStream"],
    "server/WorkerSocketBinding.h": ["/proc/", "SOCK_CLOEXEC", "SOCK_NONBLOCK"],
    "src/AbstractSession.cpp": ["PipeWireEncodedStream", "PipeWireSourceStream"],
    "src/AbstractSession.h": ["PipeWireCursor", "PipeWireEncodedStream", "PipeWireSourceStream"],
    "src/CameraAvailability.h": ["linux/videodev2.h", "sys/sysmacros.h"],
    "src/EncoderSupport.cpp": ["/sys/class/", "PipeWireEncodedStream"],
    "src/InputHandler.cpp": ["xkbcommon/xkbcommon.h"],
    "src/InputMapping.h": ["linux/input-event-codes.h"],
    "src/LockKeySync.h": ["linux/input-event-codes.h"],
    "src/PamConversation.h": ["explicit_bzero"],
    "src/PasswordScrub.h": ["explicit_bzero"],
    "src/PipeWireAudioPlayback.cpp": ["pipewire/pipewire.h", "spa/param/audio/raw-utils.h"],
    "src/PipeWireCamera.cpp": ["linux/videodev2.h", "pipewire/pipewire.h", "spa/param/buffers.h", "spa/param/video/raw-utils.h"],
    "src/PipeWireCamera.h": ["spa/utils/hook.h"],
    "src/PipeWireMicrophone.cpp": ["pipewire/pipewire.h", "spa/param/audio/raw-utils.h", "spa/utils/result.h"],
    "src/PipeWireRuntime.h": ["pipewire/pipewire.h"],
    "src/PlasmaScreencastV1Session.cpp": ["KSystemClipboard", "PipeWireEncodedStream", "linux/input-event-codes.h", "qpa/qplatformnativeinterface.h", "qwayland-fake-input.h", "qwayland-wayland.h", "wayland-client-core.h", "wayland-util.h", "xkbcommon/xkbcommon.h"],
    "src/PlasmaScreencastV1Session.h": ["PipeWireEncodedStream", "QDBusPendingCallWatcher"],
    "src/RdpConnection.cpp": ["SIOCOUTQ", "TCP_INFO", "linux/sockios.h", "tcp_info"],
    "src/Server.cpp": ["/proc/"],
    "src/StallDetector.cpp": ["SIGRTMIN"],
    "src/SystemdNotify.cpp": ["systemd/sd-daemon.h"],
    "src/screencasting.cpp": ["qpa/qplatformnativeinterface.h", "qwayland-zkde-screencast-unstable-v1.h"],
}


def split(text):
    """(code without comments and literals, string literals)"""
    strings = []

    def repl(match):
        token = match.group(0)
        if token.startswith('"'):
            strings.append(token)
            return '""'
        if token.startswith("'"):
            return token
        return "\n" * token.count("\n")

    return TOKEN.sub(repl, text), "\n".join(strings)


def without_comments(text):
    return TOKEN.sub(lambda m: m.group(0) if m.group(0)[0] in "\"'" else "\n" * m.group(0).count("\n"), text)


def scan(root):
    src, server, platform = root / "src", root / "server", root / "src" / "platform"
    queue = [p for d in (src, platform) if d.is_dir() for p in sorted(d.iterdir()) if p.suffix in (".h", ".cpp")]
    queue += [server / name for name in SERVER_ROOTS if (server / name).is_file()]
    seen, found = set(), set()
    while queue:
        path = queue.pop()
        if path in seen:
            continue
        seen.add(path)
        text = path.read_text(encoding="utf-8", errors="replace")
        name = path.relative_to(root).as_posix()
        code, strings = split(text)
        for symbol in FORBIDDEN_SYMBOL.findall(code):
            found.add((name, symbol))
        for fragment in FORBIDDEN_PATH.findall(strings):
            found.add((name, fragment))
        for include in INCLUDE.findall(without_comments(text)):
            if include in SEAM_HEADERS:
                continue
            if FORBIDDEN_INCLUDE.match(include):
                found.add((name, include))
                continue
            for directory in (path.parent, src, server, platform / "linux"):
                target = directory / include
                if not target.is_file():
                    continue
                if directory == platform / "linux" or "platform/linux" in target.relative_to(root).as_posix():
                    found.add((name, include))
                else:
                    queue.append(target)
                break
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--list", action="store_true", help="print every use found, allowed or not")
    parser.add_argument("--no-pending", action="store_true", help="ignore the PENDING list (self-test)")
    args = parser.parse_args()
    found = scan(args.root.resolve())
    allowed = set() if args.no_pending else {(name, item) for name, items in PENDING.items() for item in items}
    if args.list:
        for name, item in sorted(found):
            print(f"{name}: {item}")
        return 0
    for name, item in sorted(found - allowed):
        print(f"VIOLATION: {name}: {item}")
    for name, item in sorted(allowed - found):
        print(f"STALE PENDING ENTRY (delete it): {name}: {item}")
    if found ^ allowed:
        return 1
    print(f"platform boundary: clean ({len(allowed)} pending)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
```

This is a source check, not a compile: Linux hosts always have the Linux headers, so only a second platform can prove a clean compile (plan 2). Extend the lists when plan 2 finds a miss.

- [ ] **Step 4: Run both**

Run: `python3 -I $W/scripts/test_check_platform_boundary.py && python3 -I $W/scripts/check-platform-boundary.py`
Expected: `Ran 5 tests ... OK`, then `platform boundary: clean (52 pending)`. If the second command reports a difference, `--list` shows the real uses; the tree has moved since this plan was written, so reconcile before going on.

- [ ] **Step 5: Register the tests**

In `autotests/CMakeLists.txt`, before the `# Labels` comment:

```cmake
# The code a second platform shares must not use Linux-only headers, symbols or paths (docs/testing.md).
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME PlatformBoundaryCheck COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check-platform-boundary.py)
add_test(NAME PlatformBoundarySelfTest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/test_check_platform_boundary.py)
```

In `autotests/TestLabels.cmake` append `PlatformBoundaryCheck PlatformBoundarySelfTest` to the `KRDP_TEST_LABEL_unit` list.

- [ ] **Step 6: Build and run the safe tests, then commit**

```bash
cd $W && git add scripts/check-platform-boundary.py scripts/test_check_platform_boundary.py autotests/CMakeLists.txt autotests/TestLabels.cmake
git commit -m "build: check that shared code stays free of Linux-only dependencies" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 2: `src/platform/linux/` and CMake platform selection (moves only)

**Files:**
- Move (`git mv`, no content change) from `src/` to `src/platform/linux/`: `PipeWireAudioPlayback.{cpp,h}`, `PipeWireCamera.{cpp,h}`, `PipeWireMicrophone.{cpp,h}`, `PipeWireRuntime.h`, `PipeWireAudioRouting.h`, `PlasmaScreencastV1Session.{cpp,h}`, `screencasting.cpp`, `screencasting_p.h`
- Create: `src/platform/linux/platform.cmake`
- Modify: `CMakeLists.txt` (before `add_subdirectory(src)`), `src/CMakeLists.txt:6-17,56-62,114-137`, `server/CMakeLists.txt:123,125`, `autotests/CMakeLists.txt:226,895-904`, `autotests/WaylandRequestVersionTest.cpp:125,127`, `scripts/check-platform-boundary.py`

**Interfaces:**
- Produces: CMake variables `KRDP_PLATFORM` (`linux`) and `KRDP_PLATFORM_DIR`; `KRDP_PLATFORM_DIR` is on every target's include path, so `#include "PipeWireCamera.h"` keeps working in Linux-only code and tests.

- [ ] **Step 1: Update `PENDING` first**

Delete the entries for the thirteen moved files (every `src/PipeWire*`, `src/PlasmaScreencastV1Session.*`, `src/screencasting.cpp` key). Add the includes that now cross the boundary:

```python
    "src/RdpConnection.cpp": ["SIOCOUTQ", "TCP_INFO", "linux/sockios.h", "tcp_info",
                              "PipeWireMicrophone.h", "PipeWireCamera.h", "PipeWireAudioPlayback.h"],
    "src/Server.cpp": ["/proc/", "PipeWireAudioPlayback.h"],
```

Run: `python3 -I $W/scripts/check-platform-boundary.py`
Expected: FAIL (violations for the unmoved files, stale entries for the new includes).

- [ ] **Step 2: Move the files**

```bash
cd $W && mkdir -p src/platform/linux
for f in PipeWireAudioPlayback.cpp PipeWireAudioPlayback.h PipeWireCamera.cpp PipeWireCamera.h PipeWireMicrophone.cpp \
         PipeWireMicrophone.h PipeWireRuntime.h PipeWireAudioRouting.h PlasmaScreencastV1Session.cpp \
         PlasmaScreencastV1Session.h screencasting.cpp screencasting_p.h; do git mv src/$f src/platform/linux/$f; done
```

- [ ] **Step 3: Select the platform in the top-level `CMakeLists.txt`**

Insert immediately before `add_subdirectory(src)`:

```cmake
# Platform layer: src/platform/<name>/ implements what src/ declares (docs/testing.md, PlatformBoundaryCheck).
if(APPLE)
    set(KRDP_PLATFORM mac)
else()
    set(KRDP_PLATFORM linux)
endif()
set(KRDP_PLATFORM_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/${KRDP_PLATFORM})
if(NOT EXISTS ${KRDP_PLATFORM_DIR}/platform.cmake)
    message(FATAL_ERROR "Farside has no platform layer for ${KRDP_PLATFORM}")
endif()
include_directories(${KRDP_PLATFORM_DIR})
```

- [ ] **Step 4: Write `src/platform/linux/platform.cmake`**

Included (not `add_subdirectory`) so the generated Wayland sources keep the same directory scope and output folder.

```cmake
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Linux (PipeWire, KPipeWire, Plasma Wayland) sources and libraries of the KRdp target.

if (BUILD_PLASMA_SESSION)
    if (Qt6_VERSION VERSION_GREATER_EQUAL "6.8.0")
        set(private_code_option  "PRIVATE_CODE")
    endif()
    qt6_generate_wayland_protocol_client_sources(KRdp FILES
        ${PLASMA_WAYLAND_PROTOCOLS_DIR}/zkde-screencast-unstable-v1.xml
        ${PLASMA_WAYLAND_PROTOCOLS_DIR}/fake-input.xml
        ${Wayland_DATADIR}/wayland.xml
        ${private_code_option}
    )
    target_sources(KRdp PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/screencasting.cpp
        ${CMAKE_CURRENT_LIST_DIR}/PlasmaScreencastV1Session.cpp)
endif()

target_sources(KRdp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireMicrophone.cpp
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireCamera.cpp
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireAudioPlayback.cpp
)

target_link_libraries(KRdp PUBLIC
    Qt::DBus
    Qt::WaylandClient
    Qt::GuiPrivate
    KF6::GuiAddons
    K::KPipeWire
    K::KPipeWireRecord
    XKB::XKB
    PkgConfig::PipeWire
)
target_link_libraries(KRdp PRIVATE PkgConfig::AVCodec)
```

- [ ] **Step 5: Slim `src/CMakeLists.txt`**

1. Delete the whole `if (BUILD_PLASMA_SESSION) ... endif()` block at the top (lines 6-17).
2. In `target_sources`, delete the seven `PipeWire*` lines.
3. After the closing `)` of `target_sources`, add `include(${KRDP_PLATFORM_DIR}/platform.cmake)`.
4. Replace the two `target_link_libraries(KRdp ...)` calls with:

```cmake
target_link_libraries(KRdp PUBLIC
    Qt::Core
    Qt::Gui
    Qt::Network

    freerdp
    winpr
    freerdp-server
    KF6::CoreAddons
    ${PAM_LIBRARIES}

    KF6::ConfigCore
)
```

- [ ] **Step 6: Fix the direct path references**

- `server/CMakeLists.txt:123`: `add_executable(krdp-audio-route-probe audioprobe.cpp ${KRDP_PLATFORM_DIR}/PipeWireAudioPlayback.cpp)`
- `server/CMakeLists.txt:125`: replace the three `../src/PipeWire*.cpp` arguments with `${KRDP_PLATFORM_DIR}/PipeWireMicrophone.cpp ${KRDP_PLATFORM_DIR}/PipeWireCamera.cpp ${KRDP_PLATFORM_DIR}/PipeWireAudioPlayback.cpp`
- `autotests/CMakeLists.txt` lines 226, 896, 902-904: replace each `${CMAKE_SOURCE_DIR}/src/PipeWire` with `${KRDP_PLATFORM_DIR}/PipeWire`.
- `autotests/WaylandRequestVersionTest.cpp:125,127`: `"src/platform/linux/PlasmaScreencastV1Session.cpp"` and `"src/platform/linux/screencasting.cpp"`.

Then: `grep -rnE 'src/(PipeWire|Plasma|screencast)' $W --include=*.txt --include=*.cmake --include=*.cpp --include=*.sh` must print nothing.

- [ ] **Step 7: Reconfigure from scratch, build, run the safe tests**

Run: `mv $W/build $W/build.before-move 2>/dev/null; ` then the configure, build and test commands. Expected: all pass, boundary check clean. Also `ldd $W/build/bin/krdp-console-worker | grep -c KPipeWire` is at least 1. Remove `${W:?}/build.before-move` afterwards.

- [ ] **Step 8: Commit**

```bash
cd $W && git add -A src CMakeLists.txt server/CMakeLists.txt autotests scripts/check-platform-boundary.py
git commit -m "platform: move the PipeWire and Plasma sources to src/platform/linux" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 3: Media endpoint interfaces (audio, microphone, camera)

**Files:**
- Create: `src/platform/MediaEndpoints.h`, `src/platform/linux/MediaEndpointsLinux.cpp`, `src/platform/linux/CameraAvailabilityLinux.cpp`, `autotests/MediaEndpointsTest.cpp`
- Modify: `src/platform/linux/PipeWire{Microphone,AudioPlayback,Camera}.h`, `src/CameraAvailability.h`, `src/RdpConnection.cpp` (67-69, 108, 134, 202, 297, 664, 668, 1852, 1926, 1941, 1976, 2006, 2105-2116), `src/Server.cpp:31,304`, `src/platform/linux/platform.cmake`, `autotests/CMakeLists.txt` (`PipeWireMicrophoneTest` 227, `CameraPrerequisitesTest` ~895, `DeviceToggleLoopTest` ~901), `server/CMakeLists.txt:151`, `autotests/TestLabels.cmake`, `scripts/check-platform-boundary.py`

**Interfaces:**
- Produces (`KRdp` / `KRdp::Platform`): `AudioPlaybackSource`, `MicrophoneSink` (with `State`), `CameraSink`; `createAudioPlaybackSource()`, `stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource>)`, `waitForAudioStops(int)`, `createMicrophoneSink()`, `createCameraSink()`. `KRdp::CameraAvailability::reason(const QString &)` keeps its name and strings.

- [ ] **Step 1: Write the failing test** (`autotests/MediaEndpointsTest.cpp`). It never calls `start()`, so no PipeWire daemon is touched.

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "platform/MediaEndpoints.h"

using namespace KRdp;

class MediaEndpointsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void factoriesGiveIdleEndpoints()
    {
        auto playback = Platform::createAudioPlaybackSource();
        auto microphone = Platform::createMicrophoneSink();
        auto camera = Platform::createCameraSink();
        QVERIFY(playback && microphone && camera);
        QCOMPARE(microphone->state(), MicrophoneSink::State::Stopped);
        QVERIFY(!microphone->consumerActive());
        QVERIFY(!camera->ready());
        QVERIFY(!camera->captureRequested());
        QVERIFY(camera->error().isEmpty());
        QVERIFY(playback->take().isEmpty());
    }

    void stoppingNothingOrAnIdleEndpointFinishes()
    {
        Platform::stopAudioPlaybackSource(nullptr);
        Platform::stopAudioPlaybackSource(Platform::createAudioPlaybackSource());
        QVERIFY(Platform::waitForAudioStops(5000));
    }
};

QTEST_GUILESS_MAIN(MediaEndpointsTest)
#include "MediaEndpointsTest.moc"
```

Register in `autotests/CMakeLists.txt` (next to `DeviceControlTest`) and add `MediaEndpointsTest` to the unit list:

```cmake
add_executable(MediaEndpointsTest MediaEndpointsTest.cpp)
target_link_libraries(MediaEndpointsTest PRIVATE Qt6::Test Qt6::Core KRdp)
add_test(NAME MediaEndpointsTest COMMAND MediaEndpointsTest)
```

In `PENDING`, delete the `src/CameraAvailability.h` entry, remove the three `PipeWire*.h` items from `src/RdpConnection.cpp` and `"PipeWireAudioPlayback.h"` from `src/Server.cpp`.

- [ ] **Step 2: Run and see both fail**

Run: build. Expected: `fatal error: platform/MediaEndpoints.h: No such file`. The boundary check also fails.

- [ ] **Step 3: Write `src/platform/MediaEndpoints.h`**

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "DeliveryStats.h"
#include "krdp_export.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <memory>

namespace KRdp
{
/** Host audio as 44.1 kHz stereo PCM; take() is called by the RDP session thread. */
class AudioPlaybackSource
{
public:
    virtual ~AudioPlaybackSource() = default;
    virtual bool start(const QString &targetSink) = 0;
    /** Capture a session-private sink so the host's speakers stay silent. */
    virtual bool startIsolated(const QString &id) = 0;
    virtual QByteArray take() = 0;
    virtual void setCounters(std::shared_ptr<Stats::AudioFlowCounters> counters) = 0;
};

/** The client's microphone, published as a host recording source. */
class MicrophoneSink
{
public:
    enum class State { Stopped, Starting, Ready, Failed };
    virtual ~MicrophoneSink() = default;
    virtual bool start(const QString &id) = 0;
    virtual State state() const = 0;
    /** A host application is recording from the source. Any thread. */
    virtual bool consumerActive() const = 0;
    virtual void write(const QByteArray &pcm) = 0;
};

/** The client's camera, published as a host video source. */
class CameraSink
{
public:
    virtual ~CameraSink() = default;
    virtual bool start(const QString &id, uint32_t width, uint32_t height, uint32_t fps, const QString &loopbackDevice = {}) = 0;
    virtual void writeMjpeg(const QByteArray &jpeg) = 0;
    virtual bool captureRequested() const = 0;
    virtual bool ready() const = 0;
    virtual QString error() const = 0;
    virtual bool consumerActive() const = 0;
};

namespace Platform
{
// The factories never return null: a platform without a feature returns an endpoint whose start() fails.
KRDP_EXPORT std::unique_ptr<AudioPlaybackSource> createAudioPlaybackSource();
/** Stops and destroys \a source (null is fine) off the calling thread. */
KRDP_EXPORT void stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource> source);
KRDP_EXPORT bool waitForAudioStops(int msecs);
KRDP_EXPORT std::unique_ptr<MicrophoneSink> createMicrophoneSink();
KRDP_EXPORT std::unique_ptr<CameraSink> createCameraSink();
}
}
```

- [ ] **Step 4: Make the PipeWire classes implement it**

- `PipeWireMicrophone.h`: add `#include "platform/MediaEndpoints.h"`; `class PipeWireMicrophone : public MicrophoneSink`; delete its `enum class State {...};` line (inherited, so `PipeWireMicrophone::State` still works); add `override` to the destructor, `start`, `state`, `consumerActive`, `write`.
- `PipeWireAudioPlayback.h`: same include; `: public AudioPlaybackSource`; `override` on the destructor, `start`, `startIsolated`, `take`, `setCounters`.
- `PipeWireCamera.h`: same include; `: public CameraSink`; `override` on the destructor, `start`, `writeMjpeg`, `captureRequested`, `ready`, `error`, `consumerActive`.

`src/platform/linux/MediaEndpointsLinux.cpp`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "PipeWireAudioPlayback.h"
#include "PipeWireCamera.h"
#include "PipeWireMicrophone.h"

namespace KRdp::Platform
{
std::unique_ptr<AudioPlaybackSource> createAudioPlaybackSource()
{
    return std::make_unique<PipeWireAudioPlayback>();
}

void stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource> source)
{
    // Every source in a Linux process comes from the factory above.
    PipeWireAudioPlayback::stopAsync(std::unique_ptr<PipeWireAudioPlayback>(static_cast<PipeWireAudioPlayback *>(source.release())));
}

bool waitForAudioStops(int msecs)
{
    return PipeWireAudioPlayback::waitForPendingStops(msecs);
}

std::unique_ptr<MicrophoneSink> createMicrophoneSink()
{
    return std::make_unique<PipeWireMicrophone>();
}

std::unique_ptr<CameraSink> createCameraSink()
{
    return std::make_unique<PipeWireCamera>();
}
}
```

- [ ] **Step 5: Split camera availability**

`src/CameraAvailability.h`: delete the includes `<QFile>`, `<QRegularExpression>`, `<fcntl.h>`, `<linux/videodev2.h>`, `<sys/ioctl.h>`, `<sys/stat.h>`, `<sys/sysmacros.h>`, `<unistd.h>`; add `#include "krdp_export.h"` and `#include <QString>`; replace the inline `reason()` with:

```cpp
// Read-only preflight of the configured camera bridge; empty when it is usable. Per platform.
KRDP_EXPORT QString reason(const QString &path);
```

`virtualReason()` and `capabilities()` stay inline and unchanged. Create `src/platform/linux/CameraAvailabilityLinux.cpp` with the removed body, moved verbatim:

```cpp
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CameraAvailability.h"

#include <QFile>
#include <QRegularExpression>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace KRdp::CameraAvailability
{
// Opening a producer here would advertise a camera before consent. The actual desktop worker must still
// open/configure the producer.
QString reason(const QString &path)
{
    const auto setup = QStringLiteral("An administrator must install v4l2loopback-dkms and v4l2loopback-utils on the remote computer, "
        "configure a loopback device in Farside Host Settings, restart the host, then reconnect.");
    if (path.isEmpty() || path == QStringLiteral("none"))
        return QStringLiteral("Camera sharing needs a camera bridge on the remote computer. ") + setup;
    if (!QRegularExpression(QStringLiteral("^/dev/video[0-9]+$")).match(path).hasMatch())
        return QStringLiteral("The remote camera bridge path is invalid. ") + setup;
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return QStringLiteral("The remote camera bridge is missing or inaccessible. ") + setup;
    struct stat info{};
    v4l2_capability caps{};
    const bool valid = !::fstat(fd, &info) && S_ISCHR(info.st_mode) && major(info.st_rdev) == 81
        && !::ioctl(fd, VIDIOC_QUERYCAP, &caps)
        && QByteArray(reinterpret_cast<const char *>(caps.driver), sizeof(caps.driver)).split('\0').front() == "v4l2 loopback";
    ::close(fd);
    return valid ? QString() : QStringLiteral("The configured camera bridge is not a V4L2 loopback device. ") + setup;
}
}
```

Add both new `.cpp` files to the `target_sources` in `platform.cmake`. In `autotests/CMakeLists.txt` add `${KRDP_PLATFORM_DIR}/CameraAvailabilityLinux.cpp` to the sources of `CameraPrerequisitesTest` and `DeviceToggleLoopTest` (they compile `PipeWireCamera.cpp` without linking KRdp).

The PipeWire headers now include the generated `krdp_export.h` through `MediaEndpoints.h`. Two targets compile them without linking KRdp and have no `build/src` on their include path, so add it:
- `autotests/CMakeLists.txt:227`: `target_include_directories(PipeWireMicrophoneTest PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/src ${CMAKE_SOURCE_DIR}/server)`
- `server/CMakeLists.txt:151`: `target_include_directories(krdp-audio-route-probe PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/src)`

- [ ] **Step 6: Switch `RdpConnection.cpp` and `Server.cpp` to the interfaces**

In `src/RdpConnection.cpp`:

| Lines | Now | Becomes |
|---|---|---|
| 67-69 | three `#include "PipeWire*.h"` | `#include "platform/MediaEndpoints.h"` |
| 108 | `std::atomic<PipeWireMicrophone *> endpoint` | `std::atomic<MicrophoneSink *> endpoint` |
| 134 | `PipeWireMicrophone *endpoint = ...` | `MicrophoneSink *endpoint = ...` |
| 202 | `std::unique_ptr<PipeWireCamera> endpoint;` | `std::unique_ptr<CameraSink> endpoint;` |
| 297 | `std::make_unique<PipeWireCamera>()` | `Platform::createCameraSink()` |
| 664 | `std::unique_ptr<PipeWireMicrophone> microphoneEndpoint;` | `std::unique_ptr<MicrophoneSink> microphoneEndpoint;` |
| 668 | `std::unique_ptr<PipeWireAudioPlayback> audioPlaybackEndpoint;` | `std::unique_ptr<AudioPlaybackSource> audioPlaybackEndpoint;` |
| 1852, 1926, 1941, 2006 | `PipeWireAudioPlayback::stopAsync(` | `Platform::stopAudioPlaybackSource(` |
| 1976 | `std::make_unique<PipeWireAudioPlayback>()` | `Platform::createAudioPlaybackSource()` |
| 2105 | `std::make_unique<PipeWireMicrophone>()` | `Platform::createMicrophoneSink()` |
| 2112-2116 | `PipeWireMicrophone::State` | `MicrophoneSink::State` |

Also line 2127. Log and error strings that name PipeWire stay as they are.

In `src/Server.cpp`: line 31 becomes `#include "platform/MediaEndpoints.h"`; line 304 becomes `if (!Platform::waitForAudioStops(10000)) {`.

- [ ] **Step 7: Build and run the safe tests**

Expected: all pass including `MediaEndpointsTest`, `DeviceControlTest`, `CameraPrerequisitesTest`; boundary check clean. `DeviceLoopbackTest` and `DeviceToggleLoopTest` (daemon) are covered by Task 8 on Sol.

- [ ] **Step 8: Commit**

```bash
cd $W && git add -A src server autotests scripts/check-platform-boundary.py
git commit -m "platform: audio, microphone and camera endpoints behind interfaces" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 4: `AbstractSession` without KPipeWire; `CursorSample`

**Files:**
- Create: `src/CursorSample.h`, `src/platform/linux/PipeWireSession.{h,cpp}`, `autotests/AbstractSessionHooksTest.cpp`
- Modify: `src/AbstractSession.h` (11-15, 255, 283-330), `src/AbstractSession.cpp` (12-13, 21-546), `src/platform/linux/PlasmaScreencastV1Session.{h,cpp}` (h:17,30; cpp:418,929), `server/CursorTracker.h` (10, 42), `server/consoleworker.cpp` (289, 1741, 1775), `examples/plasmastreamer/main.cpp:117`, `autotests/CursorShapeTest.cpp` (32-46), `src/platform/linux/platform.cmake`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake`, `scripts/check-platform-boundary.py`

**Interfaces:**
- Produces: `struct KRdp::CursorSample { QPoint position; QPoint hotspot; QImage texture; bool visible = true; };`, signal `AbstractSession::cursorUpdate(const KRdp::CursorSample &)`, the protected hooks listed in Step 3, and `class KRdp::PipeWireSession : public AbstractSession` (owns `stream()` and `abandonStreamProducer()`). `ConsoleWorkerSession` keeps deriving from `AbstractSession`.

- [ ] **Step 1: Write the failing test** (`autotests/AbstractSessionHooksTest.cpp`)

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QMimeData>
#include <QSignalSpy>
#include <QTest>

#include "AbstractSession.h"
#include "PipeWireSession.h"

using namespace KRdp;

namespace
{
class FakeSession : public AbstractSession
{
public:
    QStringList calls;
    bool encoder = false;
    bool active = false;

    void start() override { calls << QStringLiteral("start"); }
    void setClipboardData(std::unique_ptr<QMimeData>) override {}
    void sendEvent(const std::shared_ptr<QEvent> &) override {}
    using AbstractSession::setRunningHardware;
    using AbstractSession::setStarted;

protected:
    bool hasEncoder() const override { return encoder; }
    bool encoderActive() const override { return active; }
    void startEncoder() override { calls << QStringLiteral("startEncoder"); }
    void stopEncoder() override { calls << QStringLiteral("stopEncoder"); }
    void applyVideoQuality(quint8 quality, bool changed) override { calls << QStringLiteral("quality %1 %2").arg(quality).arg(changed); }
    void applyVideoFrameRate(quint32 rate, bool changed) override { calls << QStringLiteral("rate %1 %2").arg(rate).arg(changed); }
    void applyVideoCodec(VideoCodec, bool changed) override { calls << QStringLiteral("codec %1").arg(changed); }
    void applyEncoderSettings(const CodecPolicy::EncoderSettings &, bool backendChanged) override
    {
        calls << QStringLiteral("settings %1").arg(backendChanged);
    }
};
}

class AbstractSessionHooksTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void withoutAnEncoderNoHookRuns()
    {
        FakeSession session;
        QSignalSpy errors(&session, &AbstractSession::error);
        session.setVideoQuality(50);
        session.setVideoFrameRate(30);
        session.setVideoCodec(VideoCodec::Avc444);
        session.setStreamingEnabled(true); // not started yet: start()
        session.setStarted(true);
        session.setStreamingEnabled(true);
        session.setStreamingEnabled(false);
        QCOMPARE(session.calls, QStringList{QStringLiteral("start")});
        QCOMPARE(session.videoCodec(), VideoCodec::Avc444);
        QVERIFY(!session.streamActive());
        QCOMPARE(errors.size(), 0);
    }

    void withAnEncoderTheHooksFollowTheState()
    {
        FakeSession session;
        session.encoder = true;
        session.active = true;
        session.setStreamingEnabled(true);
        session.setStarted(true);
        session.setStreamingEnabled(true);
        session.setStreamingEnabled(false);
        session.setVideoQuality(50);
        session.setVideoQuality(50);
        session.setVideoFrameRate(30);
        QCOMPARE(session.calls,
                 (QStringList{QStringLiteral("start"), QStringLiteral("startEncoder"), QStringLiteral("startEncoder"), QStringLiteral("stopEncoder"),
                              QStringLiteral("quality 50 1"), QStringLiteral("quality 50 0"), QStringLiteral("rate 30 1")}));
        QVERIFY(session.streamActive());
    }

    void onlyAnotherBackendCountsAsChanged()
    {
        FakeSession session;
        session.encoder = true;
        CodecPolicy::EncoderSettings settings;
        settings.hardware = false;
        session.setEncoderSettings(settings); // no encoder has reported yet
        session.setRunningHardware(true);
        session.setEncoderSettings(settings);
        session.setRunningHardware(false);
        session.setEncoderSettings(settings);
        QCOMPARE(session.calls, (QStringList{QStringLiteral("settings 0"), QStringLiteral("settings 1"), QStringLiteral("settings 0")}));
        QCOMPARE(session.encoderHardware(), std::optional<bool>(false));
    }

    void cursorConversionKeepsVisibility()
    {
        PipeWireCursor cursor;
        cursor.position = QPoint(3, 4);
        cursor.hotspot = QPoint(1, 2);
        cursor.visible = false;
        const CursorSample sample = toCursorSample(cursor);
        QCOMPARE(sample.position, QPoint(3, 4));
        QCOMPARE(sample.hotspot, QPoint(1, 2));
        QVERIFY(!sample.visible);
        QVERIFY(sample.texture.isNull());
        QVERIFY(CursorSample{}.visible);
    }
};

QTEST_GUILESS_MAIN(AbstractSessionHooksTest)
#include "AbstractSessionHooksTest.moc"
```

Register and add `AbstractSessionHooksTest` to the unit list:

```cmake
add_executable(AbstractSessionHooksTest AbstractSessionHooksTest.cpp)
target_link_libraries(AbstractSessionHooksTest PRIVATE Qt6::Test Qt6::Core Qt6::Gui KRdp)
add_test(NAME AbstractSessionHooksTest COMMAND AbstractSessionHooksTest)
```

Delete the `src/AbstractSession.h`, `src/AbstractSession.cpp` and `server/CursorTracker.h` entries from `PENDING`.

- [ ] **Step 2: Build and see it fail** (`PipeWireSession.h: No such file`).

- [ ] **Step 3: Make `AbstractSession` neutral**

`src/CursorSample.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QImage>
#include <QPoint>

namespace KRdp
{
/** One cursor report of a capture stream, in that stream's pixels. */
struct CursorSample {
    QPoint position;
    QPoint hotspot;
    QImage texture; ///< null: shape unchanged
    bool visible = true; ///< false: no cursor on this stream (hidden, or on another output)
};
}
```

`src/AbstractSession.h`:
- Replace lines 11-15 with:

```cpp
#include "CursorSample.h"

#include <QObject>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>

#include <memory>
#include <optional>
```
- Line 255: `void cursorUpdate(const KRdp::CursorSample &cursor);`
- Replace everything from `protected:` (line 283) to the end of the class with:

```cpp
protected:
    QSize size() const;
    QSize logicalSize() const;
    bool streamingRequested() const;
    std::optional<VirtualMonitor> virtualMonitor() const;
    int activeStream() const;

    void setStarted(bool started);
    /**
     * Marks a session whose encoder lives in another process as active.  This
     * keeps broker-owned sessions on the same input gate as local capture
     * sessions without constructing an encoder in the broker.
     */
    void setExternalStreamActive(bool active);
    void setSize(QSize size);
    void setLogicalSize(QSize size);

    /// The stored encoder configuration, for a subclass that creates its encoder late.
    std::optional<quint32> requestedFrameRate() const;
    std::optional<quint8> requestedQuality() const;
    bool chromaEnabled() const;
    ChromaPolicy chromaPolicy() const;
    std::optional<CodecPolicy::EncoderSettings> requestedEncoderSettings() const;
    /// The backend the running encoder reported.
    void setRunningHardware(bool hardware);

    // Local encoder hooks. A session without one (the broker's proxy) keeps these defaults.
    virtual bool hasEncoder() const;
    virtual bool encoderActive() const;
    virtual void startEncoder();
    virtual void stopEncoder();
    // Called only when hasEncoder().
    virtual void applyVideoQuality(quint8 quality, bool changed);
    virtual void applyVideoFrameRate(quint32 framerate, bool changed);
    virtual void applyVideoCodec(VideoCodec codec, bool changed);
    virtual void applyEncoderSettings(const CodecPolicy::EncoderSettings &settings, bool backendChanged);
    virtual void applyChromaEnabled(bool enabled);
    virtual void applyChromaPolicy(const ChromaPolicy &policy);

    /**
     * Restart the encoded stream so a codec change (setVideoCodec()) takes effect on a stream that
     * is already running. The default implementation only logs; PlasmaScreencastV1Session restarts
     * through its existing deferred re-attach.
     */
    virtual void restartStreamForCodecChange();

    /**
     * setStreamingEnabled(true) on a session that already started: get the stopped encoder running
     * again. The default calls startEncoder().
     */
    virtual void resumeStreaming();

    /**
     * AUD-FIX12: the running encoded stream was reconfigured (frame rate, quality). The default
     * does nothing; PlasmaScreencastV1Session arms its EncoderWatchdog.
     */
    virtual void encoderReconfigured();

private:
    class Private;
    const std::unique_ptr<Private> d;
};

}
```

`src/AbstractSession.cpp`:
- Delete the two PipeWire includes (12-13) and move the whole anonymous namespace (lines 21-188) out; it goes verbatim into `PipeWireSession.cpp` (Step 4).
- Delete `Private::encodedStream`; the destructor becomes `AbstractSession::~AbstractSession() = default;`.
- Delete `stream()`, `abandonStreamProducer()`, `onStreamActiveChanged()`.
- Replace the encoder-touching functions with these (keep all others unchanged):

```cpp
void AbstractSession::setVideoQuality(quint8 quality)
{
    const bool changed = d->quality != quality;
    d->quality = quality;
    if (hasEncoder()) {
        applyVideoQuality(quality, changed);
    }
}

void AbstractSession::setVideoCodec(VideoCodec codec)
{
    const bool changed = d->codec != codec;
    d->codec = codec;
    if (hasEncoder()) {
        applyVideoCodec(codec, changed);
    }
}

void AbstractSession::setEncoderSettings(const CodecPolicy::EncoderSettings &settings)
{
    // Only a backend other than the one really running needs a restart (after KPipeWire's own
    // H.264 fallback the policy follows the running backend, which must not restart it).
    const bool backendChanged = d->runningHardware && *d->runningHardware != settings.hardware;
    d->encoderSettings = settings;
    if (hasEncoder()) {
        applyEncoderSettings(settings, backendChanged);
    }
}

void AbstractSession::setChromaEnabled(bool enabled)
{
    d->chromaEnabled = enabled;
    if (hasEncoder()) {
        applyChromaEnabled(enabled);
    }
}

void AbstractSession::setChromaPolicy(const ChromaPolicy &policy)
{
    d->chromaPolicy = policy;
    if (hasEncoder()) {
        applyChromaPolicy(policy);
    }
}

bool AbstractSession::streamActive() const
{
    return d->externalStreamActive || encoderActive();
}

void AbstractSession::setStreamingEnabled(bool enable)
{
    d->enabled = enable;

    if (enable && !d->started) {
        start();
        return;
    }

    if (hasEncoder()) {
        if (enable && d->started) {
            resumeStreaming();
        } else {
            stopEncoder();
        }
    }
}

void AbstractSession::resumeStreaming()
{
    startEncoder();
}

void AbstractSession::setVideoFrameRate(quint32 framerate)
{
    const bool changed = d->frameRate != framerate;
    d->frameRate = framerate;
    if (hasEncoder()) {
        applyVideoFrameRate(framerate, changed);
    }
}

void AbstractSession::setStarted(bool s)
{
    d->started = s;
    if (s) {
        if (d->enabled && hasEncoder()) {
            startEncoder();
        }
        Q_EMIT started();
    }
}

std::optional<quint32> AbstractSession::requestedFrameRate() const
{
    return d->frameRate;
}

std::optional<quint8> AbstractSession::requestedQuality() const
{
    return d->quality;
}

bool AbstractSession::chromaEnabled() const
{
    return d->chromaEnabled;
}

ChromaPolicy AbstractSession::chromaPolicy() const
{
    return d->chromaPolicy;
}

std::optional<CodecPolicy::EncoderSettings> AbstractSession::requestedEncoderSettings() const
{
    return d->encoderSettings;
}

void AbstractSession::setRunningHardware(bool hardware)
{
    d->runningHardware = hardware;
}

bool AbstractSession::hasEncoder() const
{
    return false;
}

bool AbstractSession::encoderActive() const
{
    return false;
}

void AbstractSession::startEncoder()
{
}

void AbstractSession::stopEncoder()
{
}

void AbstractSession::applyVideoQuality(quint8, bool)
{
}

void AbstractSession::applyVideoFrameRate(quint32, bool)
{
}

void AbstractSession::applyVideoCodec(VideoCodec, bool)
{
}

void AbstractSession::applyEncoderSettings(const CodecPolicy::EncoderSettings &, bool)
{
}

void AbstractSession::applyChromaEnabled(bool)
{
}

void AbstractSession::applyChromaPolicy(const ChromaPolicy &)
{
}
```

- [ ] **Step 4: Write `PipeWireSession`**

`src/platform/linux/PipeWireSession.h`:

```cpp
// SPDX-FileCopyrightText: 2023 Aleix Pol Gonzalez <aleix.pol_gonzalez@mercedes-benz.com>
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "AbstractSession.h"
#include "krdp_export.h"

#include <PipeWireEncodedStream>
#include <PipeWireSourceStream>

namespace KRdp
{
inline CursorSample toCursorSample(const PipeWireCursor &cursor)
{
    return CursorSample{cursor.position, cursor.hotspot, cursor.texture, cursor.visible};
}

/** An AbstractSession whose encoder is a local KPipeWire PipeWireEncodedStream. */
class KRDP_EXPORT PipeWireSession : public AbstractSession
{
    Q_OBJECT
public:
    PipeWireSession();
    ~PipeWireSession() override;

protected:
    PipeWireEncodedStream *stream();
    /// Gives up the stream's producer without waiting for its thread (K4.3); false without that API.
    bool abandonStreamProducer();

    bool hasEncoder() const override;
    bool encoderActive() const override;
    void startEncoder() override;
    void stopEncoder() override;
    void applyVideoQuality(quint8 quality, bool changed) override;
    void applyVideoFrameRate(quint32 framerate, bool changed) override;
    void applyVideoCodec(VideoCodec codec, bool changed) override;
    void applyEncoderSettings(const CodecPolicy::EncoderSettings &settings, bool backendChanged) override;
    void applyChromaEnabled(bool enabled) override;
    void applyChromaPolicy(const ChromaPolicy &policy) override;
    void resumeStreaming() override;

private:
    // Re-emits streamActiveChanged, logs the encoder line, and reports the chroma capability.
    Q_SLOT void onStreamActiveChanged(bool active);

    std::unique_ptr<PipeWireEncodedStream> m_encodedStream;
};
}
```

`src/platform/linux/PipeWireSession.cpp`: the SPDX header of `AbstractSession.cpp`, then

```cpp
#include "PipeWireSession.h"

#include "StallPhase.h"
#include "krdp_logging.h"

#include <memory>

namespace KRdp
{
// <the anonymous namespace cut from AbstractSession.cpp lines 21-188, unchanged>

PipeWireSession::PipeWireSession() = default;

PipeWireSession::~PipeWireSession()
{
    StallPhase stallPhase("~AbstractSession");
    if (m_encodedStream) {
        m_encodedStream->stop();
    }
}

bool PipeWireSession::hasEncoder() const
{
    return bool(m_encodedStream);
}

bool PipeWireSession::encoderActive() const
{
    return m_encodedStream && m_encodedStream->isActive();
}

void PipeWireSession::startEncoder()
{
    m_encodedStream->start();
}

void PipeWireSession::stopEncoder()
{
    m_encodedStream->stop();
}

void PipeWireSession::applyVideoQuality(quint8 quality, bool changed)
{
    m_encodedStream->setQuality(quality);
    if (changed) {
        encoderReconfigured(); // a VA-API encoder reopens at the new QP
    }
}

void PipeWireSession::applyVideoFrameRate(quint32 framerate, bool changed)
{
    if (changed) {
        encoderReconfigured(); // KPipeWire renegotiates the PipeWire stream
    }
    m_encodedStream->setMaxFramerate({framerate, 1});
    // this buffers 1 second of frames and drops after that
    m_encodedStream->setMaxPendingFrames(framerate);
}

void PipeWireSession::applyVideoCodec(VideoCodec codec, bool changed)
{
    if (!changed && chromaModeMatches(m_encodedStream.get(), codec)) {
        return;
    }
    applyChromaModeIfSupported(m_encodedStream.get(), codec);
    if (m_encodedStream->isActive()) {
        qCInfo(KRDP) << "Codec changed to" << VideoCodecSupport::codecName(codec) << "on a running stream; restarting the encoder";
        restartStreamForCodecChange();
    }
}

void PipeWireSession::applyEncoderSettings(const CodecPolicy::EncoderSettings &settings, bool backendChanged)
{
    applySoftwareSettingsIfSupported(m_encodedStream.get(), settings);
    if (backendChanged && m_encodedStream->isActive()) {
        // Same codec, other backend: the backend policy applies from the next start. (With a
        // codec change as well, the second restart request joins the first.)
        qCInfo(KRDP) << "Encoder backend changed to" << (settings.hardware ? "hardware" : "software") << "on a running stream; restarting the encoder";
        restartStreamForCodecChange();
    }
}

void PipeWireSession::applyChromaEnabled(bool enabled)
{
    applyAuxEnabledIfSupported(m_encodedStream.get(), enabled);
}

void PipeWireSession::applyChromaPolicy(const ChromaPolicy &policy)
{
    applyChromaPolicyIfSupported(m_encodedStream.get(), policy);
}

void PipeWireSession::resumeStreaming()
{
    if (m_encodedStream->nodeId() == 0 && !m_encodedStream->isActive()) {
        // KPipeWire cleared the node when the stopped producer ended; start() would only log.
        qCWarning(KRDP) << "Cannot resume streaming: the stopped stream has no node to attach";
        Q_EMIT error();
        return;
    }
    m_encodedStream->start();
}

PipeWireEncodedStream *PipeWireSession::stream()
{
    if (!m_encodedStream) {
        m_encodedStream = std::make_unique<PipeWireEncodedStream>();
        connect(m_encodedStream.get(), &PipeWireEncodedStream::activeChanged, this, &PipeWireSession::onStreamActiveChanged);
        if (const auto frameRate = requestedFrameRate()) {
            m_encodedStream->setMaxFramerate({*frameRate, 1});
        }
        if (const auto quality = requestedQuality()) {
            m_encodedStream->setQuality(*quality);
        }
        applyChromaModeIfSupported(m_encodedStream.get(), videoCodec());
        applyAuxEnabledIfSupported(m_encodedStream.get(), chromaEnabled());
        applyChromaPolicyIfSupported(m_encodedStream.get(), chromaPolicy());
        if (const auto settings = requestedEncoderSettings()) {
            applySoftwareSettingsIfSupported(m_encodedStream.get(), *settings);
        }
        connectChromaTimingIfSupported(m_encodedStream.get(), this);
        connectActiveChromaModeIfSupported(m_encodedStream.get(), this);
        connectActiveBackendIfSupported(m_encodedStream.get(), this);
        connectEncoderFailedIfSupported(m_encodedStream.get(), this);
        // Connected here, not in the constructor: owners that connected earlier still run first.
        connect(this, &AbstractSession::encoderBackendReported, this, [this](VideoCodec, bool hardware) {
            setRunningHardware(hardware);
        });
    }
    return m_encodedStream.get();
}

bool PipeWireSession::abandonStreamProducer()
{
    return m_encodedStream && abandonProducerIfSupported(m_encodedStream.get());
}

void PipeWireSession::onStreamActiveChanged(bool active)
{
    if (active) {
        qCInfo(KRDP) << "Encoder running: codec" << VideoCodecSupport::codecName(videoCodec()) << "chroma" << activeChromaName(m_encodedStream.get());
        Q_EMIT chromaCapabilityChanged(chromaActive(m_encodedStream.get()));
    }
    Q_EMIT streamActiveChanged(active);
}
}
```

Add `${CMAKE_CURRENT_LIST_DIR}/PipeWireSession.cpp` to `platform.cmake`'s `target_sources`.

- [ ] **Step 5: Update the users**

- `PlasmaScreencastV1Session.h`: `#include "PipeWireSession.h"` instead of `"AbstractSession.h"`; `class KRDP_EXPORT PlasmaScreencastV1Session : public PipeWireSession`.
- `PlasmaScreencastV1Session.cpp:418`: `: PipeWireSession()`. Line 929 (signal-to-signal connect) becomes:

```cpp
        connect(encodedStream, &PipeWireEncodedStream::cursorChanged, this, [this](const PipeWireCursor &cursor) {
            Q_EMIT cursorUpdate(toCursorSample(cursor));
        });
```
- `server/CursorTracker.h`: line 10 `#include <PipeWireSourceStream>` becomes `#include "CursorSample.h"`; line 42 `const CursorSample &cursor`.
- `server/consoleworker.cpp` lines 289, 1741, 1775 and `examples/plasmastreamer/main.cpp:117`: `const PipeWireCursor &` becomes `const KRdp::CursorSample &`.
- `autotests/CursorShapeTest.cpp` lines 32-46: the helpers `visible()` and `hidden()` return and construct `CursorSample`.

- [ ] **Step 6: Build and run the safe tests**

A compile error "incomplete type" or "not declared" in a file that used to get a Qt type through the KPipeWire headers is fixed by including that Qt header there. Expected: all pass, including `AbstractSessionHooksTest`, `CursorShapeTest`, `ConsoleWorkerSessionTest`, `ConsoleHostControllerTest`, `VirtualSessionTransportTest`, `PlasmaScreencastUnavailableTest`; boundary check clean.

- [ ] **Step 7: Commit**

```bash
cd $W && git add -A src server examples autotests scripts/check-platform-boundary.py
git commit -m "platform: AbstractSession without KPipeWire; local encoder in PipeWireSession" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 5: Encoder probe to the platform layer

**Files:**
- Create: `src/platform/linux/EncoderProbeLinux.cpp`
- Modify: `src/EncoderSupport.cpp`, `src/platform/linux/platform.cmake`, `scripts/check-platform-boundary.py`

**Interfaces:**
- `src/EncoderSupport.h` is unchanged. Neutral file keeps `softwareForced`, `applyOverride`, `assemble`, `videoCapabilities` (both), `describe`. Platform file defines `KRdp::selectVaapiDriver`, `EncoderSupport::applyProcessOverrides`, `probeUncached`, `probe`.

- [ ] **Step 1: Delete the `src/EncoderSupport.cpp` entry from `PENDING`; run the check; expect FAIL.**

- [ ] **Step 2: Move the host code, unchanged**

Line numbers are of the file as it is now. Into `EncoderProbeLinux.cpp`:
- lines 29-162: the first `namespace KRdp { ... }` block (render-node helpers, `selectVaapiDriver()`);
- lines 172-376: the helpers `hasEncoder` through `liveBitrateChange` (everything in the anonymous namespace of `KRdp::EncoderSupport` except the `using` lines and `parseBackends`);
- lines 394-402: `applyProcessOverrides()`;
- line 492 to the end of `probe()`: `probeUncached()` and `probe()`.

The new file's frame:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "EncoderSupport.h"

#include "RenderNodes.h"
#include "krdp_logging.h"

#include <PipeWireEncodedStream>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QStringList>

#include <algorithm>
#include <mutex>
#include <optional>
#include <vector>

#include <unistd.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/log.h>
}

// block 1: lines 29-162

namespace KRdp::EncoderSupport
{
namespace
{
using CodecPolicy::Backends;
using CodecPolicy::Encoders;
using CodecPolicy::Family;

// block 2: lines 172-376
}

// block 3: applyProcessOverrides(); block 4: probeUncached() and probe()
}
```

The neutral file keeps the `using` lines and `parseBackends` in its anonymous namespace, and drops the includes `RenderNodes.h`, `PipeWireEncodedStream`, `QDir`, `QElapsedTimer`, `QFile`, `unistd.h`, the libav block, `mutex` and `vector`.

Add `${CMAKE_CURRENT_LIST_DIR}/EncoderProbeLinux.cpp` to `platform.cmake`.

- [ ] **Step 3: Verify it is a pure move**

```bash
cd $W && git show HEAD:src/EncoderSupport.cpp | grep -vE '^\s*$|^#include|^namespace|^[{}]|^using|^extern' | sort > /tmp/m1/enc.before
cat src/EncoderSupport.cpp src/platform/linux/EncoderProbeLinux.cpp | grep -vE '^\s*$|^#include|^namespace|^[{}]|^using|^extern' | sort > /tmp/m1/enc.after
diff /tmp/m1/enc.before /tmp/m1/enc.after
```

Expected: differences only in comment and SPDX lines.

- [ ] **Step 4: Build and run the safe tests** (`CodecRequestTest` and `VideoCodecHostTest` cover the neutral half; `EncoderSupportTest` is `gpu` and runs in Task 8). Boundary check clean.

- [ ] **Step 5: Commit**

```bash
cd $W && git add -A src scripts/check-platform-boundary.py
git commit -m "platform: the host encoder probe is a Linux source" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 6: Link statistics

**Files:**
- Create: `src/platform/LinkStatistics.h`, `src/platform/linux/LinkStatisticsLinux.cpp`, `autotests/LinkStatisticsTest.cpp`
- Modify: `src/RdpConnection.h:118-134`, `src/RdpConnection.cpp:35-43,956-995`, `src/platform/linux/platform.cmake`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake` (`KRDP_TEST_LABEL_loopback`), `scripts/check-platform-boundary.py`

**Interfaces:**
- Produces: `struct KRdp::TcpInfo` (same fields as today), `qint64 KRdp::Platform::socketQueuedBytes(qintptr)`, `std::optional<KRdp::TcpInfo> KRdp::Platform::tcpInfo(qintptr)`. `RdpConnection::TcpInfo` remains as an alias, so no caller changes.

- [ ] **Step 1: Write the failing test**

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "platform/LinkStatistics.h"

using namespace KRdp;

class LinkStatisticsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void invalidSocketIsUnknown()
    {
        QCOMPARE(Platform::socketQueuedBytes(-1), qint64(-1));
        QVERIFY(!Platform::tcpInfo(-1));
    }

    void connectedSocketReportsAndClosedOneDoesNot()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.serverPort());
        QVERIFY(client.waitForConnected(2000));
        const qintptr socket = client.socketDescriptor();
        QVERIFY(Platform::socketQueuedBytes(socket) >= 0);
        const auto info = Platform::tcpInfo(socket);
        QVERIFY(info);
        QVERIFY(info->rttUs > 0);
        client.abort();
        QCOMPARE(Platform::socketQueuedBytes(socket), qint64(-1));
        QVERIFY(!Platform::tcpInfo(socket));
    }
};

QTEST_GUILESS_MAIN(LinkStatisticsTest)
#include "LinkStatisticsTest.moc"
```

```cmake
add_executable(LinkStatisticsTest LinkStatisticsTest.cpp)
target_link_libraries(LinkStatisticsTest PRIVATE Qt6::Test Qt6::Core Qt6::Network KRdp)
add_test(NAME LinkStatisticsTest COMMAND LinkStatisticsTest)
```

Add `LinkStatisticsTest` to `KRDP_TEST_LABEL_loopback`. In `PENDING` delete the whole `src/RdpConnection.cpp` entry.

- [ ] **Step 2: Build; expect `platform/LinkStatistics.h: No such file`.**

- [ ] **Step 3: Write the contract** (`src/platform/LinkStatistics.h`)

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "krdp_export.h"

#include <QtGlobal>

#include <optional>

namespace KRdp
{
/** What the kernel says about a connection's TCP socket. */
struct TcpInfo {
    qint64 rttUs = 0; ///< smoothed round-trip time
    qint64 rttVarUs = 0; ///< its mean deviation (jitter)
    quint64 totalRetransmits = 0; ///< segments retransmitted since the connection opened
    /// AUD-FIX12: the kernel's latest delivery-rate sample (tcpi_delivery_rate, bytes/s; 0 = none)
    quint64 deliveryRateBytesPerSecond = 0;
    /// ...and whether it was application-limited (tcpi_delivery_rate_app_limited): the sender
    /// had less to send than the path could take, so the rate says nothing about the path.
    bool deliveryRateAppLimited = true;
    /// AUD-FIX13 (LinkEvidence): the kernel's windowed minimum RTT (tcpi_min_rtt, us; 0 = unknown)
    qint64 minRttUs = 0;
    /// ...time busy sending and time limited by the peer's receive window (running totals, us);
    /// absent on a kernel without them
    std::optional<quint64> busyUs;
    std::optional<quint64> rwndLimitedUs;
};

namespace Platform
{
/** Bytes still held for the socket (unsent plus unacknowledged), or -1 when unknown. */
KRDP_EXPORT qint64 socketQueuedBytes(qintptr socket);
KRDP_EXPORT std::optional<TcpInfo> tcpInfo(qintptr socket);
}
}
```

- [ ] **Step 4: Linux implementation** (`src/platform/linux/LinkStatisticsLinux.cpp`)

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "platform/LinkStatistics.h"

#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <linux/sockios.h>

#include <cstddef>

namespace KRdp::Platform
{
qint64 socketQueuedBytes(qintptr socket)
{
    int queued = 0;
    if (socket < 0 || ::ioctl(int(socket), SIOCOUTQ, &queued) != 0) {
        return -1;
    }
    return queued;
}

std::optional<TcpInfo> tcpInfo(qintptr socket)
{
    if (socket < 0) {
        return std::nullopt;
    }
    tcp_info info{};
    socklen_t length = sizeof(info);
    if (::getsockopt(int(socket), IPPROTO_TCP, TCP_INFO, &info, &length) != 0 || length < offsetof(tcp_info, tcpi_total_retrans) + sizeof(info.tcpi_total_retrans)) {
        return std::nullopt;
    }
    TcpInfo result{qint64(info.tcpi_rtt), qint64(info.tcpi_rttvar), quint64(info.tcpi_total_retrans)};
    if (length >= offsetof(tcp_info, tcpi_delivery_rate) + sizeof(info.tcpi_delivery_rate)) {
        // glibc's tcp_info leaves out <linux/tcp.h>'s tcpi_delivery_rate_app_limited: bit 0 of the
        // byte after tcpi_snd_wscale/tcpi_rcv_wscale (the one before tcpi_rto).
        static_assert(offsetof(tcp_info, tcpi_rto) == 8, "tcp_info layout: the app-limited bit is byte 7");
        const auto *bytes = reinterpret_cast<const unsigned char *>(&info);
        result.deliveryRateBytesPerSecond = quint64(info.tcpi_delivery_rate);
        result.deliveryRateAppLimited = (bytes[offsetof(tcp_info, tcpi_rto) - 1] & 0x1) != 0;
    }
    if (length >= offsetof(tcp_info, tcpi_min_rtt) + sizeof(info.tcpi_min_rtt)) {
        result.minRttUs = qint64(info.tcpi_min_rtt == ~0u ? 0 : info.tcpi_min_rtt);
    }
    if (length >= offsetof(tcp_info, tcpi_rwnd_limited) + sizeof(info.tcpi_rwnd_limited)) {
        result.busyUs = quint64(info.tcpi_busy_time);
        result.rwndLimitedUs = quint64(info.tcpi_rwnd_limited);
    }
    return result;
}
}
```

Add it to `platform.cmake`.

- [ ] **Step 5: Use it from `RdpConnection`**

`src/RdpConnection.h`: add `#include "platform/LinkStatistics.h"`; replace the nested `struct TcpInfo {...};` (lines 118-134) with `using TcpInfo = KRdp::TcpInfo;`.

`src/RdpConnection.cpp`: delete `#include <sys/ioctl.h>`, `<netinet/tcp.h>`, `<cstddef>` and `<linux/sockios.h>`; keep `<sys/socket.h>` and `<netinet/in.h>`. Replace both functions:

```cpp
qint64 RdpConnection::socketQueuedBytes() const
{
    if (d->state == State::Closed) {
        return -1;
    }
    return Platform::socketQueuedBytes(d->socketHandle);
}

std::optional<RdpConnection::TcpInfo> RdpConnection::tcpInfo() const
{
    if (d->state == State::Closed) {
        return std::nullopt;
    }
    return Platform::tcpInfo(d->socketHandle);
}
```

- [ ] **Step 6: Build and run the safe tests.** Expected: all pass including `LinkStatisticsTest` and the loopback video/clipboard tests; boundary check clean.

- [ ] **Step 7: Commit**

```bash
cd $W && git add -A src autotests scripts/check-platform-boundary.py
git commit -m "platform: socket queue and TCP_INFO behind LinkStatistics" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 7: The small leaks (evdev codes, keysym, secure zero, peer uid, socket, stall signal)

**Files:**
- Create: `src/EvdevCodes.h`, `src/platform/linux/PlatformPrimitives.h`, `src/platform/linux/PlatformKeysym.h`, `autotests/PlatformPrimitivesTest.cpp`
- Modify: `src/InputMapping.h:8,24-32`, `src/LockKeySync.h:10,85`, `src/InputHandler.cpp:13,276`, `src/PasswordScrub.h:33`, `src/PamConversation.h:32,87,91`, `src/StallDetector.cpp:26-29`, `server/ConsoleWorkerEndpoint.cpp:541-545`, `server/WorkerSocketBinding.h` (`socketPathViaDescriptor`, `bindListening`), `autotests/InputMappingTest.cpp`, `autotests/LockKeySyncTest.cpp`, `autotests/CMakeLists.txt`, `autotests/TestLabels.cmake`, `scripts/check-platform-boundary.py`

**Interfaces:**
- `KRdp::Evdev::{ButtonLeft, ButtonRight, ButtonMiddle, ButtonSide, ButtonExtra, KeyCapsLock, KeyNumLock, KeyScrollLock}`
- `KRdp::Platform::secureZero(void *, size_t)`, `std::optional<uint32_t> peerUserId(int socket)`, `int listenerSocket()`, `QByteArray pathInDirectory(int directoryFd, const QByteArray &name)`, `int stallBacktraceSignal()`, `uint32_t keysymForCharacter(char32_t)`

- [ ] **Step 1: Write the failing test**

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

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
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        const auto peer = Platform::peerUserId(pair[0]);
        ::close(pair[0]);
        ::close(pair[1]);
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

    void pathAndSignalKeepTheirValues()
    {
        QCOMPARE(Platform::pathInDirectory(7, "worker"), QByteArray("/proc/self/fd/7/worker"));
        QCOMPARE(Platform::stallBacktraceSignal(), SIGRTMIN + 5);
    }
};

QTEST_GUILESS_MAIN(PlatformPrimitivesTest)
#include "PlatformPrimitivesTest.moc"
```

```cmake
add_executable(PlatformPrimitivesTest PlatformPrimitivesTest.cpp)
target_link_libraries(PlatformPrimitivesTest PRIVATE Qt6::Test Qt6::Core)
add_test(NAME PlatformPrimitivesTest COMMAND PlatformPrimitivesTest)
```

Add it to the unit list. In `PENDING` delete every entry except:

```python
PENDING = {
    # plan 2: descriptor-pressure count; a platform without /proc reports "unknown".
    "src/Server.cpp": ["/proc/"],
    # plan 2: already guarded by KRDP_HAVE_SYSTEMD.
    "src/SystemdNotify.cpp": ["systemd/sd-daemon.h"],
}
```

In `autotests/InputMappingTest.cpp` and `autotests/LockKeySyncTest.cpp` add `#include <linux/input-event-codes.h>` after `<QTest>`. Their existing assertions against `BTN_*`/`KEY_*` then prove the neutral numbers equal the Linux ones.

- [ ] **Step 2: Build; expect `PlatformPrimitives.h: No such file`.**

- [ ] **Step 3: Write the three headers**

`src/EvdevCodes.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <cstdint>

/** Evdev numbers are the neutral form of keys and buttons on every platform. */
namespace KRdp::Evdev
{
inline constexpr uint32_t KeyCapsLock = 58;
inline constexpr uint32_t KeyNumLock = 69;
inline constexpr uint32_t KeyScrollLock = 70;
inline constexpr int ButtonLeft = 0x110;
inline constexpr int ButtonRight = 0x111;
inline constexpr int ButtonMiddle = 0x112;
inline constexpr int ButtonSide = 0x113;
inline constexpr int ButtonExtra = 0x114;
}
```

`src/platform/linux/PlatformPrimitives.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

// Header-only: used by headers that tests and static libraries compile on their own.

#include <QByteArray>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <string.h>
#include <sys/socket.h>

namespace KRdp::Platform
{
inline void secureZero(void *data, size_t size)
{
    ::explicit_bzero(data, size);
}

/** The user id of the process at the other end of a local socket; nullopt when it cannot be read. */
inline std::optional<uint32_t> peerUserId(int socket)
{
    ucred credentials{};
    socklen_t length = sizeof(credentials);
    if (::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0 || length != sizeof(credentials)) {
        return std::nullopt;
    }
    return uint32_t(credentials.uid);
}

/** A non-blocking, close-on-exec local stream socket, or -1. */
inline int listenerSocket()
{
    return ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
}

/** A bindable path to \a name inside the directory held open as \a directoryFd. */
inline QByteArray pathInDirectory(int directoryFd, const QByteArray &name)
{
    return "/proc/self/fd/" + QByteArray::number(directoryFd) + "/" + name;
}

/** The signal that makes a blocked main thread print its backtrace. */
inline int stallBacktraceSignal()
{
    return SIGRTMIN + 5;
}
}
```

`src/platform/linux/PlatformKeysym.h`:

```cpp
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <cstdint>

#include <xkbcommon/xkbcommon.h>

namespace KRdp::Platform
{
/** The X keysym of a typed character (carried as nativeVirtualKey); 0 when it has none. */
inline uint32_t keysymForCharacter(char32_t character)
{
    return xkb_utf32_to_keysym(character);
}
}
```

- [ ] **Step 4: Use them**

- `InputMapping.h`: `#include <linux/input-event-codes.h>` becomes `#include "EvdevCodes.h"`; the five returns become `Evdev::ButtonLeft`, `Evdev::ButtonMiddle`, `Evdev::ButtonRight`, `Evdev::ButtonSide`, `Evdev::ButtonExtra`.
- `LockKeySync.h`: same include swap; line 85 becomes `static constexpr Entry kKeys[] = {{CapsLock, Evdev::KeyCapsLock}, {NumLock, Evdev::KeyNumLock}, {ScrollLock, Evdev::KeyScrollLock}};`
- `InputHandler.cpp`: `#include <xkbcommon/xkbcommon.h>` becomes `#include "PlatformKeysym.h"`; line 276 becomes `auto keysym = Platform::keysymForCharacter(text.toUcs4().first());`
- `PasswordScrub.h`, `PamConversation.h`: add `#include "PlatformPrimitives.h"`; each `::explicit_bzero(` becomes `KRdp::Platform::secureZero(`; drop `<strings.h>` from `PasswordScrub.h`.
- `StallDetector.cpp`: add the include; `backtraceSignal()` returns `Platform::stallBacktraceSignal();`.
- `ConsoleWorkerEndpoint.cpp`: add the include; replace the `ucred` declarations and the `if` condition (lines 541-545) with

```cpp
    // Only the selected session's uid may even attempt the token handshake.
    const auto peer = Platform::peerUserId(int(candidate->socketDescriptor()));
    if (!peer || *peer != m_target.uid) {
```
  (the body of the `if` is unchanged).
- `WorkerSocketBinding.h`: add the include; `socketPathViaDescriptor()` returns `Platform::pathInDirectory(int(m_fd), m_name)`; in `bindListening` use `const int listener = Platform::listenerSocket();`.

- [ ] **Step 5: Build and run the safe tests**

Expected: all pass, including `InputMappingTest`, `LockKeySyncTest`, `PasswordScrubTest`, `PamConversationTest`, `StallDetectorTest`, `WorkerSocketBindingTest`, `ConsoleWorkerEndpointHardeningTest`; boundary check prints `clean (2 pending)`.

- [ ] **Step 6: Commit**

```bash
cd $W && git add -A src server autotests scripts/check-platform-boundary.py
git commit -m "platform: evdev codes, keysym, secure zero, peer uid, socket and stall signal seams" -m "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
Claude-Session: https://claude.ai/code/session_01EVEmbkaRiHew8xMyEm3DoM"
```

---

### Task 8: Gate: packaging equivalence and the full suite on Sol

**Files:**
- Modify: `docs/testing.md` (the Quick reference section)
- Create (outside the repo): `evidence/2026-12-08-macos-platform-layer/{head/,SUMMARY.md}`

- [ ] **Step 1: Document the check.** Add to `docs/testing.md` after the Quick reference block:

```markdown
`PlatformBoundaryCheck` (`unit`) fails when code shared between platforms uses a Linux-only header, symbol or path.
Put the Linux code in `src/platform/linux/` and declare the contract in `src/` or `src/platform/`. Its `PENDING`
list names the uses still allowed; it only shrinks.
```

Commit with message `docs: the platform boundary check` and the two attribution lines.

- [ ] **Step 2: Compare the system-package install tree, base against head (builds only; nothing is run or installed)**

```bash
export W=/home/westers/dev/krdp/.work/macos-server P=/home/westers/dev/krdp/.work/macos-server/.deps/kpipewire
mkdir -p $W/.deps/pkgcmp/base-src && git -C $W archive 25f9fbbe | tar -x -C $W/.deps/pkgcmp/base-src
for t in base head; do
  src=$W; [[ $t == base ]] && src=$W/.deps/pkgcmp/base-src
  cmake -S $src -B $W/.deps/pkgcmp/$t -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=/usr \
    -DKDE_INSTALL_USE_QT_SYS_PATHS=ON -DKDE_SKIP_RPATH_SETTINGS=TRUE -DCMAKE_INSTALL_RPATH=/usr/lib/x86_64-linux-gnu/farside \
    -DBUILD_TESTING=OFF -DBUILD_EXAMPLES=OFF -DKRDP_BUILD_SYSTEM_PACKAGE=ON \
    -DKPipeWire_DIR=$P/lib/x86_64-linux-gnu/cmake/KPipeWire -DKRDP_PRIVATE_KPIPEWIRE_LIBDIR=$P/lib/x86_64-linux-gnu
  TMPDIR=/var/tmp nice -n 19 cmake --build $W/.deps/pkgcmp/$t -j8
  DESTDIR=$W/.deps/pkgcmp/root-$t cmake --install $W/.deps/pkgcmp/$t     # DESTDIR is mandatory
  (cd $W/.deps/pkgcmp/root-$t && find . -type f -o -type l | sort) > $W/.deps/pkgcmp/files-$t
  (cd $W/.deps/pkgcmp/root-$t && find . -type f -exec sh -c 'head -c4 "$1" | grep -q "^.ELF" && { echo "$1"; readelf -d "$1" | grep -o "NEEDED.*" | sed "s/.*\[/  /;s/\]//" | sort; }' _ {} \; ) > $W/.deps/pkgcmp/needed-$t
done
diff $W/.deps/pkgcmp/files-base $W/.deps/pkgcmp/files-head; diff $W/.deps/pkgcmp/needed-base $W/.deps/pkgcmp/needed-head
```

Pass: the file lists are identical (so `package-farside.sh`'s contract list needs no change). `NEEDED` differences are acceptable only if a binary lost a library it did not use; a new library means a changed `Depends` and must be reported. `libFarsideRdp`'s exported symbols change (private library, shipped with all its users in one deb; `SOVERSION` unchanged).

- [ ] **Step 3: Invariant checks**

```bash
cd $W && git diff --stat 5e6a62fd -- server/ConsoleWorkerWire.h packaging CMakeLists.txt
git diff 5e6a62fd -- CMakeLists.txt | grep -c PROJECT_VERSION      # expected 0
grep -rn '__APPLE__' src server                                    # expected: nothing
python3 -I scripts/check-platform-boundary.py                      # clean (2 pending)
```

`server/ConsoleWorkerWire.h` and `packaging` show no change.

- [ ] **Step 4: Full suite on Sol**

```bash
export W=/home/westers/dev/krdp/.work/macos-server E=/home/westers/dev/farside/evidence/2026-12-08-macos-platform-layer
ssh -o BatchMode=yes sol 'mkdir -p /var/tmp/farside-mac1/krdp-head'
git -C $W archive HEAD | ssh -o BatchMode=yes sol 'tar -x -C /var/tmp/farside-mac1/krdp-head'
ssh -o BatchMode=yes sol 'bash -s -- head' < $E/sol-gate.sh        # run in the background
mkdir -p $E/head && scp -o BatchMode=yes 'sol:/var/tmp/farside-mac1/logs-head/{results,totals,ctest}.txt' $E/head/
diff $E/base/results.txt $E/head/results.txt
diff $E/base/totals.txt $E/head/totals.txt
```

Pass criteria:
- `results.txt`: the only differences are added lines for `PlatformBoundaryCheck`, `PlatformBoundarySelfTest`, `MediaEndpointsTest`, `AbstractSessionHooksTest`, `LinkStatisticsTest`, `PlatformPrimitivesTest`, all passed.
- `totals.txt`: no existing test has fewer passed, more failed or more skipped cases.
- A single timing flake may be re-run once with `ctest -R <name>`; report both results. Anything else: stop and report.

- [ ] **Step 5: Cleanup pass** (project housekeeping rule)

```bash
ssh -o BatchMode=yes sol 'pgrep -a -u "$USER" "pipewire|wireplumber|kwin_wayland|dbus-run-session|ctest|ninja" ; coredumpctl list --since -3h --no-pager | tail -5'
ssh -o BatchMode=yes sol 'rm -rf -- /tmp/fm1 /tmp/fm1t /var/tmp/farside-mac1'
rm -rf -- "${W:?}/.deps/pkgcmp" /tmp/m1
```

Review the `pgrep` output first: Sol's own session processes are not yours. `TerminateHandlerTest` leaves deliberate SIGABRT entries with no stored core.

- [ ] **Step 6: Write `SUMMARY.md`** in the evidence folder: base and head commit, the two diffs, the packaging comparison, what was not exercised (no live RDP session, no pictures, no device or audio check against a real desktop, no deb built, nothing installed), cleanup done. Do not push, merge, package or deploy.

---

## What this plan does not prove

No live connection is made. The suite does not show a picture from a real Plasma desktop (`WorkerEndToEndTest` rows skip on Sol), so before any release of this branch Steve should have one Console and one Virtual smoke test on Sol: picture, cursor shape and hide, sound, microphone, resize.

## Plans 2-6

**Plan 2: Mac build, broker and worker, login, picture, input** (spec §6 step 2; done when a connection from Buzz works and the real password unlocks). It begins with the two risk tests, before any product code: capture and input from a launchd agent (the spike used a hand-run app), and unlock of the locked screen with the real password plus Return. Then: `src/platform/mac/` and the Mac branches of the top-level and server CMake (today `server/CMakeLists.txt`, the `find_package` list and `consolehost.cpp` are Linux throughout); ScreenCaptureKit/VideoToolbox session; CGEvent input with a key table that also handles keysym-only Unicode events; PAM service name; console-user session state; and a new worker admission path. That last one is a protocol design point: today the broker launches the worker and the Hello is accepted only with the per-launch token and logind session id, neither of which a launchd-started agent has. It must be replaced by peer uid plus code signature, with the socket in a root-owned directory, and any `ConsoleWorkerWire` change bumps the version for both platforms. The two pending boundary entries are resolved here.

**Plan 3: Wake, lock on disconnect, launchd services** (step 3; done when it works after logout/login and after a reboot with a login at the Mac). Display wake plus a held stay-awake assertion; lock on every disconnect, including broker loss and lock-on-start after a worker crash, confirmed by the session reporting locked; the lock method (synthesised Ctrl-Cmd-Q or the private login call) is chosen by test; LaunchDaemon and Aqua LaunchAgent plists; detect and report a screen-recording re-prompt.

**Plan 4: Multi-monitor, zero monitor, resize** (step 4; done when plug/unplug checks pass). Starts with a small probe of moving the desktop and lock screen onto virtual displays, mirroring and restore. One surface per monitor, capture restart on every display change plus a silent-stream watchdog, `CGVirtualDisplay` isolated in one file with a fallback to real displays, journalled arrangement replayed at worker start, and a test that killing the worker removes its displays. An SSH recovery route is confirmed first.

**Plan 5: Clipboard and sound** (step 5; done when both directions and files work). `NSPasteboard` polled by change count feeding the shared clipboard logic; Mac file staging, which needs a neutral form of `HostFiles.h` and `HostFileStaging.h` (`O_PATH`, `renameat2`, `st_mtim`); system audio from ScreenCaptureKit sent over the existing external-audio worker path; microphone and camera endpoints stay unavailable and unadvertised.

**Plan 6: Installer and signing** (step 6; done when a clean install works, an update keeps permissions and uninstall is clean). Script-built installer and uninstaller, every binary and every library the root broker loads inside a root-owned bundle, self-made signing certificate (verify grants survive an update), TLS certificate at install, root-owned config file, permission checks that refuse a connection naming the missing grant, failed-login rate limit.

## Self-review

- Spec coverage for step 1: §3.1 known leaks `AbstractSession.h` (Task 4), `RdpConnection`/`Server` PipeWire (Task 3), `InputHandler` evdev (Task 7), core link libraries (Task 2); `consoleworker.cpp`'s Plasma members and `kscreen-doctor` stay on purpose (it is the Linux worker). §6 "each platform interface gets tests with fakes": session hooks use a fake; the other contracts are tested against the Linux implementation, which is what exists. Done-criterion: Task 8.
- Review Focus lines each have a test in Tasks 3, 4, 6, 7.
- Names are consistent across tasks: `Platform::stopAudioPlaybackSource`, `waitForAudioStops`, `toCursorSample`, `requestedEncoderSettings`, `setRunningHardware`, `apply*` hooks, `PENDING`, `KRDP_PLATFORM_DIR`.
- Not verified while planning: nothing was compiled; line numbers are from `25f9fbbe`. The boundary script and its self-test were run read-only from a scratch folder against that tree (52 pending entries, 5 self-tests pass).
