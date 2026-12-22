#pragma once

#include <QFileSystemWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include "scripts.h"

// The script commands in ~/.config/omago/scripts, followed live: a script
// added, removed, edited or made executable shows at once. Only the folder
// itself is read, not its subfolders, so helpers can live in one.
class ScriptSource : public QObject {
    Q_OBJECT

public:
    explicit ScriptSource(const QString &directory, QObject *parent = nullptr);

    QString directory() const { return m_directory; }
    const QList<Scripts::Command> &commands() const { return m_commands; }
    // The script at `path`, or null.
    const Scripts::Command *command(const QString &path) const;
    // Scripts left out, each with why.
    QStringList problems() const { return m_problems; }
    void rescan();

    // Changes come in bursts (an editor writes, renames, sets the mode).
    static constexpr int settleMs = 100;

signals:
    void changed();

private:
    void watch();

    QString m_directory;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
    QList<Scripts::Command> m_commands;
    QStringList m_problems;
};
