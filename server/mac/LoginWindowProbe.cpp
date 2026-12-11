// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
// Compiled as Objective-C++ (see CMakeLists.txt) only for the SCShareableContent display count. Logs state and timings,
// never a password and never key text other than the three letters it types.
#include "LoginWindowProbe.h"

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h> // TISCopyCurrentKeyboardLayoutInputSource, IsSecureEventInputEnabled
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include <security/pam_appl.h>
#include <sys/resource.h>
#include <sys/stat.h>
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
#include <memory>

#include "CGEventPoster.h"
#include "LoginWindowProbeGuard.h"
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
constexpr int MaxCaptureFiles = 5;

/** One line: "ISO-time name key=value ...", flushed at once (launchd sends stdout to the log file). */
void say(const char *name, const QString &keyValues)
{
    const QByteArray line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toUtf8() + ' ' + name + ' ' + keyValues.toUtf8() + '\n';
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

Shot convertAndSave(CVPixelBufferRef image, bool save)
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
        const QString path = directory.filePath(QStringLiteral("capture-%1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMddTHHmmss.zzz"))));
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
            shot = convertAndSave(image, true);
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

void post(EventPoster &poster, const PlannedEvent &event, const char *what)
{
    poster.post(event); // the poster returns nothing: macOS discards the event silently without Accessibility
    say("type", QStringLiteral("posted %1 secure-input=%2").arg(QLatin1String(what)).arg(IsSecureEventInputEnabled() ? 1 : 0));
}

PlannedEvent keyEvent(quint16 code, bool down)
{
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Key;
    event.keyCode = code;
    event.down = down;
    event.pauseAfterMs = 80;
    return event;
}

int runType()
{
    // The caller already checked the guard; checked again here so this function cannot be reached without it.
    if (!postingAllowed("type-start")) {
        say("type", QStringLiteral("refused: a user is signed in"));
        return 3;
    }
    say("type", QStringLiteral("secure-input-before=%1").arg(IsSecureEventInputEnabled() ? 1 : 0));
    const Shot first = captureOnce(QStringLiteral("before"));
    // The captures took seconds: ask again right before the first post.
    if (!postingAllowed("before-letters")) {
        say("type", QStringLiteral("aborted: a user signed in"));
        return 3;
    }
    const std::unique_ptr<EventPoster> poster = makeCGEventPoster();
    CGEventRef here = CGEventCreate(nullptr);
    const CGPoint start = CGEventGetLocation(here);
    CFRelease(here);
    PlannedEvent move;
    move.kind = PlannedEvent::Kind::MouseMove;
    move.point = QPointF(start.x + 5, start.y + 5);
    move.delta = QPointF(5, 5);
    move.pauseAfterMs = 80;
    post(*poster, move, "pointer +5,+5");
    move.point = QPointF(start.x, start.y);
    move.delta = QPointF(-5, -5);
    post(*poster, move, "pointer back");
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
        post(*poster, keyEvent(letter.code, true), letter.letter);
        post(*poster, keyEvent(letter.code, false), letter.letter);
    }
    QThread::msleep(300);
    const Shot typed = captureOnce(QStringLiteral("after-fsd"));
    logDifference(QStringLiteral("before-vs-after-fsd"), first, typed);
    if (!postingAllowed("before-deletes")) {
        say("type", QStringLiteral("aborted: a user signed in"));
        return 3;
    }
    for (int i = 0; i < 3; ++i) {
        post(*poster, keyEvent(MacKeymap::Key::Delete, true), "Delete"); // kVK_Delete
        post(*poster, keyEvent(MacKeymap::Key::Delete, false), "Delete");
    }
    QThread::msleep(300);
    const Shot cleared = captureOnce(QStringLiteral("after-delete"));
    logDifference(QStringLiteral("after-fsd-vs-after-delete"), typed, cleared);
    logDifference(QStringLiteral("before-vs-after-delete"), first, cleared);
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
    static const QByteArrayList names = {"env", "displays", "capture", "sleepwake", "type", "encode", "pam"};
    if (!names.contains(name)) {
        say("usage", QStringLiteral("--lw-probe env|displays|capture|sleepwake|type|encode|pam [seconds | account]"));
        return 2;
    }
    // First thing a posting probe does: nothing exists yet (no application, no capture, no event source) when it refuses.
    if (name == "type") {
        if (!postingAllowed("dispatch")) {
            say("type", QStringLiteral("refused: a user is signed in"));
            return 3;
        }
    }
    static int argc = 1;
    static char program[] = "farside-worker";
    static char *argv[] = {program, nullptr};
    QCoreApplication application(argc, argv);
    if (name == "env") return runEnv(rest);
    if (name == "displays") return runDisplays(rest);
    if (name == "capture") return runCapture();
    if (name == "sleepwake") return runSleepWake(rest);
    if (name == "type") return runType();
    if (name == "encode") return runEncode();
    return runPam(rest);
}
}
