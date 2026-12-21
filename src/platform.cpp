// From the Tuna-style Omago's platform.cpp.
#include "platform.h"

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
