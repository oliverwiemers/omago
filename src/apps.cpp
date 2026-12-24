#include "apps.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <algorithm>

namespace {

bool truthy(const QString &value) { return value.trimmed().compare("true", Qt::CaseInsensitive) == 0; }

// A value's escapes, as the Desktop Entry spec has them for strings: \s, \n,
// \t, \r and \\. A list keeps \; for its own split.
QString unescaped(const QString &value) {
    QString out;
    out.reserve(value.size());
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar c = value[i];
        if (c != '\\' || i + 1 >= value.size()) {
            out += c;
            continue;
        }
        const QChar next = value[++i];
        if (next == 's')
            out += ' ';
        else if (next == 'n')
            out += '\n';
        else if (next == 't')
            out += '\t';
        else if (next == 'r')
            out += '\r';
        else if (next == '\\')
            out += '\\';
        else
            out += QStringLiteral("\\") + next;
    }
    return out;
}

QStringList listValue(const QString &value) {
    QStringList out;
    QString current;
    for (qsizetype i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size() && value[i + 1] == ';') {
            current += ';';
            ++i;
        } else if (value[i] == ';') {
            if (!current.trimmed().isEmpty())
                out << current.trimmed();
            current.clear();
        } else {
            current += value[i];
        }
    }
    if (!current.trimmed().isEmpty())
        out << current.trimmed();
    return out;
}

using Group = QHash<QString, QString>;

// The file's groups by name, each key's first value kept.
QHash<QString, Group> groups(const QByteArray &contents) {
    QHash<QString, Group> out;
    QString group;
    for (const QByteArray &raw : contents.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        if (line.startsWith('[') && line.endsWith(']')) {
            group = line.mid(1, line.size() - 2);
            continue;
        }
        const qsizetype equals = line.indexOf('=');
        if (group.isEmpty() || equals <= 0)
            continue;
        const QString key = line.left(equals).trimmed();
        Group &values = out[group];
        if (!values.contains(key))
            values.insert(key, line.mid(equals + 1).trimmed());
    }
    return out;
}

// Name[pt_BR], then Name[pt], then Name.
QString localized(const Group &group, const QString &key, const QString &language) {
    const QString full = QString(language).replace('-', '_');
    for (const QString &code : {full, full.section('_', 0, 0)}) {
        if (code.isEmpty())
            continue;
        const QString value = group.value(key + "[" + code + "]");
        if (!value.isEmpty())
            return value;
    }
    return group.value(key);
}

// host+path of a web app URL, what both sides of a match reduce to. The
// trailing slash is dropped rather than forced: web apps disagree on it.
QString webappKey(QString url) {
    static const QRegularExpression scheme("^[a-z]+://", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression slashes("/+$");
    return "webapp:" + url.remove(scheme).remove(slashes).toLower();
}

const QString fieldCodes = QStringLiteral("fFuUdDnNvm");

} // namespace

QStringList Apps::hides(const QByteArray &contents) {
    QStringList ids;
    for (const QByteArray &line : contents.split('\n')) {
        QString id = QString::fromUtf8(line).trimmed();
        if (id.isEmpty() || id.startsWith('#'))
            continue;
        if (id.endsWith(".desktop"))
            id.chop(QStringLiteral(".desktop").size());
        ids << id;
    }
    return ids;
}

QStringList Apps::directories() {
    QStringList out;
    const QString home = QDir::homePath();
    const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    out << (QDir::isAbsolutePath(dataHome) ? dataHome : home + "/.local/share") + "/applications";
    const QString dirs = qEnvironmentVariable("XDG_DATA_DIRS", "/usr/local/share:/usr/share");
    for (const QString &dir : dirs.split(':', Qt::SkipEmptyParts))
        if (QDir::isAbsolutePath(dir))
            out << QDir::cleanPath(dir) + "/applications";
    out << home + "/.nix-profile/share/applications";
    out.removeDuplicates();
    return out;
}

QStringList Apps::currentDesktops() {
    QStringList out;
    for (const char *name : {"XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "DESKTOP_SESSION"})
        out += qEnvironmentVariable(name).split(':', Qt::SkipEmptyParts);
    out.removeDuplicates();
    return out;
}

std::optional<Apps::Entry> Apps::parse(const QByteArray &contents, const QString &id, const QString &path,
                                       const QString &language, const QStringList &desktops) {
    const QHash<QString, Group> all = groups(contents);
    const Group main = all.value("Desktop Entry");
    if (main.value("Type") != "Application" || truthy(main.value("NoDisplay")) || truthy(main.value("Hidden")))
        return std::nullopt;
    auto names = [&](const QString &key) {
        const QStringList listed = listValue(main.value(key));
        return std::any_of(listed.begin(), listed.end(), [&](const QString &name) { return desktops.contains(name); });
    };
    if ((main.contains("OnlyShowIn") && !names("OnlyShowIn")) || (main.contains("NotShowIn") && names("NotShowIn")))
        return std::nullopt;

    Entry entry;
    entry.id = id;
    entry.path = path;
    entry.englishName = unescaped(main.value("Name"));
    entry.name = unescaped(localized(main, "Name", language));
    if (entry.name.isEmpty())
        entry.name = id;
    entry.genericName = unescaped(localized(main, "GenericName", language));
    entry.icon = unescaped(main.value("Icon"));
    entry.exec = unescaped(main.value("Exec"));
    entry.terminal = truthy(main.value("Terminal"));
    entry.startupClass = unescaped(main.value("StartupWMClass"));
    entry.mimeTypes = listValue(main.value("MimeType"));

    // English finds a translated app too, and so does the program's own
    // name: "code" for Visual Studio Code.
    QStringList keywords = listValue(unescaped(localized(main, "Keywords", language)));
    if (entry.englishName != entry.name && !entry.englishName.isEmpty())
        keywords << entry.englishName;
    const QStringList arguments = execArguments(entry.exec);
    for (const QString &word : arguments) {
        if (word == "env" || word.contains('='))
            continue;
        const QString program = QFileInfo(word).fileName();
        if (!program.isEmpty() && program.compare(entry.name, Qt::CaseInsensitive) != 0
            && !program.startsWith('%'))
            keywords << program;
        break;
    }
    keywords.removeDuplicates();
    entry.keywords = keywords;

    for (const QString &action : listValue(main.value("Actions"))) {
        const Group group = all.value("Desktop Action " + action);
        const QString exec = unescaped(group.value("Exec"));
        const QString name = unescaped(localized(group, "Name", language));
        if (exec.isEmpty() || name.isEmpty())
            continue;
        entry.actions << Action{action, name, unescaped(group.value("Icon")), exec};
    }
    return entry;
}

QList<Apps::Entry> Apps::scan(const QStringList &directories, const QStringList &hidden, const QString &language,
                              const QStringList &desktops) {
    QList<Entry> apps;
    QSet<QString> seen;
    for (const QString &directory : directories) {
        const QDir root(directory);
        if (!root.exists())
            continue;
        QStringList paths;
        QDirIterator files(root.path(), {"*.desktop"}, QDir::Files,
                           QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (files.hasNext())
            paths << files.next();
        // The same order as Omarchy's `find | sort`, so the same entry wins.
        std::sort(paths.begin(), paths.end());
        for (const QString &path : paths) {
            QString id = root.relativeFilePath(path).replace('/', '-');
            id.chop(QStringLiteral(".desktop").size());
            // An entry seen earlier wins even when it hides the app: that is
            // how a user masks a system entry.
            if (seen.contains(id))
                continue;
            seen << id;
            if (hidden.contains(id))
                continue;
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                continue;
            if (const auto entry = parse(file.readAll(), id, path, language, desktops))
                apps << *entry;
        }
    }
    std::sort(apps.begin(), apps.end(), [](const Entry &a, const Entry &b) {
        const int byName = a.name.localeAwareCompare(b.name);
        return byName != 0 ? byName < 0 : a.id < b.id;
    });
    return apps;
}

QStringList Apps::execArguments(const QString &exec) {
    QStringList out;
    QString current;
    bool quoted = false;
    bool any = false;
    for (qsizetype i = 0; i < exec.size(); ++i) {
        const QChar c = exec[i];
        if (quoted) {
            if (c == '\\' && i + 1 < exec.size() && QStringLiteral("\"`$\\").contains(exec[i + 1]))
                current += exec[++i];
            else if (c == '"')
                quoted = false;
            else
                current += c;
        } else if (c == ' ' || c == '\t') {
            if (any)
                out << current;
            current.clear();
            any = false;
        } else if (c == '"') {
            quoted = true;
            any = true;
        } else {
            current += c;
            any = true;
        }
    }
    if (any)
        out << current;
    return out;
}

QStringList Apps::command(const QString &exec, const Entry &entry, const QStringList &files) {
    QStringList urls;
    for (const QString &file : files)
        urls << QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
    QStringList out;
    for (const QString &argument : execArguments(exec)) {
        if (argument.size() == 2 && argument[0] == '%' && fieldCodes.contains(argument[1])) {
            // A list code takes every file, a single one the first.
            const QChar code = argument[1];
            if (code == 'F')
                out += files;
            else if (code == 'U')
                out += urls;
            else if (code == 'f' && !files.isEmpty())
                out << files.first();
            else if (code == 'u' && !urls.isEmpty())
                out << urls.first();
            continue;
        }
        if (argument == "%i") {
            if (!entry.icon.isEmpty())
                out << "--icon" << entry.icon;
            continue;
        }
        QString filled;
        for (qsizetype i = 0; i < argument.size(); ++i) {
            if (argument[i] != '%' || i + 1 >= argument.size()) {
                filled += argument[i];
                continue;
            }
            const QChar code = argument[++i];
            if (code == '%')
                filled += '%';
            else if (code == 'c')
                filled += entry.name;
            else if (code == 'k')
                filled += entry.path;
            else if (code == 'i')
                filled += entry.icon;
            else if ((code == 'f' || code == 'F') && !files.isEmpty())
                filled += files.first();
            else if ((code == 'u' || code == 'U') && !urls.isEmpty())
                filled += urls.first();
            // Any other code stands for what a launch has none of.
        }
        out << filled;
    }
    return out;
}

bool Apps::takesFiles(const Entry &entry) {
    for (const QString &argument : execArguments(entry.exec))
        for (const char *code : {"%f", "%F", "%u", "%U"})
            if (argument.contains(QLatin1String(code)))
                return true;
    return false;
}

QStringList Apps::launch(const Entry &entry) {
    // A terminal app goes through Omarchy's TUI launcher, which names its
    // window after the command, so the dock can tell Neovim from a terminal.
    if (entry.terminal)
        return QStringList{"omarchy-launch-tui"} + command(entry.exec, entry);
    // gtk-launch resolves the entry inside a scope under app-graphical.slice,
    // so the app doesn't belong to Omago's service; the suffix stays, or ids
    // like org.telegram.desktop don't resolve.
    return {"uwsm-app", "--", "gtk-launch", "--", entry.id + ".desktop"};
}

QStringList Apps::launchWith(const Entry &entry, const QString &path) {
    if (entry.terminal)
        return QStringList{"omarchy-launch-tui"} + command(entry.exec, entry, {path});
    // gtk-launch hands the file to the entry's Exec line itself.
    return {"uwsm-app", "--", "gtk-launch", "--", entry.id + ".desktop", path};
}

QStringList Apps::mimeappsFiles() {
    auto absolute = [](const char *name, const QString &fallback) {
        const QString value = qEnvironmentVariable(name);
        return value.startsWith('/') ? value : fallback;
    };
    const QString configHome = absolute("XDG_CONFIG_HOME", QDir::homePath() + "/.config");
    const QString dataHome = absolute("XDG_DATA_HOME", QDir::homePath() + "/.local/share");
    QStringList configDirs = qEnvironmentVariable("XDG_CONFIG_DIRS").split(':', Qt::SkipEmptyParts);
    if (configDirs.isEmpty())
        configDirs = {"/etc/xdg"};
    QStringList dataDirs = qEnvironmentVariable("XDG_DATA_DIRS").split(':', Qt::SkipEmptyParts);
    if (dataDirs.isEmpty())
        dataDirs = {"/usr/local/share", "/usr/share"};
    // Hyprland's desktop name first, as the spec reads $desktop-mimeapps.list.
    QStringList out;
    for (const QString &desktop : currentDesktops())
        out << configHome + "/" + desktop.toLower() + "-mimeapps.list";
    out << configHome + "/mimeapps.list";
    for (const QString &dir : configDirs)
        if (dir.startsWith('/'))
            out << dir + "/mimeapps.list";
    out << dataHome + "/applications/mimeapps.list";
    for (const QString &dir : dataDirs)
        if (dir.startsWith('/'))
            out << dir + "/applications/mimeapps.list";
    return out;
}

QString Apps::defaultFor(const QString &mimeType, const QStringList &files) {
    for (const QString &path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString value = groups(file.readAll()).value("Default Applications").value(mimeType);
        for (QString id : listValue(value)) {
            if (id.endsWith(".desktop"))
                id.chop(8);
            if (!id.isEmpty())
                return id;
        }
    }
    return QString();
}

QStringList Apps::launch(const Entry &entry, const Action &action) {
    if (entry.terminal)
        return QStringList{"omarchy-launch-tui"} + command(action.exec, entry);
    return QStringList{"uwsm-app", "--"} + command(action.exec, entry);
}

QStringList Apps::windowKeys(const Entry &entry) {
    QStringList keys;
    auto add = [&](const QString &key) {
        if (!key.isEmpty() && !keys.contains(key))
            keys << key;
    };
    add(entry.id.toLower());
    add(entry.startupClass.toLower());
    static const QRegularExpression webapp("--app=|webapp");
    static const QRegularExpression url("https?://[^\\s\"']+");
    if (webapp.match(entry.exec).hasMatch()) {
        const QRegularExpressionMatch found = url.match(entry.exec);
        if (found.hasMatch())
            add(webappKey(found.captured()));
    }
    return keys;
}

QStringList Apps::windowClassKeys(const QString &windowClass) {
    // Chromium-based browsers build a web app's class from its URL and the
    // profile directory: chrome-web.whatsapp.com__-Default. The profile is
    // whatever the user launched with, so the last dash segment is dropped.
    const QString cls = windowClass.toLower();
    QStringList keys{cls};
    static const QRegularExpression browser("^(brave|chrome|chromium)-");
    static const QRegularExpression profile("-[^-]*$");
    QString url = cls;
    url.remove(browser);
    if (url != cls)
        keys << webappKey(url.remove(profile).replace("__", "/").replace('_', '/'));
    return keys;
}

QString Apps::findWindow(const QJsonArray &clients, const QStringList &keys) {
    if (keys.isEmpty())
        return {};
    QJsonObject best;
    for (const QJsonValue &value : clients) {
        const QJsonObject client = value.toObject();
        const QString cls = client.value("class").toString();
        if (cls.isEmpty() || client.value("mapped") == QJsonValue(false))
            continue;
        const QStringList classKeys = windowClassKeys(cls);
        const bool matches = std::any_of(classKeys.begin(), classKeys.end(),
                                         [&](const QString &key) { return keys.contains(key); });
        if (matches && (best.isEmpty() || client.value("focusHistoryID").toInt() < best.value("focusHistoryID").toInt()))
            best = client;
    }
    return best.value("address").toString();
}

AppSource::AppSource(const QStringList &directories, const QString &hidesFile, QObject *parent)
    : QObject(parent), m_directories(directories), m_hidesFile(hidesFile) {
    // An install writes several files; the list is read once they have landed.
    m_settle.setSingleShot(true);
    m_settle.setInterval(settleMs);
    connect(&m_settle, &QTimer::timeout, this, &AppSource::reload);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    reload();
}

const Apps::Entry *AppSource::entry(const QString &id) const {
    for (const Apps::Entry &entry : m_entries)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

void AppSource::setLanguage(const QString &language) {
    if (language == m_language)
        return;
    m_language = language;
    reload();
}

void AppSource::reload() {
    QStringList hidden;
    QFile hides(m_hidesFile);
    if (hides.open(QIODevice::ReadOnly))
        hidden = Apps::hides(hides.readAll());
    m_entries = Apps::scan(m_directories, hidden, m_language, Apps::currentDesktops());
    watch();
    emit changed();
}

void AppSource::watch() {
    // A folder that doesn't exist yet is watched through the nearest one
    // that does, so the first app installed there is seen.
    QStringList paths;
    for (const QString &directory : m_directories + QStringList{QFileInfo(m_hidesFile).absolutePath()}) {
        QString path = directory;
        while (!path.isEmpty() && !QFileInfo(path).isDir() && path != "/")
            path = QFileInfo(path).absolutePath();
        if (QFileInfo(path).isDir() && path != "/")
            paths << path;
    }
    if (QFileInfo::exists(m_hidesFile))
        paths << m_hidesFile;
    paths.removeDuplicates();
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    for (const QString &path : watched)
        if (!paths.contains(path))
            m_watcher.removePath(path);
    for (const QString &path : paths)
        if (!watched.contains(path))
            m_watcher.addPath(path);
}
