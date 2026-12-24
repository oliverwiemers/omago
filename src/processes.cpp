#include "processes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace Processes {

namespace {

QByteArray contents(const QString &path, qint64 limit = 64 * 1024) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.read(limit);
}

// The fields after the name in /proc/<pid>/stat: the name is in brackets
// and may hold spaces and brackets itself, so it ends at the last ')'.
QList<QByteArray> statFields(const QByteArray &stat) {
    const qsizetype close = stat.lastIndexOf(')');
    if (close < 0)
        return {};
    return stat.mid(close + 1).trimmed().split(' ');
}

} // namespace

qint64 started(const QString &root, qint64 pid) {
    // State is the 3rd field, the start the 22nd: the 1st and 19th after the name.
    const QList<QByteArray> fields = statFields(contents(root + "/" + QString::number(pid) + "/stat"));
    return fields.size() > 19 ? fields[19].toLongLong() : 0;
}

QList<Process> read(const QString &root, uint uid, qint64 except) {
    QList<Process> processes;
    const QStringList entries = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        bool number = false;
        const qint64 pid = entry.toLongLong(&number);
        if (!number || pid == except)
            continue;
        const QString folder = root + "/" + entry;
        QString name;
        bool own = false;
        bool zombie = false;
        qint64 memory = 0;
        const QList<QByteArray> lines = contents(folder + "/status").split('\n');
        for (const QByteArray &line : lines) {
            const qsizetype colon = line.indexOf(':');
            if (colon < 0)
                continue;
            const QByteArray key = line.left(colon);
            const QByteArray value = line.mid(colon + 1).trimmed();
            if (key == "Name")
                name = QString::fromUtf8(value);
            else if (key == "State")
                zombie = value.startsWith('Z') || value.startsWith('X');
            else if (key == "Uid")
                own = value.split('\t').value(0).trimmed().toUInt() == uid;
            else if (key == "VmRSS")
                memory = value.split(' ').value(0).toLongLong() * 1024;
        }
        if (!own || zombie || name.isEmpty())
            continue;
        // Kernel threads have no command line.
        QList<QByteArray> arguments = contents(folder + "/cmdline").split('\0');
        while (!arguments.isEmpty() && arguments.constLast().isEmpty())
            arguments.removeLast();
        if (arguments.isEmpty())
            continue;
        QStringList words;
        for (const QByteArray &argument : std::as_const(arguments))
            words << QString::fromUtf8(argument);
        // /proc keeps 15 characters of the name: the program's file has it whole.
        const QString program = QFileInfo(words.constFirst()).fileName();
        if (name.size() >= 15 && program.startsWith(name))
            name = program;
        const qint64 start = started(root, pid);
        processes << Process{pid, name, words.join(' '), memory, start};
    }
    std::stable_sort(processes.begin(), processes.end(), [](const Process &a, const Process &b) {
        return a.memory != b.memory ? a.memory > b.memory : a.pid < b.pid;
    });
    return processes;
}

QString id(const Process &process) {
    return Prefix + QString::number(process.pid) + ":" + QString::number(process.started);
}

bool parseId(const QString &id, qint64 *pid, qint64 *started) {
    if (!id.startsWith(Prefix))
        return false;
    const QStringList parts = id.mid(Prefix.size()).split(':');
    bool a = false, b = false;
    const qint64 p = parts.value(0).toLongLong(&a);
    const qint64 s = parts.value(1).toLongLong(&b);
    if (parts.size() != 2 || !a || !b || p <= 0)
        return false;
    *pid = p;
    *started = s;
    return true;
}

} // namespace Processes
