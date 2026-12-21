#pragma once

#include <QByteArray>
#include <QObject>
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
};

class SystemPlatform : public QObject, public Platform {
    Q_OBJECT

public:
    explicit SystemPlatform(QObject *parent = nullptr) : QObject(parent) {}

    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override;
    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override;
    void later(int milliseconds, std::function<void()> then) override;
};
