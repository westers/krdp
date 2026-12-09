// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// farside-worker: started by launchd in the console user's session, connects to the broker and retries until
// one is there that expects it.
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <memory>

#include <sys/resource.h>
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
    // The worker's memory holds the screen: no core files.
    ::signal(SIGPIPE, SIG_IGN); // a vanished broker is a write error, not a signal death
    const rlimit noCore{0, 0};
    if (::setrlimit(RLIMIT_CORE, &noCore) != 0) qWarning("cannot disable core files: %s", std::strerror(errno));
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
