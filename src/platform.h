#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

// The way out of the process: everything Bonito does to the desktop is another
// program started here (uwsm-app, wl-copy, hyprctl, xdg-open), so the tests
// swap this for one that only writes down what would have run.
class Platform {
public:
    using Done = std::function<void(int exitCode, const QByteArray &output, const QByteArray &errors)>;

    virtual ~Platform() = default;

    // Starts a program and lets it go. False when it could not be started.
    virtual bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) = 0;
    // Runs a program to its end, with `input` on its standard input, and hands
    // back what it printed. An exit code of -1 means it never started.
    virtual void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) = 0;
    // Calls `then` after a pause, for what has to wait until the launcher is
    // off the screen.
    virtual void later(int milliseconds, std::function<void()> then) = 0;
};

class SystemPlatform : public QObject, public Platform {
    Q_OBJECT

public:
    explicit SystemPlatform(QObject *parent = nullptr) : QObject(parent) {}

    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override;
    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override;
    void later(int milliseconds, std::function<void()> then) override;
};

// What the actions ask of the desktop, each in the way Omarchy itself does it.
namespace Desktop {

// An app by its desktop id, in its own systemd scope, with files to open.
bool launch(Platform &platform, const QString &desktopId, const QStringList &files = {});
// A file, folder or URL with whatever opens it by default.
bool open(Platform &platform, const QString &target);
// A line of shell, as Omarchy's menu entries are.
bool shell(Platform &platform, const QString &command);
// Text onto the clipboard. It goes to wl-copy on standard input, never on a
// command line, so it doesn't show in the process list.
void copy(Platform &platform, const QString &text, const QString &mime = QString());
// Onto the clipboard and then into the window the launcher was opened over.
void paste(Platform &platform, const QString &text);
void focusWindow(Platform &platform, const QString &address);
void closeWindow(Platform &platform, const QString &address);
void notify(Platform &platform, const QString &title, const QString &body);

} // namespace Desktop
