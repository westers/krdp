// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "ScreenCaptureKitStream.h"

#include <QDebug>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QSet>
#include <QString>

#include <memory>
#include <type_traits>
#include <utility>

#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "CaptureErrorClass.h"
#include "OwnerGate.h"

/** Receives ScreenCaptureKit's samples on its own queue and forwards plain values to blocks. */
@interface FarsideStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate>
@property(nonatomic, copy) void (^onSample)(CMSampleBufferRef sample, SCFrameStatus status);
@property(nonatomic, copy) void (^onStop)(NSError *error);
@end

@implementation FarsideStreamOutput
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer ofType:(SCStreamOutputType)type
{
    if (type != SCStreamOutputTypeScreen || !self.onSample) return;
    SCFrameStatus status = SCFrameStatusIdle;
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, false);
    if (attachments && CFArrayGetCount(attachments) > 0) {
        NSDictionary *info = (__bridge NSDictionary *)CFArrayGetValueAtIndex(attachments, 0);
        NSNumber *number = info[SCStreamFrameInfoStatus];
        if (number) status = (SCFrameStatus)number.integerValue;
    }
    self.onSample(sampleBuffer, status);
}
- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error
{
    if (self.onStop) self.onStop(error);
}
@end

namespace KRdp
{
namespace
{
bool isPermissionError(NSError *error)
{
    // Only SCStream's own "user declined" error is permission-denied (it stops the supervisor for good). The preflight is read
    // for the log only: it can disagree with ScreenCaptureKit under a LaunchAgent (see CaptureErrorClass.h).
    const bool preflight = CGPreflightScreenCaptureAccess();
    const QString domain = QString::fromNSString(error.domain);
    const CaptureErrorClass result = classifyCaptureError(domain, error.code, preflight);
    static QMutex seenMutex;
    static QSet<QString> seen;
    const QString key = QStringLiteral("%1/%2/%3/%4").arg(domain).arg(qlonglong(error.code)).arg(preflight).arg(QLatin1String(result.branch));
    bool first = false;
    {
        QMutexLocker lock(&seenMutex);
        first = !seen.contains(key);
        seen.insert(key);
    }
    if (first) {
        qInfo().noquote() << "Capture error classified:" << (result.kind == CaptureErrorClass::Kind::PermissionDenied ? "permission-denied" : "transient")
                          << "branch" << result.branch << "domain" << domain << "code" << qlonglong(error.code) << "preflight" << preflight;
    }
    return result.kind == CaptureErrorClass::Kind::PermissionDenied;
}

QString describe(NSError *error)
{
    return QStringLiteral("%1 (%2 %3)").arg(QString::fromNSString(error.localizedDescription), QString::fromNSString(error.domain)).arg(qlonglong(error.code));
}

/** The newest picture from the capture queue, handed to the main thread (older ones are dropped, never queued up). */
struct Mailbox {
    QMutex mutex;
    CVPixelBufferRef image = nullptr;
    bool scheduled = false;
    ~Mailbox()
    {
        if (image) CVPixelBufferRelease(image);
    }
};

/** A retained pixel buffer that releases itself wherever its last copy dies (a posted lambda that never runs still lets go). */
using Picture = std::shared_ptr<std::remove_pointer_t<CVPixelBufferRef>>;
Picture retained(CVPixelBufferRef image)
{
    if (!image) return {};
    CVPixelBufferRetain(image);
    return Picture(image, [](CVPixelBufferRef buffer) { CVPixelBufferRelease(buffer); });
}

/**
 * Lifetime rule: the blocks below run on ScreenCaptureKit's threads, possibly after this object is gone, so a block never
 * dereferences `this`. A block holds only the OwnerGate, the shared `alive` flag, the mailbox and copies of plain values, all of
 * which outlive the stream, and reaches the stream only through gate->post(), which refuses once stop() detached the gate.
 * `this` is copied into the posted lambda but used only when that lambda runs on the main thread, and Qt drops a lambda that
 * was posted to an object destroyed before it ran.
 *
 * Teardown order (stop(), also from the destructor): 1. detach the gate, so no block can reach the object any more; 2. stop the
 * ScreenCaptureKit stream; 3. keep the stream, the delegate and the queue alive until the stop completed and the serial queue
 * ran every block it had already accepted; only then do they go (ARC).
 */
class SckStream final : public QObject, public ScreenStream
{
public:
    explicit SckStream(bool showsCursor)
        : m_gate(std::make_shared<OwnerGate>(this))
        , m_showsCursor(showsCursor)
    {
    }
    ~SckStream() override { stop(); }

    void start(int frameRate, Events events) override
    {
        m_events = std::move(events);
        m_alive = std::make_shared<bool>(true);
        const auto alive = m_alive;
        const auto gate = m_gate;
        [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent *content, NSError *error) {
            gate->post([this, alive, frameRate, content, error] {
                if (!*alive) return;
                if (!content || content.displays.count == 0) {
                    const bool denied = error && isPermissionError(error);
                    fail(error ? describe(error) : QStringLiteral("no display is available (is it asleep?)"), denied);
                    return;
                }
                open(content, frameRate);
            });
        }];
    }

    void stop() override
    {
        m_gate->detach(); // 1
        if (m_alive) *m_alive = false;
        if (m_stream) {
            SCStream *stream = m_stream;
            FarsideStreamOutput *output = m_output;
            dispatch_queue_t queue = m_queue;
            [stream stopCaptureWithCompletionHandler:^(NSError *) { // 2
                // 3: this block runs after every block the serial queue had accepted; only then are the three released.
                dispatch_async(queue, ^{
                    (void)stream;
                    (void)output;
                });
            }];
        }
        m_stream = nil;
        m_output = nil;
        m_queue = nil;
    }

    void setShowsCursor(bool shows) override
    {
        m_showsCursor = shows;
        if (!m_configuration) return; // not open yet: open() reads the flag
        m_configuration.showsCursor = shows ? YES : NO;
        if (!m_stream) return;
        const auto alive = m_alive;
        const auto gate = m_gate;
        [m_stream updateConfiguration:m_configuration completionHandler:^(NSError *error) {
            if (!error) return;
            // The stream may now disagree with what the client was told: end it, and the supervisor opens a new one with the current mode.
            gate->post([this, alive, reason = describe(error)] {
                if (!*alive) return;
                qWarning().noquote() << "Screen capture: the cursor setting could not be changed, restarting the stream:" << reason;
                fail(QStringLiteral("the cursor setting could not be changed"), false);
            });
        }];
    }

    void snapshot(Snapshot done) override
    {
        if (!m_alive || !*m_alive || !m_filter || !m_configuration) {
            done(nullptr, {});
            return;
        }
        const auto alive = m_alive;
        const auto gate = m_gate;
        const FrameSource::Geometry geometry = m_geometry;
        [SCScreenshotManager captureSampleBufferWithFilter:m_filter configuration:m_configuration completionHandler:^(CMSampleBufferRef sample, NSError *error) {
            const Picture image = retained(sample ? CMSampleBufferGetImageBuffer(sample) : nullptr);
            gate->post([alive, image, geometry, done, error] {
                if (!*alive) return;
                if (!image && error) qInfo().noquote() << "Screen snapshot failed:" << describe(error);
                done(image.get(), geometry);
            });
        }];
    }

private:
    void fail(const QString &reason, bool permissionDenied)
    {
        if (m_events.stopped) m_events.stopped(reason, permissionDenied);
    }

    void open(SCShareableContent *content, int frameRate)
    {
        const CGDirectDisplayID displayId = CGMainDisplayID();
        SCDisplay *display = content.displays.firstObject;
        for (SCDisplay *candidate in content.displays) {
            if (candidate.displayID == displayId) display = candidate;
        }
        CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display.displayID);
        const QSize pixels = mode ? QSize(int(CGDisplayModeGetPixelWidth(mode)), int(CGDisplayModeGetPixelHeight(mode))) : QSize(int(display.width), int(display.height));
        if (mode) CGDisplayModeRelease(mode);
        const CGRect bounds = CGDisplayBounds(display.displayID);
        m_geometry = makeGeometry(QRect(int(bounds.origin.x), int(bounds.origin.y), int(bounds.size.width), int(bounds.size.height)), pixels, display.displayID);

        SCStreamConfiguration *configuration = [SCStreamConfiguration new];
        configuration.width = size_t(m_geometry.pixels.width());
        configuration.height = size_t(m_geometry.pixels.height());
        configuration.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        configuration.minimumFrameInterval = CMTimeMake(1, qBound(1, frameRate, 60));
        configuration.queueDepth = 5;
        // Today's default: the Mac's pointer is part of the picture (plan 2b decision). NO only when the worker's cursor reader works
        // and the client draws the pointer (MacWorker, MacCursorFeed).
        configuration.showsCursor = m_showsCursor ? YES : NO;
        m_configuration = configuration;
        m_filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];

        auto mailbox = std::make_shared<Mailbox>();
        const auto alive = m_alive;
        const auto gate = m_gate;
        const FrameSource::Geometry geometry = m_geometry;
        FarsideStreamOutput *output = [FarsideStreamOutput new];
        output.onSample = ^(CMSampleBufferRef sample, SCFrameStatus status) {
            // Any sample, a picture or "nothing changed", shows that the stream is alive.
            CVPixelBufferRef image = status == SCFrameStatusComplete ? CMSampleBufferGetImageBuffer(sample) : nullptr;
            bool schedule = false;
            {
                QMutexLocker lock(&mailbox->mutex);
                if (image) {
                    CVPixelBufferRetain(image);
                    if (mailbox->image) CVPixelBufferRelease(mailbox->image);
                    mailbox->image = image;
                }
                schedule = !std::exchange(mailbox->scheduled, true);
            }
            if (!schedule) return;
            gate->post([this, alive, mailbox, geometry] {
                CVPixelBufferRef newest = nullptr;
                {
                    QMutexLocker lock(&mailbox->mutex);
                    mailbox->scheduled = false;
                    newest = std::exchange(mailbox->image, nullptr);
                }
                if (*alive) {
                    if (m_events.alive) m_events.alive();
                    if (newest && m_events.frame) m_events.frame(newest, geometry);
                }
                if (newest) CVPixelBufferRelease(newest);
            });
        };
        output.onStop = ^(NSError *error) {
            gate->post([this, alive, reason = describe(error), denied = isPermissionError(error)] {
                if (*alive) fail(reason, denied);
            });
        };
        m_output = output;

        SCStream *stream = [[SCStream alloc] initWithFilter:m_filter configuration:m_configuration delegate:output];
        NSError *error = nil;
        m_queue = dispatch_queue_create("io.github.westers.farside.capture", DISPATCH_QUEUE_SERIAL);
        if (![stream addStreamOutput:output type:SCStreamOutputTypeScreen sampleHandlerQueue:m_queue error:&error]) {
            fail(describe(error), isPermissionError(error));
            return;
        }
        m_stream = stream;
        [stream startCaptureWithCompletionHandler:^(NSError *startError) {
            if (!startError) return;
            gate->post([this, alive, reason = describe(startError), denied = isPermissionError(startError)] {
                if (*alive) fail(reason, denied);
            });
        }];
    }

    Events m_events;
    std::shared_ptr<bool> m_alive;
    std::shared_ptr<OwnerGate> m_gate;
    FrameSource::Geometry m_geometry;
    SCStream *m_stream = nil;
    FarsideStreamOutput *m_output = nil;
    dispatch_queue_t m_queue = nil;
    SCContentFilter *m_filter = nil;
    SCStreamConfiguration *m_configuration = nil;
    bool m_showsCursor = true;
};
}

std::unique_ptr<ScreenStream> makeScreenCaptureKitStream(bool showsCursor)
{
    return std::make_unique<SckStream>(showsCursor);
}
}
