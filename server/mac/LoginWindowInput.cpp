// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The real system under the login-window input path: the spawn of the helper, the console reads, IOHIDPostEvent.
// Everything with logic is in LoginWindowInputPoster.h, LoginWindowHelperProcess.h and LoginWindowInputLoop.h (tested without a Mac).
#include "LoginWindowInput.h"

#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOLLEvent.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include <crt_externs.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/socket.h>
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
#include "LoginWindowInputLoop.h"
#include "LoginWindowInputPoster.h"

namespace KRdp
{
namespace
{
using namespace LoginWindowInput;

constexpr int HelperConsoleWaitMs = 10000;

QString selfPath()
{
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    QByteArray buffer(int(size), '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
    return QString::fromLocal8Bit(buffer.constData());
}

/**
 * The uid of the `_windowserver` account, resolved once. The login window's registry entry carries this uid on a fresh boot (R8-6: 88) and
 * root's after a logout (R8-5: 0). When the account does not resolve, only 0 is accepted and one line says so.
 */
std::optional<qint64> windowServerUid()
{
    static const std::optional<qint64> uid = [] () -> std::optional<qint64> {
        if (const struct passwd *entry = ::getpwnam("_windowserver")) return qint64(entry->pw_uid);
        qWarning() << "Input (login window): the _windowserver account does not resolve; only a root-owned login window entry is accepted";
        return std::nullopt;
    }();
    return uid;
}

/**
 * Both signals about the console, read now. The store answer is "readable" when the call returned a name, or returned nothing with
 * kSCStatusOK or kSCStatusNoKey ("nobody is signed in", the normal login-window answer, P10). Every other error is "unreadable", and then
 * the uid is a sentinel that is never taken for the login window's 0.
 */
ConsoleView readConsoleView()
{
    ConsoleView view;
    uid_t uid = uid_t(-1);
    gid_t gid = 0;
    if (CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid)) {
        view.scName = QString::fromCFString(name);
        CFRelease(name);
        view.storeReadable = true;
    } else {
        view.storeReadable = storeAnswerReadable(false, SCError(), kSCStatusOK, kSCStatusNoKey);
        if (view.storeReadable) uid = 0; // nobody is signed in
    }
    view.scUid = uint(uid);
    view.session = selectConsoleSession(readConsoleUsers());
    view.windowServerUid = windowServerUid();
    return view;
}

/** One helper: this binary again, `--login-window-input-helper <fd>`. Nothing but 0, 1, 2 and the helper's end of the pair crosses the exec. */
std::optional<SpawnedHelper> spawnHelper()
{
    int pair[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
        qWarning().noquote() << "Input (login window): socketpair failed:" << QString::fromLocal8Bit(std::strerror(errno));
        return std::nullopt;
    }
    const QByteArray exe = selfPath().toLocal8Bit();
    // The helper gets its own minimal environment, not the worker's (helperEnvironment()).
    const std::vector<std::string> argumentStrings = helperArguments(exe.toStdString(), pair[1]);
    const std::vector<std::string> environmentStrings = helperEnvironment();
    std::vector<char *> args;
    for (const std::string &text : argumentStrings) args.push_back(const_cast<char *>(text.c_str()));
    args.push_back(nullptr);
    std::vector<char *> environment;
    for (const std::string &text : environmentStrings) environment.push_back(const_cast<char *>(text.c_str()));
    environment.push_back(nullptr);
    posix_spawnattr_t attributes;
    posix_spawn_file_actions_t actions;
    ::posix_spawnattr_init(&attributes);
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
    for (const int inherited : {0, 1, 2, pair[1]}) ::posix_spawn_file_actions_addinherit_np(&actions, inherited);
    pid_t pid = 0;
    const int spawned = exe.isEmpty() ? EINVAL : ::posix_spawn(&pid, exe.constData(), &actions, &attributes, args.data(), environment.data());
    ::posix_spawn_file_actions_destroy(&actions);
    ::posix_spawnattr_destroy(&attributes);
    ::close(pair[1]);
    if (spawned != 0) {
        ::close(pair[0]);
        qWarning().noquote() << "Input (login window): cannot start the helper:" << QString::fromLocal8Bit(std::strerror(spawned));
        return std::nullopt;
    }
    ::fcntl(pair[0], F_SETFD, FD_CLOEXEC);
    const int noSigPipe = 1;
    ::setsockopt(pair[0], SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof noSigPipe); // a dead helper must not kill the worker
    ::fcntl(pair[0], F_SETFL, ::fcntl(pair[0], F_GETFL) | O_NONBLOCK); // a full buffer fails the write, which replaces the helper
    qInfo().noquote() << "Input (login window): helper started, pid" << int(pid);
    return SpawnedHelper{pid, pair[0]};
}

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
        const kern_return_t status = IOServiceOpen(service, mach_task_self(), kIOHIDParamConnectType, &m_connect);
        IOObjectRelease(service);
        if (status != KERN_SUCCESS) {
            m_connect = IO_OBJECT_NULL;
            return false;
        }
        return true;
    }

    /** The return code of the post (0 = accepted). */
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
            options = kIOHIDSetCursorPosition; // absolute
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
        return IOGPoint{SInt16(clampToInt16(message.x)), SInt16(clampToInt16(message.y))};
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

volatile sig_atomic_t g_helperStop = 0;

struct HidPort {
    HidConnection &hid;
    quint32 post(const Message &message, const char **what) { return hid.post(message, what); }
};
}

std::unique_ptr<EventPoster> makeLoginWindowIohidPoster()
{
    const auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    PosterDeps deps;
    deps.spawn = spawnHelper;
    deps.readConsole = readConsoleView;
    deps.nowMs = [clock] { return clock->elapsed(); };
    deps.log = [](const QString &line) { qWarning().noquote() << line; };
    deps.logError = [](const QString &line) { qCritical().noquote() << line; };
    deps.sleepMs = [](int ms) { QThread::msleep(ulong(ms)); };
    return std::make_unique<LoginWindowInputPoster>(std::move(deps));
}

LoginWindowGate readLoginWindowGate(bool askDisplays)
{
    return loginWindowGateLazy(readConsoleView,
                               [] {
                                   CGDirectDisplayID active[16];
                                   uint32_t count = 0;
                                   return CGGetActiveDisplayList(16, active, &count) == kCGErrorSuccess ? count : 0u;
                               },
                               askDisplays);
}

bool loginWindowOnConsole()
{
    return loginWindowStillOnConsole(readConsoleView());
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
    const auto consoleNow = [] { return loginWindowStillOnConsole(readConsoleView()); };
    // The console can move between the parent's read and this start: ask again right before the drop (then the drop is skipped).
    if (const int dropped = helperPrologue(consoleNow, [&log] { return dropToConsoleUid(log); }, log)) return dropped; // 5, 6, 8 or 10, as HelperExit
    HidConnection hid;
    if (!hid.open()) {
        log(QStringLiteral("cannot open IOHIDSystem"));
        return ExitOpenFailed;
    }
    log(QStringLiteral("ready as uid %1").arg(::getuid()));
    if (!sendReady(fd)) return ExitParentGone; // the parent judges the start by this byte
    // Defence in depth: the helper asks too, before every post (and every release), and leaves when the login window is gone.
    HidPort hidPort{hid};
    const auto console = [] { return loginWindowStillOnConsole(readConsoleView()); };
    ConsoleGuardedPort<HidPort, decltype(console)> port{hidPort, console};
    return runHelperLoop(fd, port, log, g_helperStop);
}
}
