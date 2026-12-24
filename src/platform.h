#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <functional>

// The way out of the process: everything Omago does to the desktop is another
// program started here (uwsm-app, wl-copy, notify-send, omarchy-*), so the
// tests and the demo swap this for one that only writes down what would have
// run. Hyprland itself is reached through its sockets (hyprland.h).
class Platform {
public:
    using Done = std::function<void(int exitCode, const QByteArray &output, const QByteArray &errors)>;

    virtual ~Platform() = default;

    // Starts a program and lets it go. False when it could not be started.
    virtual bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) = 0;
    // Runs a program to its end, with `input` on its standard input (where
    // any text of the user's goes, never into the arguments), and hands back
    // what it printed. An exit code of -1 means it never started.
    virtual void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) = 0;
    // Calls `then` after a pause, for what has to wait until the launcher is
    // off the screen.
    virtual void later(int milliseconds, std::function<void()> then) = 0;

    // Runs a program whose output is wanted as it comes (a script's full
    // output): `output` gets each piece of its standard output and error,
    // `done` its exit code, -1 when it never started. The number stops it.
    using Output = std::function<void(const QByteArray &data)>;
    using Finished = std::function<void(int exitCode)>;
    virtual int stream(const QString &program, const QStringList &arguments, const QByteArray &input, Output output,
                       Finished done) = 0;
    // Ends a program `stream` started; `done` still comes.
    virtual void stop(int job) = 0;

    // An IPC call to the running Omarchy shell (`osd show <json>`), over
    // the shell's own socket, so what it says (a script's output, say)
    // never shows in another process's arguments. False when there is no
    // such socket, and nothing was sent.
    virtual bool shell(const QStringList &call) = 0;

    // A desktop notification, sent over D-Bus to whoever shows them (the
    // Omarchy shell), so what it says never shows in another process's
    // arguments either. `glyph` is the shell's own hint for its icon. False
    // when it could not be sent.
    virtual bool notify(const QString &title, const QString &body, const QString &glyph) = 0;
};

class SystemPlatform : public QObject, public Platform {
    Q_OBJECT

public:
    explicit SystemPlatform(QObject *parent = nullptr) : QObject(parent) {}

    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override;
    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override;
    void later(int milliseconds, std::function<void()> then) override;
    int stream(const QString &program, const QStringList &arguments, const QByteArray &input, Output output,
               Finished done) override;
    void stop(int job) override;
    bool shell(const QStringList &call) override;
    bool notify(const QString &title, const QString &body, const QString &glyph) override;

    // Where the shell listens: omarchy-shell's own rule, from the shell's
    // folder and the display. Empty without OMARCHY_PATH or a display.
    static QString shellSocket(const QHash<QString, QString> &environment);
    static constexpr int shellTimeoutMs = 2000;

    // A program asked to stop is killed if it hasn't ended after this long.
    static constexpr int stopGraceMs = 2000;

private:
    QHash<int, QPointer<QProcess>> m_jobs;
    int m_nextJob = 1;
};
