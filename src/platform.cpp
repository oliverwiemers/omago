// From the Tuna-style Omago's platform.cpp.
#include "platform.h"

#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFileInfo>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <memory>

bool SystemPlatform::start(const QString &program, const QStringList &arguments, const QString &directory) {
    // startDetached reports success for a program that isn't there when it is
    // given by name, so look for it first and say so.
    if (!program.contains('/') && QStandardPaths::findExecutable(program).isEmpty())
        return false;
    return QProcess::startDetached(program, arguments, directory);
}

void SystemPlatform::run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) {
    auto *process = new QProcess(this);
    // A process reports either that it never started or that it finished; the
    // flag keeps `done` from being called for both.
    auto answered = std::make_shared<bool>(false);
    connect(process, &QProcess::errorOccurred, this, [process, done, answered](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || *answered)
            return;
        *answered = true;
        done(-1, QByteArray(), process->errorString().toUtf8());
        process->deleteLater();
    });
    connect(process, &QProcess::finished, this, [process, done, answered](int exitCode, QProcess::ExitStatus status) {
        if (*answered)
            return;
        *answered = true;
        done(status == QProcess::NormalExit ? exitCode : 1, process->readAllStandardOutput(), process->readAllStandardError());
        process->deleteLater();
    });
    process->start(program, arguments);
    if (!input.isEmpty())
        process->write(input);
    process->closeWriteChannel();
}

void SystemPlatform::later(int milliseconds, std::function<void()> then) { QTimer::singleShot(milliseconds, this, then); }

int SystemPlatform::stream(const QString &program, const QStringList &arguments, const QByteArray &input, Output output,
                           Finished done) {
    const int job = m_nextJob++;
    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    m_jobs.insert(job, process);
    auto answered = std::make_shared<bool>(false);
    auto finish = [this, job, process, done, answered](int code) {
        if (*answered)
            return;
        *answered = true;
        m_jobs.remove(job);
        done(code);
        process->deleteLater();
    };
    connect(process, &QProcess::readyRead, this, [process, output] { output(process->readAll()); });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(-1);
    });
    connect(process, &QProcess::finished, this, [process, output, finish](int exitCode, QProcess::ExitStatus status) {
        const QByteArray rest = process->readAll();
        if (!rest.isEmpty())
            output(rest);
        // Ended by a signal: 128 and its number, as a shell says.
        finish(status == QProcess::NormalExit ? exitCode : 128 + 15);
    });
    process->start(program, arguments);
    if (!input.isEmpty())
        process->write(input);
    process->closeWriteChannel();
    return job;
}

void SystemPlatform::stop(int job) {
    QPointer<QProcess> process = m_jobs.value(job);
    if (!process || process->state() == QProcess::NotRunning)
        return;
    process->terminate();
    QTimer::singleShot(stopGraceMs, this, [process] {
        if (process && process->state() != QProcess::NotRunning)
            process->kill();
    });
}

QString SystemPlatform::shellSocket(const QHash<QString, QString> &environment) {
    const QString omarchy = environment.value("OMARCHY_PATH");
    const QString display = environment.value("WAYLAND_DISPLAY");
    if (omarchy.isEmpty() || display.isEmpty())
        return QString();
    const QString runtime = environment.value("XDG_RUNTIME_DIR");
    if (runtime.isEmpty())
        return QString();
    const QByteArray id = QCryptographicHash::hash((omarchy + "/shell\n" + display).toUtf8(), QCryptographicHash::Md5).toHex();
    return runtime + "/omarchy-shell-" + QString::fromLatin1(id.left(16)) + ".sock";
}

bool SystemPlatform::shell(const QStringList &call) {
    QHash<QString, QString> environment;
    for (const char *name : {"OMARCHY_PATH", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR"})
        environment.insert(QString::fromLatin1(name), qEnvironmentVariable(name));
    const QString path = shellSocket(environment);
    if (path.isEmpty() || !QFileInfo::exists(path))
        return false;
    // Fields part at a unit separator and the request ends at a record
    // separator, so a field may hold neither.
    static const QChar unit(0x1f), record(0x1e);
    for (const QString &field : call)
        if (field.contains(unit) || field.contains(record))
            return false;
    const QByteArray request = (call.join(unit) + record).toUtf8();

    // Sent and let go: the shell answers once the call has run, and the
    // answer only says it did.
    auto *socket = new QLocalSocket(this);
    QObject::connect(socket, &QLocalSocket::connected, socket, [socket, request] { socket->write(request); });
    QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket] {
        if (socket->readAll().contains('\x1e'))
            socket->disconnectFromServer();
    });
    QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    QObject::connect(socket, &QLocalSocket::errorOccurred, socket, [socket](QLocalSocket::LocalSocketError error) {
        if (error != QLocalSocket::PeerClosedError)
            qWarning("omago: the Omarchy shell's socket: %s", qPrintable(socket->errorString()));
        socket->deleteLater();
    });
    QTimer::singleShot(shellTimeoutMs, socket, [socket] {
        socket->abort();
        socket->deleteLater();
    });
    socket->connectToServer(path);
    return true;
}

bool SystemPlatform::notify(const QString &title, const QString &body, const QString &glyph) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"),
                                                       QStringLiteral("/org/freedesktop/Notifications"),
                                                       QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    // Omarchy's own hints, as omarchy-notification-send gives them.
    QVariantMap hints{{QStringLiteral("urgency"), QVariant::fromValue(uchar(1))}};
    if (!glyph.isEmpty())
        hints.insert(QStringLiteral("omarchy-glyph"), glyph);
    call << QStringLiteral("Omago") << uint(0) << QString() << title << body << QStringList() << hints << int(-1);
    // Let go: the answer is only the notification's number.
    return bus.send(call);
}
