#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>

#include "clipboardhistory.h"

// Watches the clipboard for Clipboard History: `wl-paste --watch` runs
// Omago's capture script (clipboard-capture.sh) on every new selection, and
// each line it prints is a copy. The watcher dies with the daemon
// (`setpriv --pdeathsig`), and is started again two seconds after it ends
// any other way, since a dead watcher would quietly stop the history.
class ClipboardWatcher : public QObject {
    Q_OBJECT

public:
    // `directory` is where images and long text go. `command` replaces the
    // whole command line, for tests: each line it prints is a copy.
    explicit ClipboardWatcher(const QString &directory, const QStringList &command = {}, QObject *parent = nullptr);
    ~ClipboardWatcher() override;

    void setEnabled(bool enabled);
    bool enabled() const { return m_enabled; }
    bool running() const { return m_process.state() != QProcess::NotRunning; }
    void setRestartDelay(int milliseconds) { m_restart.setInterval(milliseconds); }

    // The command line used: the capture script reaches bash as its
    // argument, a constant with no text of the user's in it.
    QStringList command() const;

signals:
    void captured(const ClipboardHistory::Observation &observation);
    // The watcher couldn't start (wl-paste missing) or keeps ending.
    void failed(const QString &message);

private:
    void start();
    void stop();
    void readLines();

    QString m_directory;
    QStringList m_command;
    bool m_enabled = false;
    bool m_fresh = false;
    QProcess m_process;
    QByteArray m_buffer;
    QTimer m_restart;
    QElapsedTimer m_since;
    // Ends within a second of starting, in a row: five, and it stays off.
    int m_quickEnds = 0;
};
