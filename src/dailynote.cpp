#include "dailynote.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include "placeholders.h"

QString DailyNote::path(const Settings &settings, const QDate &date, const QString &home) {
    QString folder = settings.folder.trimmed();
    if (folder.isEmpty())
        folder = Settings().folder;
    if (folder == "~")
        folder = home;
    else if (folder.startsWith(QLatin1String("~/")))
        folder = home + folder.mid(1);
    else if (!QDir::isAbsolutePath(folder))
        folder = home + '/' + folder;
    // In the C locale, so a file's name stays the same whatever the language.
    QString name = Placeholders::formatDate(date.startOfDay(), settings.file.trimmed().isEmpty() ? Settings().file : settings.file,
                                            QLocale::c());
    name.replace('/', '-');
    if (!name.endsWith(QLatin1String(".md"), Qt::CaseInsensitive))
        name += QStringLiteral(".md");
    return QDir::cleanPath(folder + '/' + name);
}

std::optional<QString> DailyNote::parse(const QString &query) {
    static const QString keyword = QStringLiteral("note");
    const QString q = query.trimmed();
    if (q.size() <= keyword.size() || !q.startsWith(keyword, Qt::CaseInsensitive) || !q.at(keyword.size()).isSpace())
        return std::nullopt;
    const QString text = q.mid(keyword.size()).trimmed();
    if (text.isEmpty())
        return std::nullopt;
    return text;
}

QString DailyNote::entry(const QString &text, const QTime &time, const QLocale &locale) {
    QStringList lines = text.trimmed().split('\n');
    for (QString &line : lines)
        while (line.endsWith('\r') || line.endsWith(' ') || line.endsWith('\t'))
            line.chop(1);
    QString out = QStringLiteral("- ") + locale.toString(time, QLocale::ShortFormat) + ' ' + lines.takeFirst() + '\n';
    for (const QString &line : std::as_const(lines))
        out += (line.isEmpty() ? QString() : QStringLiteral("  ") + line) + '\n';
    return out;
}

QByteArray DailyNote::append(const QByteArray &existing, const QString &entry, const QString &heading) {
    if (existing.trimmed().isEmpty())
        return (QStringLiteral("# ") + heading + QStringLiteral("\n\n") + entry).toUtf8();
    QByteArray out = existing;
    if (!out.endsWith('\n'))
        out += '\n';
    return out + entry.toUtf8();
}

bool DailyNote::add(const QString &path, const QString &entry, const QString &heading, QString *error) {
    const QFileInfo info(path);
    const QString folder = info.absolutePath();
    if (!QFileInfo::exists(folder)) {
        if (!QDir().mkpath(folder)) {
            *error = QStringLiteral("%1 can't be made").arg(folder);
            return false;
        }
        QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    QByteArray existing;
    const bool isNew = !info.exists();
    if (!isNew) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = file.errorString();
            return false;
        }
        existing = file.readAll();
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    // A note Omago makes is private, as a new one in an editor would not be.
    if (isNew)
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(append(existing, entry, heading));
    if (!file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}
