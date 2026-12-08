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
