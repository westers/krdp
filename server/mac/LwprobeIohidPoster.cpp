// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B.
// lwprobe: removed in plan B (the whole file)
#include "LwprobeIohidPoster.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOLLEvent.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include <crt_externs.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <QByteArray>
#include <QDebug>
#include <QElapsedTimer>
#include <QString>
#include <QThread>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ConsoleSessionUid.h"
#include "LoginWindowInputProtocol.h"
#include "LoginWindowProbeGuard.h"
#include "LwprobeRoute.h"

namespace KRdp
{
namespace
{
using namespace LoginWindowInput;

constexpr int WaitForConsoleMs = 120000;
constexpr int SettleMs = 3000; ///< the probe's lesson: no window-server call right as the login window appears
constexpr int HelperConsoleWaitMs = 10000;
constexpr quint32 NotPrivileged = 0xe00002c1; ///< kIOReturnNotPrivileged: the console uid is not ours (any more)

QString selfPath()
{
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    QByteArray buffer(int(size), '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
    return QString::fromLocal8Bit(buffer.constData());
}

QString hex(quint32 value)
{
    return QStringLiteral("0x%1").arg(value, 8, 16, QLatin1Char('0'));
}

QString exitText(int status)
{
    if (WIFEXITED(status)) return QStringLiteral("exit %1").arg(WEXITSTATUS(status));
    if (WIFSIGNALED(status)) return QStringLiteral("signal %1").arg(WTERMSIG(status));
    return QStringLiteral("status %1").arg(status);
}

// ---- the parent side -----------------------------------------------------------------------------------------------

class LwprobeIohidPoster final : public EventPoster
{
public:
    LwprobeIohidPoster()
    {
        m_clock.start();
    }
    ~LwprobeIohidPoster() override
    {
        stopHelper();
    }

    void post(const PlannedEvent &event) override
    {
        if (const auto message = fromPlanned(event)) {
            send(*message);
        } else if (m_logLimit.allow(m_clock.elapsed())) {
            qWarning().noquote() << "Input (login-window helper): an event of kind" << int(event.kind) << "is not posted on this path";
        }
        if (event.pauseAfterMs != 0) QThread::msleep(event.pauseAfterMs);
    }

private:
    void send(const Message &message)
    {
        if (!helperRunning()) return;
        const QByteArray frame = encode(message);
        const ssize_t written = ::send(m_fd, frame.constData(), size_t(frame.size()), 0);
        if (written == ssize_t(frame.size())) return;
        // A short or failed write loses the frame boundary: the helper is replaced, not repaired.
        if (m_logLimit.allow(m_clock.elapsed())) {
            qWarning().noquote() << "Input (login-window helper): the write failed (" << (written < 0 ? QString::fromLocal8Bit(std::strerror(errno)) : QStringLiteral("short")) << "); restarting the helper";
        }
        stopHelper();
    }

    /** True when a helper is running (started now if none is and the 5 s restart limit allows). */
    bool helperRunning()
    {
        if (m_pid > 0) {
            int status = 0;
            const pid_t done = ::waitpid(m_pid, &status, WNOHANG);
            if (done == 0) return true;
            if (m_logLimit.allow(m_clock.elapsed())) {
                qWarning().noquote() << "Input (login-window helper): the helper ended:" << (done == m_pid ? exitText(status) : QStringLiteral("lost"));
            }
            closeConnection();
            m_pid = 0;
        }
        if (!m_restartLimit.allow(m_clock.elapsed())) return false;
        return startHelper();
    }

    bool startHelper()
    {
        int pair[2] = {-1, -1};
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
            qWarning().noquote() << "Input (login-window helper): socketpair failed:" << QString::fromLocal8Bit(std::strerror(errno));
            return false;
        }
        const QByteArray exe = selfPath().toLocal8Bit();
        const QByteArray fdText = QByteArray::number(pair[1]);
        char *args[] = {const_cast<char *>(exe.constData()), const_cast<char *>("--lw-input-helper"), const_cast<char *>(fdText.constData()), nullptr};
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
            qWarning().noquote() << "Input (login-window helper): cannot start the helper:" << QString::fromLocal8Bit(std::strerror(spawned));
            return false;
        }
        ::fcntl(pair[0], F_SETFD, FD_CLOEXEC);
        // Never block the worker's event loop on a helper that stopped reading: a full buffer fails the write, which replaces it.
        ::fcntl(pair[0], F_SETFL, ::fcntl(pair[0], F_GETFL) | O_NONBLOCK);
        m_fd = pair[0];
        m_pid = pid;
        qInfo().noquote() << "Input (login-window helper): started, pid" << int(pid);
        return true;
    }

    void closeConnection()
    {
        if (m_fd >= 0) ::close(m_fd);
        m_fd = -1;
    }

    void stopHelper()
    {
        closeConnection(); // the helper sees the end of the stream and leaves
        if (m_pid > 0) {
            ::kill(m_pid, SIGTERM);
            int status = 0;
            for (int tries = 0; tries < 10 && ::waitpid(m_pid, &status, WNOHANG) == 0; ++tries) ::usleep(20 * 1000);
            m_pid = 0;
        }
    }

    pid_t m_pid = 0;
    int m_fd = -1;
    QElapsedTimer m_clock;
    Throttle m_restartLimit{RestartIntervalMs};
    Throttle m_logLimit{LogIntervalMs};
};

// ---- the helper side -----------------------------------------------------------------------------------------------

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
class HidConnection
{
public:
    ~HidConnection()
    {
        if (m_connect != IO_OBJECT_NULL) IOServiceClose(m_connect);
    }
    bool open()
    {
        const io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOHIDSystem"));
        if (service == IO_OBJECT_NULL) return false;
        const kern_return_t status = IOServiceOpen(service, mach_task_self(), 1 /* kIOHIDParamConnectType, as the probe */, &m_connect);
        IOObjectRelease(service);
        if (status != KERN_SUCCESS) {
            m_connect = IO_OBJECT_NULL;
            return false;
        }
        return true;
    }

    /** The return code of the post (0 = accepted). Unknown messages post nothing and return 0. */
    quint32 post(const Message &message, const char **what)
    {
        NXEventData data{};
        const quint32 flags = message.flags & 0xffff0000u; // NX_DEVICEINDEPENDENTMASK: the modifier bits
        IOGPoint where{0, 0};
        UInt32 type = 0;
        IOOptionBits options = 0;
        switch (message.type) {
        case Message::Type::Key:
            *what = "key";
            data.key.keyCode = message.keyCode;
            data.key.keyboardType = 0;
            data.key.repeat = 0;
            type = isModifierKeyCode(message.keyCode) ? NX_FLAGSCHANGED : (message.down ? NX_KEYDOWN : NX_KEYUP);
            break;
        case Message::Type::Pointer:
            *what = "pointer";
            where = point(message);
            type = NX_MOUSEMOVED;
            options = kIOHIDSetCursorPosition; // absolute, as the probe's iohid-abs
            break;
        case Message::Type::Button:
            *what = "button";
            where = point(message);
            type = message.button == 0 ? (message.down ? NX_LMOUSEDOWN : NX_LMOUSEUP) : (message.down ? NX_RMOUSEDOWN : NX_RMOUSEUP);
            options = kIOHIDSetCursorPosition; // the click lands where the client says, whatever moved before
            data.mouse.eventNum = SInt16(++m_clickNumber);
            data.mouse.click = message.keyCode;
            data.mouse.pressure = message.down ? 255 : 0;
            data.mouse.buttonNumber = message.button;
            data.mouse.subType = NX_SUBTYPE_DEFAULT;
            break;
        case Message::Type::Scroll:
            *what = "scroll";
            type = NX_SCROLLWHEELMOVED;
            data.scrollWheel.pointDeltaAxis1 = message.y;
            data.scrollWheel.pointDeltaAxis2 = message.x;
            data.scrollWheel.deltaAxis1 = lines(message.y);
            data.scrollWheel.deltaAxis2 = lines(message.x);
            break;
        }
        return quint32(IOHIDPostEvent(m_connect, type, where, &data, kNXEventDataVersion, flags, options));
    }

private:
    static IOGPoint point(const Message &message)
    {
        return IOGPoint{SInt16(std::clamp<qint32>(message.x, -32768, 32767)), SInt16(std::clamp<qint32>(message.y, -32768, 32767))};
    }
    static SInt16 lines(qint32 pixels)
    {
        if (pixels == 0) return 0;
        const qint32 value = std::clamp<qint32>(pixels / 10, -50, 50);
        return SInt16(value != 0 ? value : (pixels > 0 ? 1 : -1));
    }

    io_connect_t m_connect = IO_OBJECT_NULL;
    int m_clickNumber = 0;
};
#pragma clang diagnostic pop

void helperLog(const QString &line)
{
    std::fprintf(stderr, "lwprobe input helper: %s\n", qPrintable(line));
}

/** Reads exactly \a size bytes; false at the end of the stream or on an error. */
bool readFully(int fd, char *buffer, int size)
{
    int have = 0;
    while (have < size) {
        const ssize_t got = ::read(fd, buffer + have, size_t(size - have));
        if (got > 0) {
            have += int(got);
        } else if (got == 0 || errno != EINTR) {
            return false;
        }
    }
    return true;
}
}

void lwprobePrepareWorker()
{
    if (!LwprobeRoute::enabled() || ::geteuid() != 0) return;
    ::setenv("QT_ENABLE_REGEXP_JIT", "0", 1); // a root worker in the LoginWindow session cannot map JIT memory
    std::fprintf(stderr, "lwprobe route worker: waiting for a session on the console\n");
    const bool onConsole = waitForConsoleSession(WaitForConsoleMs);
    std::fprintf(stderr, "lwprobe route worker: %s; settling %d ms\n", onConsole ? "session on console" : "no session on console after the limit, going on", SettleMs);
    ::usleep(SettleMs * 1000);
}

bool lwprobeLoginWindowInputSelected()
{
    if (!LwprobeRoute::enabled()) return false; // the product path asks nothing else of the system
    QString name;
    uid_t uid = 0;
    gid_t gid = 0;
    if (CFStringRef console = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid)) {
        name = QString::fromCFString(console);
        CFRelease(console);
    }
    return ::geteuid() == 0 && consoleIsLoginWindow(name, uint(uid)); // the route switch is on (checked above)
}

std::unique_ptr<EventPoster> makeLwprobeIohidPoster()
{
    return std::make_unique<LwprobeIohidPoster>();
}

bool wantsLwprobeInputHelper(int argc, char **argv)
{
    return argc == 3 && std::strcmp(argv[1], "--lw-input-helper") == 0;
}

int runLwprobeInputHelper(int argc, char **argv)
{
    // Only the route may start it: a stray `--lw-input-helper` on a normal worker does nothing.
    if (!LwprobeRoute::enabled() || argc != 3) return ExitUsage;
    char *end = nullptr;
    const long number = std::strtol(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || number < 3 || number > 1023) return ExitUsage;
    const int fd = int(number);
    ::signal(SIGPIPE, SIG_IGN);
    const rlimit noCore{0, 0};
    ::setrlimit(RLIMIT_CORE, &noCore);
    if (!waitForConsoleSession(HelperConsoleWaitMs)) {
        helperLog(QStringLiteral("no session on the console"));
        return ExitNoConsoleSession;
    }
    if (const int dropped = dropToConsoleUid(helperLog)) return dropped; // 5 or 6, as HelperExit
    HidConnection hid;
    if (!hid.open()) {
        helperLog(QStringLiteral("cannot open IOHIDSystem"));
        return ExitOpenFailed;
    }
    helperLog(QStringLiteral("ready as uid %1").arg(::getuid()));
    QElapsedTimer clock;
    clock.start();
    Throttle logLimit(LogIntervalMs);
    for (;;) {
        char buffer[FrameSize];
        if (!readFully(fd, buffer, FrameSize)) return ExitParentGone;
        const auto message = decode(QByteArray(buffer, FrameSize));
        if (!message) {
            helperLog(QStringLiteral("a frame did not decode; leaving"));
            return ExitUsage;
        }
        const char *what = "";
        const quint32 rc = hid.post(*message, &what);
        if (rc == 0) continue;
        if (logLimit.allow(clock.elapsed())) helperLog(QStringLiteral("IOHIDPostEvent (%1) returned %2").arg(QLatin1String(what), hex(rc)));
        if (rc == NotPrivileged) return ExitConsoleChanged;
    }
}
}
