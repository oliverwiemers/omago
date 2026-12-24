#include "packages.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace Packages {

QList<Package> readSync(const QByteArray &output) {
    QList<Package> packages;
    // A description belongs to the package named on the line before it.
    bool described = true;
    const QList<QByteArray> lines = output.split('\n');
    for (const QByteArray &raw : lines) {
        if (raw.startsWith(' ') || raw.startsWith('\t')) {
            if (!described)
                packages.last().description = QString::fromUtf8(raw).trimmed();
            described = true;
            continue;
        }
        described = true;
        const QString line = QString::fromUtf8(raw).trimmed();
        const qsizetype slash = line.indexOf('/');
        const qsizetype space = line.indexOf(' ');
        if (slash <= 0 || space < slash)
            continue;
        Package p;
        p.repository = line.left(slash);
        p.name = line.mid(slash + 1, space - slash - 1);
        p.version = line.mid(space + 1).section(' ', 0, 0);
        // "[installed]", or "[installed: 1.2-1]" when another version is.
        p.installed = line.contains(QLatin1String("[installed"));
        if (validName(p.name)) {
            packages << p;
            described = false;
        }
    }
    return packages;
}

QList<Package> readAur(const QByteArray &json) {
    QList<Package> packages;
    const QJsonArray results = QJsonDocument::fromJson(json).object().value("results").toArray();
    for (const QJsonValue &value : results) {
        const QJsonObject o = value.toObject();
        Package p;
        p.repository = QStringLiteral("aur");
        p.name = o.value("Name").toString();
        p.version = o.value("Version").toString();
        p.description = o.value("Description").toString();
        p.votes = o.value("NumVotes").toInt();
        if (validName(p.name))
            packages << p;
    }
    std::stable_sort(packages.begin(), packages.end(), [](const Package &a, const Package &b) { return a.votes > b.votes; });
    return packages;
}

bool validName(const QString &name) {
    static const QRegularExpression pattern(QStringLiteral("^[a-z0-9@_+][a-z0-9@._+-]*$"));
    return name.size() <= 128 && pattern.match(name).hasMatch();
}

} // namespace Packages

namespace Ssh {

namespace {

// "Host a b", "HostName=x", "User \"y\"": the keyword, and its words.
bool split(const QString &line, QString *keyword, QStringList *words) {
    static const QRegularExpression key(QStringLiteral("^\\s*([A-Za-z]+)\\s*(?:=\\s*|\\s+)(.*)$"));
    const QRegularExpressionMatch m = key.match(line);
    if (!m.hasMatch())
        return false;
    *keyword = m.captured(1).toLower();
    words->clear();
    const QString rest = m.captured(2).trimmed();
    QString word;
    bool quoted = false;
    for (const QChar c : rest) {
        if (c == '"') {
            quoted = !quoted;
        } else if (c.isSpace() && !quoted) {
            if (!word.isEmpty())
                *words << word;
            word.clear();
        } else {
            word += c;
        }
    }
    if (!word.isEmpty())
        *words << word;
    return true;
}

void readFile(const QString &path, const QString &folder, int depth, QSet<QString> *seen, QList<Host> *hosts,
              QList<int> *current) {
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (depth > 8 || canonical.isEmpty() || seen->contains(canonical))
        return;
    seen->insert(canonical);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QStringList lines = QString::fromUtf8(file.read(1024 * 1024)).split('\n');
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        QString keyword;
        QStringList words;
        if (!split(line, &keyword, &words) || words.isEmpty())
            continue;
        if (keyword == "host") {
            current->clear();
            for (const QString &pattern : std::as_const(words)) {
                if (pattern.contains('*') || pattern.contains('?') || pattern.startsWith('!'))
                    continue;
                // Named again: its options add to the first's, as ssh reads them.
                qsizetype at = 0;
                while (at < hosts->size() && hosts->at(at).alias != pattern)
                    ++at;
                if (at == hosts->size())
                    hosts->append(Host{pattern});
                current->append(int(at));
            }
        } else if (keyword == "match") {
            // Options under a Match don't belong to any one host.
            current->clear();
        } else if (keyword == "include") {
            for (const QString &word : std::as_const(words)) {
                QString pattern = word;
                if (pattern.startsWith("~/"))
                    pattern = QDir::homePath() + pattern.mid(1);
                else if (!pattern.startsWith('/'))
                    pattern = folder + "/" + pattern;
                const QFileInfo info(pattern);
                const QStringList found = QDir(info.absolutePath())
                                              .entryList({info.fileName()}, QDir::Files | QDir::Readable, QDir::Name);
                for (const QString &name : found)
                    readFile(info.absolutePath() + "/" + name, folder, depth + 1, seen, hosts, current);
            }
        } else {
            // The first value given is the one ssh uses.
            for (const int index : std::as_const(*current)) {
                Host &host = (*hosts)[index];
                if (keyword == "hostname" && host.hostName.isEmpty())
                    host.hostName = words.first();
                else if (keyword == "user" && host.user.isEmpty())
                    host.user = words.first();
                else if (keyword == "port" && host.port.isEmpty())
                    host.port = words.first();
            }
        }
    }
}

} // namespace

QList<Host> read(const QString &config, const QString &folder) {
    QList<Host> hosts;
    QSet<QString> seen;
    QList<int> current;
    readFile(config, folder, 0, &seen, &hosts, &current);
    QList<Host> valid;
    for (const Host &host : std::as_const(hosts))
        if (validAlias(host.alias))
            valid << host;
    return valid;
}

bool validAlias(const QString &alias) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9_.@:\\[\\]%+][A-Za-z0-9_.@:\\[\\]%+-]*$"));
    return alias.size() <= 255 && pattern.match(alias).hasMatch();
}

} // namespace Ssh
