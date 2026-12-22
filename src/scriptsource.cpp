#include "scriptsource.h"

#include <QDir>
#include <QFileInfo>

ScriptSource::ScriptSource(const QString &directory, QObject *parent) : QObject(parent), m_directory(directory) {
    m_settle.setSingleShot(true);
    m_settle.setInterval(settleMs);
    connect(&m_settle, &QTimer::timeout, this, &ScriptSource::rescan);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    rescan();
}

const Scripts::Command *ScriptSource::command(const QString &path) const {
    for (const Scripts::Command &command : m_commands)
        if (command.path == path)
            return &command;
    return nullptr;
}

void ScriptSource::rescan() {
    const Scripts::Scan scan = Scripts::scan(m_directory);
    m_commands = scan.commands;
    for (const QString &problem : scan.problems)
        if (!m_problems.contains(problem))
            qWarning("omago: skipping the script %s", qPrintable(problem));
    m_problems = scan.problems;
    watch();
    emit changed();
}

void ScriptSource::watch() {
    // The folder, or the nearest one above it until it is made; and every
    // file in it, since making one executable changes no folder.
    QStringList wanted;
    QString folder = m_directory;
    while (!folder.isEmpty() && !QFileInfo(folder).isDir() && folder != QDir::rootPath())
        folder = QFileInfo(folder).absolutePath();
    wanted << folder;
    if (folder == m_directory)
        for (const QFileInfo &info : QDir(m_directory).entryInfoList(QDir::Files | QDir::Hidden))
            wanted << info.absoluteFilePath();
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    QStringList gone;
    for (const QString &path : watched)
        if (!wanted.contains(path))
            gone << path;
    if (!gone.isEmpty())
        m_watcher.removePaths(gone);
    QStringList added;
    for (const QString &path : wanted)
        if (!watched.contains(path))
            added << path;
    if (!added.isEmpty())
        m_watcher.addPaths(added);
}
