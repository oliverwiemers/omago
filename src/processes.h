#pragma once

#include <QList>
#include <QString>

// The user's own processes, read from /proc: what Quit a Process lists.
// A process is named by its pid and when it started, so a pid that was
// handed on to another process in the meantime is never signalled.
namespace Processes {

struct Process {
    qint64 pid = 0;
    QString name;       // the program, from its first argument where /proc's name is cut short
    QString command;    // the whole command line, its arguments joined by spaces
    qint64 memory = 0;  // resident, in bytes
    qint64 started = 0; // clock ticks after boot, /proc/<pid>/stat's 22nd field
};

// Every process of `uid` under `root` (/proc, or a test's folder), most
// memory first. Kernel threads, zombies and `except` are left out.
QList<Process> read(const QString &root, uint uid, qint64 except);
// The start of the process at `pid`, or 0 when there is none.
qint64 started(const QString &root, qint64 pid);

// What a process's id in the list holds: process:<pid>:<started>.
inline const QString Prefix = QStringLiteral("process:");
QString id(const Process &process);
// False when `id` isn't one.
bool parseId(const QString &id, qint64 *pid, qint64 *started);

} // namespace Processes
