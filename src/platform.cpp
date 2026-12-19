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

bool Desktop::launch(Platform &platform, const QString &desktopId, const QStringList &files) {
    return platform.start("uwsm-app", QStringList{"--", desktopId + ".desktop"} + files);
}

bool Desktop::open(Platform &platform, const QString &target) { return platform.start("xdg-open", {target}); }

bool Desktop::shell(Platform &platform, const QString &command) { return platform.start("bash", {"-c", command}); }

void Desktop::copy(Platform &platform, const QString &text, const QString &mime) {
    platform.run("wl-copy", mime.isEmpty() ? QStringList() : QStringList{"--type", mime}, text.toUtf8(),
                 [](int, const QByteArray &, const QByteArray &) {});
}

void Desktop::paste(Platform &platform, const QString &text) {
    copy(platform, text);
    // Shift+Insert pastes in terminals and everywhere else, which is how
    // Omarchy's own emoji and clipboard pickers insert. The pause lets the
    // launcher leave the screen and the window under it take the keyboard back.
    platform.later(150, [&platform] { platform.start("wtype", {"-M", "shift", "-k", "Insert", "-m", "shift"}); });
}

void Desktop::focusWindow(Platform &platform, const QString &address) {
    // Hyprland refuses to focus a window while the launcher holds the
    // keyboard, so this waits for it to be gone. A Hyprland configured in Lua
    // takes the first form, an older one the second.
    platform.later(80, [&platform, address] {
        platform.run("hyprctl", {"dispatch", QString("hl.dsp.focus({ window = \"address:%1\" })").arg(address)}, QByteArray(),
                     [&platform, address](int exitCode, const QByteArray &output, const QByteArray &) {
                         if (exitCode != 0 || !output.trimmed().startsWith("ok"))
                             platform.start("hyprctl", {"dispatch", "focuswindow", "address:" + address});
                     });
    });
}

void Desktop::closeWindow(Platform &platform, const QString &address) {
    platform.run("hyprctl", {"dispatch", QString("hl.dsp.window.close({ window = \"address:%1\" })").arg(address)}, QByteArray(),
                 [&platform, address](int exitCode, const QByteArray &output, const QByteArray &) {
                     if (exitCode != 0 || !output.trimmed().startsWith("ok"))
                         platform.start("hyprctl", {"dispatch", "closewindow", "address:" + address});
                 });
}

void Desktop::notify(Platform &platform, const QString &title, const QString &body) {
    platform.start("notify-send", {"--app-name", "Bonito", title, body});
}
