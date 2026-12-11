// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
// Compiled as Objective-C++ (see CMakeLists.txt) only for the SCShareableContent display count. Logs state and timings,
// never a password and never key text other than the three letters it types.
#include "LoginWindowProbe.h"

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h> // TISCopyCurrentKeyboardLayoutInputSource, IsSecureEventInputEnabled
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDDeviceKeys.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOHIDUserDevice.h>
#include <IOKit/hidsystem/IOLLEvent.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <mach/mach_time.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include "LoginWindowProbeGuard.h"
#include "LoginWindowProbeKeys.h"
#include "MacKeymap.h"
#include "MacSystem.h"
#include "PamConversation.h"
#include "ScreenCaptureKitSource.h"
#include "TestPatternSource.h"
#include "VtEncoder.h"

namespace KRdp
{
namespace
{
const QString LogDirectory = QStringLiteral("/var/log/farside-lwprobe");
constexpr int MaxCaptureFiles = 24; // five type variants x three captures, with room for a stray capture run
constexpr int DefaultStartDelaySeconds = 10;
constexpr int ChildTimeoutSeconds = 45;

/** Set only in a type-child process: every line it logs then carries "variant=<v>", and its capture files name it. */
QString g_variant;

/** One line: "ISO-time name key=value ...", flushed at once (launchd sends stdout to the log file). */
void say(const char *name, const QString &keyValues)
{
    const QString tagged = g_variant.isEmpty() ? keyValues : QStringLiteral("variant=%1 ").arg(g_variant) + keyValues;
    const QByteArray line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toUtf8() + ' ' + name + ' ' + tagged.toUtf8() + '\n';
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

QString text(const char *value)
{
    return QString::fromUtf8(value ? value : "");
}

QString fromCf(CFTypeRef value)
{
    if (!value) return QStringLiteral("none");
    if (CFGetTypeID(value) == CFStringGetTypeID()) {
        char buffer[256];
        return CFStringGetCString(static_cast<CFStringRef>(value), buffer, sizeof(buffer), kCFStringEncodingUTF8) ? text(buffer) : QStringLiteral("?");
    }
    if (CFGetTypeID(value) == CFBooleanGetTypeID()) return CFBooleanGetValue(static_cast<CFBooleanRef>(value)) ? QStringLiteral("true") : QStringLiteral("false");
    if (CFGetTypeID(value) == CFNumberGetTypeID()) {
        long long number = 0;
        CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt64Type, &number);
        return QString::number(number);
    }
    return QStringLiteral("other-type");
}

struct ConsoleUser {
    QString name;
    uint uid = 0;
    uint gid = 0;
    bool storeReturnedNull = true;
};

ConsoleUser consoleUser()
{
    ConsoleUser result;
    uid_t uid = 0;
    gid_t gid = 0;
    if (CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid)) {
        result.storeReturnedNull = false;
        result.name = fromCf(name);
        CFRelease(name);
    }
    result.uid = uid;
    result.gid = gid;
    return result;
}

/** The owner of /dev/console (root at the login window, the user once one is signed in); ok=false when stat failed. */
bool consoleDeviceOwner(uint *owner)
{
    struct stat info{};
    if (::stat("/dev/console", &info) != 0) return false;
    *owner = uint(info.st_uid);
    return true;
}

/** The posting guard with both signals; logs one line with every input (what the real login window reports). */
bool postingAllowed(const char *where)
{
    const ConsoleUser console = consoleUser();
    uint owner = 0;
    const bool statOk = consoleDeviceOwner(&owner);
    const bool allowed = mayPostAtLoginWindow(console.name, console.uid, statOk, owner);
    say("guard", QStringLiteral("at=%1 console-user=%2 console-uid=%3 store-null=%4 dev-console-stat-ok=%5 dev-console-owner=%6 allowed=%7")
                     .arg(QLatin1String(where), console.name.isEmpty() ? QStringLiteral("(empty)") : console.name).arg(console.uid)
                     .arg(console.storeReturnedNull ? 1 : 0).arg(statOk ? 1 : 0).arg(owner).arg(allowed ? 1 : 0));
    return allowed;
}

QString managerName()
{
    QString result = QStringLiteral("unknown");
    if (FILE *pipe = ::popen("/bin/launchctl managername 2>&1", "r")) {
        char buffer[128] = {};
        if (std::fgets(buffer, sizeof(buffer), pipe)) result = text(buffer).trimmed();
        ::pclose(pipe);
    }
    return result;
}

QString keyboardLayoutId()
{
    QString result = QStringLiteral("none");
    if (TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource()) {
        result = fromCf(TISGetInputSourceProperty(source, kTISPropertyInputSourceID));
        CFRelease(source);
    }
    return result;
}

QString sessionValue(CFDictionaryRef session, CFStringRef key)
{
    return fromCf(CFDictionaryGetValue(session, key));
}

// ---- env ---------------------------------------------------------------------------------------------------------------

int runEnv(const QStringList &rest)
{
    const int seconds = rest.value(0).toInt() > 0 ? rest.value(0).toInt() : 30;
    for (int second = 0; second < seconds; ++second) {
        const ConsoleUser console = consoleUser();
        say("env", QStringLiteral("uid=%1 euid=%2 HOME=%3 homePath=%4 console-user=%5 console-uid=%6 console-gid=%7")
                       .arg(::getuid()).arg(::geteuid()).arg(text(::getenv("HOME")), QDir::homePath(), console.name.isEmpty() ? QStringLiteral("(empty)") : console.name)
                       .arg(console.uid).arg(console.gid));
        uint deviceOwner = 0;
        const bool deviceOk = consoleDeviceOwner(&deviceOwner);
        say("env", QStringLiteral("store-null=%1 dev-console-stat-ok=%2 dev-console-owner=%3").arg(console.storeReturnedNull ? 1 : 0).arg(deviceOk ? 1 : 0).arg(deviceOwner));
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (!session) {
            say("env", QStringLiteral("session=null"));
        } else {
            say("env", QStringLiteral("session OnConsole=%1 LoginDone=%2 ScreenIsLocked=%3 SecuritySessionID=%4 UserName=%5")
                           .arg(sessionValue(session, kCGSessionOnConsoleKey), sessionValue(session, kCGSessionLoginDoneKey),
                                sessionValue(session, CFSTR("CGSSessionScreenIsLocked")), sessionValue(session, CFSTR("kSCSecuritySessionID")),
                                sessionValue(session, kCGSessionUserNameKey)));
            CFRelease(session);
        }
        say("env", QStringLiteral("secure-input=%1 layout=%2 manager=%3 screen-capture-access=%4 post-event-access=%5 ax-trusted=%6")
                       .arg(IsSecureEventInputEnabled() ? 1 : 0).arg(keyboardLayoutId(), managerName())
                       .arg(CGPreflightScreenCaptureAccess() ? 1 : 0).arg(CGPreflightPostEventAccess() ? 1 : 0).arg(AXIsProcessTrusted() ? 1 : 0));
        if (second + 1 < seconds) ::sleep(1);
    }
    return 0;
}

// ---- displays ----------------------------------------------------------------------------------------------------------

/** The number of displays ScreenCaptureKit offers (the same SCShareableContent call ScreenCaptureKitStream::start() makes); -1 on error. */
int shareableDisplayCount(QString *error)
{
    __block int count = -1;
    __block QString failure;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent *content, NSError *err) {
        if (content) count = int(content.displays.count);
        else failure = text(err ? err.localizedDescription.UTF8String : "no content");
        dispatch_semaphore_signal(done);
    }];
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) != 0) failure = QStringLiteral("timeout");
    if (error) *error = failure;
    return count;
}

int runDisplays(const QStringList &rest)
{
    const int seconds = rest.value(0).toInt() > 0 ? rest.value(0).toInt() : 20;
    for (int elapsed = 0; elapsed < seconds; elapsed += 2) {
        CGDirectDisplayID online[16], active[16];
        uint32_t onlineCount = 0, activeCount = 0;
        CGGetOnlineDisplayList(16, online, &onlineCount);
        CGGetActiveDisplayList(16, active, &activeCount);
        QStringList onlineIds, activeIds;
        for (uint32_t i = 0; i < onlineCount; ++i) onlineIds << QString::number(online[i]);
        for (uint32_t i = 0; i < activeCount; ++i) activeIds << QString::number(active[i]);
        say("displays", QStringLiteral("online=%1 [%2] active=%3 [%4]").arg(onlineCount).arg(onlineIds.join(QLatin1Char(','))).arg(activeCount).arg(activeIds.join(QLatin1Char(','))));
        for (uint32_t i = 0; i < onlineCount; ++i) {
            const CGDirectDisplayID id = online[i];
            say("displays", QStringLiteral("display id=%1 asleep=%2 pixels=%3x%4 builtin=%5 vendor=%6 model=%7")
                                .arg(id).arg(CGDisplayIsAsleep(id) ? 1 : 0).arg(CGDisplayPixelsWide(id)).arg(CGDisplayPixelsHigh(id))
                                .arg(CGDisplayIsBuiltin(id) ? 1 : 0).arg(CGDisplayVendorNumber(id)).arg(CGDisplayModelNumber(id)));
        }
        QString error;
        const int shareable = shareableDisplayCount(&error);
        say("displays", QStringLiteral("sck-displays=%1 error=%2").arg(shareable).arg(error.isEmpty() ? QStringLiteral("none") : error));
        if (elapsed + 2 < seconds) ::sleep(2);
    }
    return 0;
}

// ---- capture -----------------------------------------------------------------------------------------------------------

struct Shot {
    bool ok = false;
    QSize size;
    double luma = 0; ///< mean of the Y plane, 0..255 (video range 16..235)
    QByteArray y; ///< the Y plane, tightly packed
    QString path;
};

/** Keeps at most MaxCaptureFiles capture-*.png files: deletes the oldest of those names only, never anything else. */
void trimCaptureFiles(const QDir &directory)
{
    // No name filters: they compile a regular expression with the PCRE2 JIT, which the hardened runtime forbids at the login window.
    QStringList names;
    for (const QString &entry : directory.entryList(QDir::Files, QDir::Name)) {
        if (entry.startsWith(QLatin1String("capture-")) && entry.endsWith(QLatin1String(".png")))
            names.append(entry);
    }
    while (names.size() >= MaxCaptureFiles) {
        const QString oldest = names.takeFirst();
        QFile::remove(directory.filePath(oldest));
    }
}

Shot convertAndSave(CVPixelBufferRef image, bool save, const QString &label)
{
    Shot shot;
    if (CVPixelBufferGetPlaneCount(image) != 2) {
        say("capture", QStringLiteral("error=unexpected-pixel-format %1").arg(CVPixelBufferGetPixelFormatType(image)));
        return shot;
    }
    CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
    const int width = int(CVPixelBufferGetWidthOfPlane(image, 0));
    const int height = int(CVPixelBufferGetHeightOfPlane(image, 0));
    const auto *luma = static_cast<const uchar *>(CVPixelBufferGetBaseAddressOfPlane(image, 0));
    const auto *chroma = static_cast<const uchar *>(CVPixelBufferGetBaseAddressOfPlane(image, 1));
    const size_t lumaStride = CVPixelBufferGetBytesPerRowOfPlane(image, 0);
    const size_t chromaStride = CVPixelBufferGetBytesPerRowOfPlane(image, 1);
    shot.size = QSize(width, height);
    shot.y.resize(qsizetype(width) * height);
    QImage picture(width, height, QImage::Format_RGB32);
    quint64 sum = 0;
    for (int row = 0; row < height; ++row) {
        auto *out = reinterpret_cast<QRgb *>(picture.scanLine(row));
        for (int column = 0; column < width; ++column) {
            const int y = luma[size_t(row) * lumaStride + size_t(column)];
            shot.y[qsizetype(row) * width + column] = char(y);
            sum += quint64(y);
            const uchar *c = chroma + size_t(row / 2) * chromaStride + size_t(column / 2) * 2;
            const double yy = 1.164 * (y - 16), cb = c[0] - 128, cr = c[1] - 128; // BT.709 video range
            out[column] = qRgb(std::clamp(int(yy + 1.793 * cr), 0, 255), std::clamp(int(yy - 0.213 * cb - 0.533 * cr), 0, 255), std::clamp(int(yy + 2.112 * cb), 0, 255));
        }
    }
    CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
    shot.luma = double(sum) / (double(width) * height);
    shot.ok = true;
    if (save) {
        const QDir directory(LogDirectory);
        trimCaptureFiles(directory);
        const QString time = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMddTHHmmss.zzz"));
        const QString name = g_variant.isEmpty() ? QStringLiteral("capture-%1-%2.png").arg(time, label)
                                                 : QStringLiteral("capture-%1-%2-%3.png").arg(time, g_variant, label);
        const QString path = directory.filePath(name);
        if (picture.save(path, "PNG")) {
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
            shot.path = path;
        } else {
            say("capture", QStringLiteral("error=cannot-write path=%1").arg(path));
        }
    }
    return shot;
}

/** One frame through the worker's own ScreenCaptureKit source; logs the size, the mean luma and where it went. */
Shot captureOnce(const QString &label)
{
    Shot shot;
    bool finished = false;
    QEventLoop loop;
    ScreenCaptureKitSource source;
    source.start(
        5,
        [&](CVPixelBufferRef image, const FrameSource::Geometry &) {
            if (finished) return;
            finished = true;
            shot = convertAndSave(image, true, label);
            loop.quit();
        },
        [&](const FrameSource::Failure &failure) {
            say("capture", QStringLiteral("label=%1 failure kind=%2 reason=%3").arg(label).arg(int(failure.kind)).arg(failure.reason));
            if (failure.kind != FrameSource::Failure::Kind::Transient && !finished) {
                finished = true;
                loop.quit();
            }
        });
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    loop.exec();
    source.stop();
    if (shot.ok) say("capture", QStringLiteral("label=%1 size=%2x%3 mean-luma=%4 file=%5").arg(label).arg(shot.size.width()).arg(shot.size.height()).arg(shot.luma, 0, 'f', 2).arg(shot.path));
    else say("capture", QStringLiteral("label=%1 result=no-frame").arg(label));
    return shot;
}

/** How much of the picture changed between two captures (|dY| > 8): the proof that typed letters arrived. */
void logDifference(const QString &label, const Shot &before, const Shot &after)
{
    if (!before.ok || !after.ok || before.size != after.size) {
        say("diff", QStringLiteral("label=%1 result=not-comparable").arg(label));
        return;
    }
    const int width = before.size.width();
    qint64 changed = 0;
    int minX = width, minY = before.size.height(), maxX = -1, maxY = -1;
    for (qsizetype i = 0; i < before.y.size(); ++i) {
        if (std::abs(int(uchar(before.y[i])) - int(uchar(after.y[i]))) > 8) {
            ++changed;
            const int x = int(i % width), y = int(i / width);
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    say("diff", QStringLiteral("label=%1 changed-pixels=%2 of=%3 bbox=%4,%5-%6,%7")
                    .arg(label).arg(changed).arg(before.y.size()).arg(changed ? minX : -1).arg(changed ? minY : -1).arg(maxX).arg(maxY));
}

int runCapture()
{
    return captureOnce(QStringLiteral("single")).ok ? 0 : 1;
}

// ---- sleepwake ---------------------------------------------------------------------------------------------------------

int runSleepWake(const QStringList &rest)
{
    const int seconds = rest.value(0).toInt() > 0 ? rest.value(0).toInt() : 180;
    const auto power = makeMacDisplayPower();
    for (int second = 0; second < seconds; ++second) {
        const auto asleep = power->displayAsleep();
        say("sleepwake", QStringLiteral("watch second=%1 display-asleep=%2").arg(second).arg(asleep ? (*asleep ? QStringLiteral("1") : QStringLiteral("0")) : QStringLiteral("unknown")));
        ::sleep(1);
    }
    QElapsedTimer timer;
    timer.start();
    const bool declared = power->wake();
    const bool held = power->holdAwake();
    say("sleepwake", QStringLiteral("activity-declared=%1 hold=%2").arg(declared ? 1 : 0).arg(held ? 1 : 0));
    while (timer.elapsed() < 15000) {
        const auto asleep = power->displayAsleep();
        if (asleep && !*asleep) break;
        QThread::msleep(20);
    }
    const auto asleep = power->displayAsleep();
    say("sleepwake", QStringLiteral("awake-after-ms=%1 display-asleep=%2").arg(timer.elapsed()).arg(asleep ? (*asleep ? QStringLiteral("1") : QStringLiteral("0")) : QStringLiteral("unknown")));
    ::sleep(20);
    power->releaseAwake();
    say("sleepwake", QStringLiteral("released"));
    return 0;
}

// ---- type --------------------------------------------------------------------------------------------------------------
//
// `type [delaySeconds]` is a PARENT: until its delay ends it makes no CoreGraphics, Carbon, Qt GUI or ScreenCaptureKit call (a
// process that touches the window server before the login session is on the console gets a dead event source, and the first
// CGEventCreate then deadlocks inside SkyLight). It then runs one watched CHILD per event path, `type-child <variant>`.
// Variants (LoginWindowProbeKeys.h): null, combined, pid (CoreGraphics) and iohid, vhid (IOKit, no CoreGraphics event).

/** Clamped 0..120; \a rest[0] when it is a number, else the default. */
int startDelaySeconds(const QStringList &rest)
{
    bool ok = false;
    const int value = rest.value(0).toInt(&ok);
    return std::clamp(ok ? value : DefaultStartDelaySeconds, 0, 120);
}

/** Absolute path of this executable (plain dyld call, no Qt application needed). */
QString selfPath()
{
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    QByteArray buffer(int(size), '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
    return QString::fromLocal8Bit(buffer.constData());
}

/** Spawns `<self> --lw-probe type-child <variant>`, waits at most ChildTimeoutSeconds, kills it when it hangs. Returns the exit code, -1 hung. */
int runWatchedChild(const QString &self, const char *variant)
{
    const QByteArray exe = self.toLocal8Bit();
    char *args[] = {const_cast<char *>(exe.constData()), const_cast<char *>("--lw-probe"), const_cast<char *>("type-child"), const_cast<char *>(variant), nullptr};
    pid_t pid = 0;
    say("type", QStringLiteral("variant=%1 spawning child").arg(QLatin1String(variant)));
    const int spawned = ::posix_spawn(&pid, exe.constData(), nullptr, nullptr, args, *_NSGetEnviron());
    if (spawned != 0) {
        say("type", QStringLiteral("variant=%1 result=spawn-failed errno=%2").arg(QLatin1String(variant)).arg(spawned));
        return 1;
    }
    int status = 0;
    for (int waited = 0; waited < ChildTimeoutSeconds * 10; ++waited) {
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            if (WIFEXITED(status)) {
                say("type", QStringLiteral("variant=%1 result=exit rc=%2").arg(QLatin1String(variant)).arg(WEXITSTATUS(status)));
                return WEXITSTATUS(status);
            }
            say("type", QStringLiteral("variant=%1 result=signal sig=%2").arg(QLatin1String(variant)).arg(WTERMSIG(status)));
            return 1;
        }
        if (done < 0 && errno != EINTR) {
            say("type", QStringLiteral("variant=%1 result=wait-failed errno=%2").arg(QLatin1String(variant)).arg(errno));
            return 1;
        }
        ::usleep(100 * 1000);
    }
    say("type", QStringLiteral("variant=%1 result=hung killed=1").arg(QLatin1String(variant)));
    ::kill(pid, SIGKILL);
    for (int reaped = 0; reaped < 50 && ::waitpid(pid, &status, WNOHANG) == 0; ++reaped) ::usleep(100 * 1000);
    return -1;
}

/** The parent. Called after the first guard; calls nothing from CoreGraphics/Carbon/Qt GUI/ScreenCaptureKit. */
int runTypeParent(const QStringList &rest)
{
    const int delay = startDelaySeconds(rest);
    say("type", QStringLiteral("parent waiting %1 s before any window-server call").arg(delay));
    if (delay > 0) ::sleep(uint(delay));
    if (!postingAllowed("after-delay")) {
        say("type", QStringLiteral("refused: a user is signed in"));
        return 3;
    }
    const QString self = selfPath();
    if (self.isEmpty()) {
        say("type", QStringLiteral("cannot find the executable path"));
        return 1;
    }
    bool anyOk = false;
    bool first = true;
    int count = 0;
    const char *const *variants = loginWindowTypeVariants(&count);
    for (int i = 0; i < count; ++i) {
        if (!first) ::sleep(3);
        first = false;
        if (!postingAllowed("before-child")) {
            say("type", QStringLiteral("aborted: a user signed in"));
            return 3;
        }
        if (runWatchedChild(self, variants[i]) == 0) anyOk = true;
    }
    return anyOk ? 0 : 1;
}

QString hex(quint32 value)
{
    return QStringLiteral("0x%1").arg(value, 8, 16, QLatin1Char('0'));
}

/** One way of posting: pointer move and key down/up. Logs a stage line before the first potentially blocking step. */
class Sender
{
public:
    virtual ~Sender() = default;
    /** False (with \a reason) when this path cannot be set up here: the variant is then skipped, logged as unavailable. */
    virtual bool ready(QString *reason) = 0;
    virtual bool postsPointer() const { return true; }
    virtual void move(double, double) {}
    /** Where the pointer is before the first step (relative devices need it). */
    virtual void setPointerOrigin(double, double) {}
    virtual void key(quint16 code, bool down) = 0;
    /** The return code of the last post as text ("n/a" for calls that return nothing); logged on every "posted" line. */
    QString lastResult() const { return m_result; }

protected:
    QString m_result = QStringLiteral("n/a");
};

/** Direct CoreGraphics calls: \a mode null (NULL source), combined (CombinedSessionState source) or pid (NULL source, CGEventPostToPid). */
class DirectSender : public Sender
{
public:
    enum class Mode { Null, Combined, Pid };
    explicit DirectSender(Mode mode)
        : m_mode(mode)
    {
    }
    ~DirectSender() override
    {
        if (m_source) CFRelease(m_source);
    }
    bool ready(QString *reason) override
    {
        if (m_mode == Mode::Combined) {
            say("type", QStringLiteral("stage=source-create kind=combined-session-state"));
            m_source = CGEventSourceCreate(kCGEventSourceStateCombinedSessionState);
            say("type", QStringLiteral("stage=source-created source=%1").arg(m_source ? 1 : 0));
            if (!m_source) {
                *reason = QStringLiteral("CGEventSourceCreate(kCGEventSourceStateCombinedSessionState) returned NULL");
                return false;
            }
        } else if (m_mode == Mode::Pid) {
            const ConsoleUser console = consoleUser();
            m_pid = loginWindowPid(console.uid);
            if (m_pid <= 0) {
                *reason = QStringLiteral("no process named loginwindow owned by uid %1 (the console owner)").arg(console.uid);
                return false;
            }
            say("type", QStringLiteral("target-pid=%1 (loginwindow, uid %2)").arg(m_pid).arg(console.uid));
        }
        return true;
    }
    void move(double x, double y) override
    {
        const bool first = beginEvent();
        CGEventRef event = CGEventCreateMouseEvent(m_source, kCGEventMouseMoved, CGPointMake(x, y), kCGMouseButtonLeft);
        if (first) say("type", QStringLiteral("stage=first-event-created event=%1").arg(event ? 1 : 0));
        send(event, first);
    }
    void key(quint16 code, bool down) override
    {
        const bool first = beginEvent();
        CGEventRef event = CGEventCreateKeyboardEvent(m_source, CGKeyCode(code), down);
        if (first) say("type", QStringLiteral("stage=first-event-created event=%1").arg(event ? 1 : 0));
        send(event, first);
    }

private:
    /** The pid of the process named "loginwindow" that belongs to the console owner (root at the login window); every candidate is logged. */
    static pid_t loginWindowPid(uint consoleUid)
    {
        int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
        size_t size = 0;
        if (::sysctl(mib, 3, nullptr, &size, nullptr, 0) != 0) return -1;
        QByteArray buffer(int(size + 64 * sizeof(kinfo_proc)), '\0');
        size = size_t(buffer.size());
        if (::sysctl(mib, 3, buffer.data(), &size, nullptr, 0) != 0) return -1;
        const auto *procs = reinterpret_cast<const kinfo_proc *>(buffer.constData());
        pid_t found = -1;
        for (size_t i = 0; i < size / sizeof(kinfo_proc); ++i) {
            if (std::strcmp(procs[i].kp_proc.p_comm, "loginwindow") != 0) continue;
            const uint uid = procs[i].kp_eproc.e_ucred.cr_uid;
            say("type", QStringLiteral("loginwindow-candidate pid=%1 uid=%2 chosen=%3").arg(procs[i].kp_proc.p_pid).arg(uid).arg(found < 0 && uid == consoleUid ? 1 : 0));
            if (found < 0 && uid == consoleUid) found = procs[i].kp_proc.p_pid;
        }
        return found;
    }
    bool beginEvent()
    {
        const bool first = m_first;
        m_first = false;
        if (first) say("type", QStringLiteral("stage=first-event-create"));
        return first;
    }
    void send(CGEventRef event, bool first)
    {
        if (!event) return;
        if (first) say("type", QStringLiteral("stage=first-post"));
        if (m_mode == Mode::Pid) CGEventPostToPid(m_pid, event);
        else CGEventPost(kCGHIDEventTap, event);
        if (first) say("type", QStringLiteral("stage=first-posted"));
        CFRelease(event);
    }
    Mode m_mode;
    CGEventSourceRef m_source = nullptr;
    pid_t m_pid = -1;
    bool m_first = true;
};

// IOHIDPostEvent is deprecated since macOS 11 (the probe wants to know whether it still works at the login window).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
/** IOHIDPostEvent through an IOHIDSystem connection of type kIOHIDParamConnectType. No pointer step. */
class IohidSender : public Sender
{
public:
    // IOHIDPostEvent, IOLLEvent.h (NX_KEYDOWN 10, NX_KEYUP 11, NXEventData.key) and the IOHIDSystem class name are in the SDK; the
    // connect type constant (kIOHIDParamConnectType, 1 in IOHIDShared.h of earlier SDKs) is not, so it is declared here.
    static constexpr uint32_t ParamConnectType = 1;
    ~IohidSender() override
    {
        if (m_connect != IO_OBJECT_NULL) IOServiceClose(m_connect);
    }
    bool ready(QString *reason) override
    {
        say("type", QStringLiteral("stage=iohid-open"));
        const io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOHIDSystem"));
        say("type", QStringLiteral("stage=iohid-service service=%1").arg(service != IO_OBJECT_NULL ? 1 : 0));
        if (service == IO_OBJECT_NULL) {
            *reason = QStringLiteral("no IOHIDSystem service");
            return false;
        }
        const kern_return_t status = IOServiceOpen(service, mach_task_self(), ParamConnectType, &m_connect);
        IOObjectRelease(service);
        say("type", QStringLiteral("stage=iohid-opened IOServiceOpen=%1 connect=%2").arg(hex(quint32(status))).arg(m_connect));
        if (status != KERN_SUCCESS) {
            m_connect = IO_OBJECT_NULL;
            *reason = QStringLiteral("IOServiceOpen(IOHIDSystem, kIOHIDParamConnectType) failed %1").arg(hex(quint32(status)));
            return false;
        }
        return true;
    }
    bool postsPointer() const override { return false; }
    void key(quint16 code, bool down) override
    {
        NXEventData data{};
        data.key.repeat = 0;
        data.key.keyCode = code;
        data.key.keyboardType = 0;
        const IOGPoint where{0, 0};
        if (m_first) say("type", QStringLiteral("stage=first-post"));
        const kern_return_t status = IOHIDPostEvent(m_connect, down ? NX_KEYDOWN : NX_KEYUP, where, &data, kNXEventDataVersion, 0, 0);
        if (m_first) say("type", QStringLiteral("stage=first-posted"));
        m_first = false;
        m_result = QStringLiteral("IOHIDPostEvent=%1").arg(hex(quint32(status)));
    }

private:
    io_connect_t m_connect = IO_OBJECT_NULL;
    bool m_first = true;
};
#pragma clang diagnostic pop

/** Two virtual USB devices (IOHIDUserDevice): a boot keyboard and a relative 3-button mouse. Reports go out through
 *  IOHIDUserDeviceHandleReportWithTimeStamp. The mouse never sends a button. */
class VhidSender : public Sender
{
public:
    ~VhidSender() override
    {
        destroy(m_keyboard, m_keyboardCancelled, "keyboard");
        destroy(m_mouse, m_mouseCancelled, "mouse");
    }
    bool ready(QString *reason) override
    {
        m_keyboard = create(bootKeyboardReportDescriptor(), kHIDUsage_GD_Keyboard, CFSTR("Farside probe keyboard"), 0x5678, "keyboard", m_keyboardCancelled, reason);
        if (!m_keyboard) return false;
        // The keyboard is the important part: a mouse that cannot be created only skips the pointer step.
        QString mouseReason;
        m_mouse = create(mouseReportDescriptor(), kHIDUsage_GD_Mouse, CFSTR("Farside probe mouse"), 0x5679, "mouse", m_mouseCancelled, &mouseReason);
        if (!m_mouse) say("type", QStringLiteral("vhid mouse=unavailable reason=%1").arg(mouseReason));
        say("type", QStringLiteral("stage=vhid-activated waiting 1500 ms before the first report"));
        QThread::msleep(1500);
        return true;
    }
    bool postsPointer() const override { return m_mouse != nullptr; }
    void setPointerOrigin(double x, double y) override
    {
        m_lastX = x;
        m_lastY = y;
    }
    /** Relative: the delta from the last position goes out as one mouse report (clamped to +-127; the probe only moves +-5). */
    void move(double x, double y) override
    {
        if (!m_mouse) return;
        const int dx = std::clamp(int(x - m_lastX), -127, 127), dy = std::clamp(int(y - m_lastY), -127, 127);
        m_lastX += dx;
        m_lastY += dy;
        const QByteArray report = mouseReport(qint8(dx), qint8(dy));
        const IOReturn status = send(m_mouse, report);
        m_result = QStringLiteral("IOHIDUserDeviceHandleReportWithTimeStamp(mouse)=%1 dx=%2 dy=%3").arg(hex(quint32(status))).arg(dx).arg(dy);
        say("type", QStringLiteral("mouse-report rc=%1").arg(hex(quint32(status))));
        if (status != kIOReturnSuccess) {
            say("type", QStringLiteral("vhid mouse=unavailable reason=report failed %1; no more mouse reports").arg(hex(quint32(status))));
            destroy(m_mouse, m_mouseCancelled, "mouse"); // m_mouse is null from here: the keyboard goes on
        }
    }
    void key(quint16 code, bool down) override
    {
        const quint8 usage = usageFor(code);
        if (usage == 0) { // never any other key
            m_result = QStringLiteral("refused-unknown-key");
            return;
        }
        if (m_first) say("type", QStringLiteral("stage=first-post"));
        const IOReturn status = send(m_keyboard, down ? bootKeyboardReport(usage) : bootKeyboardReleaseReport());
        if (m_first) say("type", QStringLiteral("stage=first-posted"));
        m_first = false;
        m_result = QStringLiteral("IOHIDUserDeviceHandleReportWithTimeStamp=%1 usage=0x%2").arg(hex(quint32(status))).arg(usage, 2, 16, QLatin1Char('0'));
    }

private:
    IOHIDUserDeviceRef create(const QByteArray &descriptor, int usage, CFStringRef product, int productId, const char *label, __strong dispatch_semaphore_t &cancelled, QString *reason)
    {
        CFMutableDictionaryRef properties = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDataRef descriptorData = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(descriptor.constData()), descriptor.size());
        CFDictionarySetValue(properties, CFSTR(kIOHIDReportDescriptorKey), descriptorData);
        CFRelease(descriptorData);
        setNumber(properties, CFSTR(kIOHIDVendorIDKey), 0x1234);
        setNumber(properties, CFSTR(kIOHIDProductIDKey), productId);
        setNumber(properties, CFSTR(kIOHIDPrimaryUsagePageKey), kHIDPage_GenericDesktop);
        setNumber(properties, CFSTR(kIOHIDPrimaryUsageKey), usage);
        CFDictionarySetValue(properties, CFSTR(kIOHIDProductKey), product);
        CFDictionarySetValue(properties, CFSTR(kIOHIDTransportKey), CFSTR("USB"));
        say("type", QStringLiteral("stage=vhid-create device=%1 descriptor-bytes=%2").arg(QLatin1String(label)).arg(descriptor.size()));
        IOHIDUserDeviceRef device = IOHIDUserDeviceCreateWithProperties(kCFAllocatorDefault, properties, 0);
        CFRelease(properties);
        say("type", QStringLiteral("stage=vhid-created device=%1 created=%2").arg(QLatin1String(label)).arg(device ? 1 : 0));
        if (!device) {
            *reason = QStringLiteral("IOHIDUserDeviceCreateWithProperties(%1) returned NULL (no entitlement or no permission)").arg(QLatin1String(label));
            return nullptr;
        }
        m_queue = m_queue ? m_queue : dispatch_queue_create("farside.lwprobe.vhid", DISPATCH_QUEUE_SERIAL);
        IOHIDUserDeviceSetDispatchQueue(device, m_queue);
        // The cancel handler is set before Activate (the framework wants it before activation), so Cancel completes it.
        cancelled = dispatch_semaphore_create(0);
        dispatch_semaphore_t signal = cancelled;
        IOHIDUserDeviceSetCancelHandler(device, ^{
            dispatch_semaphore_signal(signal);
        });
        IOHIDUserDeviceActivate(device);
        return device;
    }
    static void destroy(IOHIDUserDeviceRef &device, dispatch_semaphore_t cancelled, const char *label)
    {
        if (!device) return;
        IOHIDUserDeviceCancel(device);
        const bool done = dispatch_semaphore_wait(cancelled, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)) == 0;
        say("type", QStringLiteral("stage=vhid-destroyed device=%1 cancel-handler=%2").arg(QLatin1String(label)).arg(done ? 1 : 0));
        CFRelease(device);
        device = nullptr;
    }
    static IOReturn send(IOHIDUserDeviceRef device, const QByteArray &report)
    {
        return IOHIDUserDeviceHandleReportWithTimeStamp(device, mach_absolute_time(), reinterpret_cast<const uint8_t *>(report.constData()), report.size());
    }
    static void setNumber(CFMutableDictionaryRef dictionary, CFStringRef key, int value)
    {
        CFNumberRef number = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &value);
        CFDictionarySetValue(dictionary, key, number);
        CFRelease(number);
    }
    /** USB usage of the only keys the probe types; 0 for anything else. */
    static quint8 usageFor(quint16 code)
    {
        switch (code) {
        case MacKeymap::Key::ANSI_F: return UsbUsage::F;
        case MacKeymap::Key::ANSI_S: return UsbUsage::S;
        case MacKeymap::Key::ANSI_D: return UsbUsage::D;
        case MacKeymap::Key::Delete: return UsbUsage::Delete;
        default: return 0;
        }
    }
    IOHIDUserDeviceRef m_keyboard = nullptr;
    IOHIDUserDeviceRef m_mouse = nullptr;
    dispatch_queue_t m_queue = nullptr;
    dispatch_semaphore_t m_keyboardCancelled = nullptr;
    dispatch_semaphore_t m_mouseCancelled = nullptr;
    double m_lastX = 0, m_lastY = 0;
    bool m_first = true;
};

void post(Sender &sender, const char *what, quint16 code, bool down)
{
    sender.key(code, down);
    say("type", QStringLiteral("posted %1 %2 rc=%3 secure-input=%4").arg(QLatin1String(what), down ? QStringLiteral("down") : QStringLiteral("up"), sender.lastResult()).arg(IsSecureEventInputEnabled() ? 1 : 0));
    QThread::msleep(80);
}

void postMove(Sender &sender, const char *what, double x, double y)
{
    sender.move(x, y);
    say("type", QStringLiteral("posted %1 rc=%2 secure-input=%3").arg(QLatin1String(what), sender.lastResult()).arg(IsSecureEventInputEnabled() ? 1 : 0));
    QThread::msleep(80);
}

CGPoint pointerLocation()
{
    CGEventRef here = CGEventCreate(nullptr);
    const CGPoint location = here ? CGEventGetLocation(here) : CGPointMake(0, 0);
    if (here) CFRelease(here);
    return location;
}

/** The child: the old runType, with the event path chosen by \a variant (g_variant is already set). */
int runTypeChild(const QString &variant)
{
    // The caller already checked the guard; checked again here so this function cannot be reached without it.
    if (!postingAllowed("type-start")) {
        say("type", QStringLiteral("refused: a user is signed in"));
        return 3;
    }
    if (CFDictionaryRef session = CGSessionCopyCurrentDictionary()) {
        say("type", QStringLiteral("session OnConsole=%1 LoginDone=%2").arg(sessionValue(session, kCGSessionOnConsoleKey), sessionValue(session, kCGSessionLoginDoneKey)));
        CFRelease(session);
    } else {
        say("type", QStringLiteral("session=null"));
    }
    say("type", QStringLiteral("secure-input-before=%1").arg(IsSecureEventInputEnabled() ? 1 : 0));
    const Shot first = captureOnce(QStringLiteral("before"));
    // The captures took seconds: ask again right before the first post.
    if (!postingAllowed("before-letters")) {
        say("type", QStringLiteral("aborted: a user signed in"));
        return 3;
    }
    std::unique_ptr<Sender> sender;
    if (variant == QLatin1String("null")) sender = std::make_unique<DirectSender>(DirectSender::Mode::Null);
    else if (variant == QLatin1String("combined")) sender = std::make_unique<DirectSender>(DirectSender::Mode::Combined);
    else if (variant == QLatin1String("pid")) sender = std::make_unique<DirectSender>(DirectSender::Mode::Pid);
    else if (variant == QLatin1String("iohid")) sender = std::make_unique<IohidSender>();
    else if (variant == QLatin1String("vhid")) sender = std::make_unique<VhidSender>();
    else {
        say("type", QStringLiteral("refused: unknown variant %1").arg(variant));
        return 2;
    }
    QString reason;
    if (!sender->ready(&reason)) {
        say("type", QStringLiteral("result=unavailable reason=%1").arg(reason));
        return 4;
    }
    // ready() can take seconds (a device appears): the console may have changed.
    if (!postingAllowed("after-ready")) {
        say("type", QStringLiteral("aborted: a user signed in"));
        return 3;
    }
    if (sender->postsPointer()) {
        say("type", QStringLiteral("stage=pointer-query"));
        const CGPoint start = pointerLocation();
        say("type", QStringLiteral("stage=pointer-queried at=%1,%2").arg(start.x).arg(start.y));
        sender->setPointerOrigin(start.x, start.y);
        postMove(*sender, "pointer +5,+5", start.x + 5, start.y + 5);
        const CGPoint after = pointerLocation();
        say("type", QStringLiteral("pointer-after-step at=%1,%2 moved=%3").arg(after.x).arg(after.y).arg(after.x != start.x || after.y != start.y ? 1 : 0));
        postMove(*sender, "pointer back", start.x, start.y);
    } else {
        say("type", QStringLiteral("pointer-step skipped (no pointer device for this variant)"));
    }
    // The only letters ever typed. Never Return or Enter.
    const struct {
        quint16 code;
        const char *letter;
    } letters[] = {
        {MacKeymap::Key::ANSI_F, "f"}, // kVK_ANSI_F
        {MacKeymap::Key::ANSI_S, "s"}, // kVK_ANSI_S
        {MacKeymap::Key::ANSI_D, "d"}, // kVK_ANSI_D
    };
    for (const auto &letter : letters) {
        post(*sender, letter.letter, letter.code, true);
        post(*sender, letter.letter, letter.code, false);
    }
    QThread::msleep(300);
    const Shot typed = captureOnce(QStringLiteral("typed"));
    logDifference(QStringLiteral("before-vs-typed"), first, typed);
    if (!postingAllowed("before-deletes")) {
        say("type", QStringLiteral("aborted: a user signed in"));
        return 3;
    }
    for (int i = 0; i < 3; ++i) {
        post(*sender, "Delete", MacKeymap::Key::Delete, true); // kVK_Delete
        post(*sender, "Delete", MacKeymap::Key::Delete, false);
    }
    QThread::msleep(300);
    const Shot cleared = captureOnce(QStringLiteral("deleted"));
    logDifference(QStringLiteral("typed-vs-deleted"), typed, cleared);
    logDifference(QStringLiteral("before-vs-deleted"), first, cleared);
    say("type", QStringLiteral("secure-input-after=%1").arg(IsSecureEventInputEnabled() ? 1 : 0));
    return 0;
}

// ---- encode ------------------------------------------------------------------------------------------------------------

/** One hardware session of \a codec at 1920x1080, fed 30 frames of the test pattern (a login window is static, so real captured
 *  frames would not exercise the encoder; VtEncoder demands hardware, so a session that opens is a hardware session). */
bool encodeWith(VideoCodec codec, const char *label)
{
    VtEncoder encoder;
    int outputs = 0;
    qint64 bytes = 0;
    QString error;
    if (!encoder.open({QSize(1920, 1080), 30, 80, codec}, [&](const QByteArray &annexB, bool) { ++outputs; bytes += annexB.size(); }, &error)) {
        say("encode", QStringLiteral("codec=%1 opened=0 hardware=unknown error=%2").arg(QLatin1String(label), error));
        return false;
    }
    say("encode", QStringLiteral("codec=%1 opened=1 hardware=unknown (VtEncoder requires hardware; the session is private)").arg(QLatin1String(label)));
    TestPatternSource source(QSize(1920, 1080));
    int sent = 0;
    bool finished = false;
    QEventLoop loop;
    QElapsedTimer timer;
    timer.start();
    source.start(30,
                 [&](CVPixelBufferRef image, const FrameSource::Geometry &) {
                     if (finished) return;
                     if (!encoder.encode(image, qint64(sent) * 33333)) say("encode", QStringLiteral("codec=%1 encode-refused frame=%2").arg(QLatin1String(label)).arg(sent));
                     if (++sent >= 30) {
                         finished = true;
                         loop.quit();
                     }
                 },
                 [&](const FrameSource::Failure &failure) { say("encode", QStringLiteral("source-failure %1").arg(failure.reason)); });
    QTimer::singleShot(15000, &loop, &QEventLoop::quit);
    loop.exec();
    source.stop();
    encoder.flush();
    const double seconds = std::max(0.001, double(timer.elapsed()) / 1000.0);
    say("encode", QStringLiteral("codec=%1 frames-in=%2 outputs=%3 bytes=%4 fps=%5 frames=test-pattern").arg(QLatin1String(label)).arg(sent).arg(outputs).arg(bytes).arg(double(sent) / seconds, 0, 'f', 1));
    encoder.close();
    return sent >= 30 && outputs > 0;
}

int runEncode()
{
    const bool h264 = encodeWith(VideoCodec::Avc420, "h264");
    const bool hevc = encodeWith(VideoCodec::Hevc, "hevc");
    return h264 && hevc ? 0 : 1;
}

// ---- pam ---------------------------------------------------------------------------------------------------------------

/** Reads one line from stdin with echo off. Straight read(2) into the buffer the caller wipes: no stdio copy of the password. */
QByteArray readSecretLine()
{
    termios saved{};
    const bool terminal = ::isatty(0) && ::tcgetattr(0, &saved) == 0;
    if (terminal) {
        termios quiet = saved;
        quiet.c_lflag &= ~tcflag_t(ECHO);
        ::tcsetattr(0, TCSAFLUSH, &quiet);
    }
    QByteArray secret;
    char ch = 0;
    while (::read(0, &ch, 1) == 1 && ch != '\n') secret.append(ch);
    if (terminal) ::tcsetattr(0, TCSAFLUSH, &saved);
    ch = 0;
    return secret;
}

int runPam(const QStringList &rest)
{
    if (::geteuid() != 0) {
        say("pam", QStringLiteral("refused: root only"));
        return 3;
    }
    if (rest.isEmpty()) {
        say("pam", QStringLiteral("usage: --lw-probe pam <account>   (password on stdin)"));
        return 2;
    }
    struct Handle {
        pam_handle_t *handle = nullptr;
        pam_conv conversation{};
        PamConversationData data;
    } info;
    info.data.user = rest.at(0).toLatin1();
    info.data.password = readSecretLine();
    info.conversation.conv = &pamConversation;
    info.conversation.appdata_ptr = &info.data;
    int status = pam_start("login", info.data.user.constData(), &info.conversation, &info.handle);
    if (status == PAM_SUCCESS) status = pam_authenticate(info.handle, 0);
    scrubBytes(info.data.password); // the password is gone before anything is logged
    if (info.handle) pam_end(info.handle, status);
    const bool denied = status == PAM_AUTH_ERR || status == PAM_USER_UNKNOWN || status == PAM_MAXTRIES || status == PAM_PERM_DENIED;
    say("pam", QStringLiteral("result=%1 code=%2").arg(status == PAM_SUCCESS ? QStringLiteral("ok") : denied ? QStringLiteral("denied") : QStringLiteral("error")).arg(status));
    return status == PAM_SUCCESS ? 0 : 1;
}
}

int runLoginWindowProbe(const QByteArray &name, const QStringList &rest)
{
    const rlimit noCore{0, 0}; // a crash in pam or capture must not write a core
    ::setrlimit(RLIMIT_CORE, &noCore);
    if (!qEnvironmentVariableIsSet("QT_ENABLE_REGEXP_JIT"))
        qputenv("QT_ENABLE_REGEXP_JIT", "0"); // the hardened runtime forbids the PCRE2 JIT (SIGTRAP at the login window)
    // "type-child" is spawned only by the "type" parent; the install script does not accept it.
    static const QByteArrayList names = {"env", "displays", "capture", "sleepwake", "type", "type-child", "encode", "pam"};
    if (!names.contains(name)) {
        say("usage", QStringLiteral("--lw-probe env|displays|capture|sleepwake|type|encode|pam [seconds | account]"));
        return 2;
    }
    // First thing a posting probe does: nothing exists yet (no application, no capture, no event source) when it refuses.
    // The guard uses SCDynamicStore and stat() only: no CoreGraphics, Carbon or Qt GUI call.
    if (name == "type" || name == "type-child") {
        if (!postingAllowed("dispatch")) {
            say("type", QStringLiteral("refused: a user is signed in"));
            return 3;
        }
    }
    if (name == "type") return runTypeParent(rest); // no application, no window-server call before its delay ends
    if (name == "type-child") {
        if (!isLoginWindowTypeVariant(rest.value(0))) {
            say("type", QStringLiteral("usage: --lw-probe type-child null|combined|pid|iohid|vhid"));
            return 2;
        }
        g_variant = rest.value(0);
    }
    if (name == "capture") {
        const int delay = startDelaySeconds(rest);
        say("capture", QStringLiteral("waiting %1 s before any window-server call").arg(delay));
        if (delay > 0) ::sleep(uint(delay));
    }
    static int argc = 1;
    static char program[] = "farside-worker";
    static char *argv[] = {program, nullptr};
    QCoreApplication application(argc, argv);
    if (name == "env") return runEnv(rest);
    if (name == "displays") return runDisplays(rest);
    if (name == "capture") return runCapture();
    if (name == "sleepwake") return runSleepWake(rest);
    if (name == "type-child") return runTypeChild(g_variant);
    if (name == "encode") return runEncode();
    return runPam(rest);
}
}
