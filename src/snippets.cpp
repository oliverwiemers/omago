#include "snippets.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>

#include "paths.h"
#include "ranker.h"

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Snippets)
};

QString unquoted(QString value) {
    value = value.trimmed();
    if (value.size() >= 2 && ((value.startsWith('"') && value.endsWith('"')) || (value.startsWith('\'') && value.endsWith('\''))))
        value = value.mid(1, value.size() - 2);
    return value;
}

// Its first line with words in it, short enough for a subtitle.
QString preview(const QString &text) {
    for (const QString &line : text.split('\n')) {
        const QString simple = line.simplified();
        if (!simple.isEmpty())
            return simple.size() > 80 ? simple.left(79) + QStringLiteral("…") : simple;
    }
    return QString();
}

} // namespace

const QString Snippets::Prefix = QStringLiteral("snippet:");
const QString Snippets::Extension = QStringLiteral(".md");

Snippets::Snippet Snippets::parse(const QString &content, const QString &path) {
    Snippet snippet;
    const QFileInfo info(path);
    snippet.path = path;
    snippet.file = info.fileName();
    snippet.name = info.completeBaseName();
    QString text = content;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    // The header: "---" on the first line, "key: value" lines, "---".
    if (text.startsWith(QStringLiteral("---\n"))) {
        const qsizetype end = text.indexOf(QStringLiteral("\n---"), 3);
        const qsizetype after = end < 0 ? -1 : end + 4;
        if (end >= 0 && (after == text.size() || text[after] == '\n')) {
            const QString header = end > 4 ? text.mid(4, end - 4) : QString();
            for (const QString &line : header.split('\n')) {
                const qsizetype colon = line.indexOf(':');
                if (colon <= 0)
                    continue;
                const QString key = line.left(colon).trimmed().toLower();
                const QString value = unquoted(line.mid(colon + 1));
                if (key == "name" && !value.isEmpty())
                    snippet.name = value;
                else if (key == "keyword")
                    snippet.keyword = value;
            }
            text = text.mid(after == text.size() ? after : after + 1);
        }
    }
    // An editor ends the file with a newline that isn't part of the text.
    if (text.endsWith('\n'))
        text.chop(1);
    snippet.text = text;
    return snippet;
}

QString Snippets::serialize(const Snippet &snippet) {
    QString out = QStringLiteral("---\nname: %1\n").arg(snippet.name.simplified());
    if (!snippet.keyword.trimmed().isEmpty())
        out += QStringLiteral("keyword: %1\n").arg(snippet.keyword.simplified());
    // The line break parse() takes off again, so a text that ends with
    // one keeps it; an empty one, to be written in the editor, has none.
    return out + QStringLiteral("---\n") + (snippet.text.isEmpty() ? QString() : snippet.text + '\n');
}

QString Snippets::fileNameFor(const QString &name, const QString &directory) {
    static const QRegularExpression other(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QString slug = name.toLower().replace(other, QStringLiteral("-"));
    while (slug.startsWith('-'))
        slug.remove(0, 1);
    while (slug.endsWith('-'))
        slug.chop(1);
    slug = slug.left(60);
    if (slug.isEmpty())
        slug = QStringLiteral("snippet");
    QString file = slug + Extension;
    for (int n = 2; QFileInfo::exists(directory + "/" + file); ++n)
        file = QStringLiteral("%1-%2%3").arg(slug).arg(n).arg(Extension);
    return file;
}

RootSearch::Candidate Snippets::candidate(const Snippet &snippet, const Placeholders::SnippetLookup &lookup) {
    RootSearch::Candidate c;
    c.id = Prefix + snippet.file;
    // Below apps and commands, as Raycast ranks quicklinks.
    c.type = QStringLiteral("quicklink");
    c.kind = QStringLiteral("snippet");
    c.title = snippet.name;
    c.subtitle = preview(snippet.text);
    c.keywords = {QStringLiteral("snippet"), Text::tr("Snippet").toLower()};
    // Its keyword is found the way an alias is.
    c.alias = snippet.keyword.trimmed().toLower();
    c.typeLabel = Text::tr("Snippet");
    c.glyph = QStringLiteral(u"\uf036");
    c.target = snippet.file;
    c.arguments = Placeholders::arguments(snippet.text, lookup);
    c.when = RootSearch::When::Searching;
    return c;
}

ClipboardHistory::Detail Snippets::detail(const Snippet &snippet) {
    ClipboardHistory::Detail detail;
    detail.category = QStringLiteral("text");
    detail.text = snippet.text;
    detail.info << qMakePair(Text::tr("Name"), snippet.name);
    if (!snippet.keyword.isEmpty())
        detail.info << qMakePair(Text::tr("Keyword"), snippet.keyword);
    detail.info << qMakePair(Text::tr("File"), QDir::toNativeSeparators(snippet.path));
    return detail;
}

SnippetSource::SnippetSource(const QString &directory, QObject *parent) : QObject(parent), m_directory(directory) {
    m_settle.setSingleShot(true);
    m_settle.setInterval(settleMs);
    connect(&m_settle, &QTimer::timeout, this, &SnippetSource::rescan);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    rescan();
}

const Snippets::Snippet *SnippetSource::snippet(const QString &file) const {
    for (const Snippets::Snippet &snippet : m_snippets)
        if (snippet.file == file)
            return &snippet;
    return nullptr;
}

std::optional<QString> SnippetSource::textOf(const QString &name) const {
    for (const Snippets::Snippet &snippet : m_snippets)
        if (snippet.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            return snippet.text;
    return std::nullopt;
}

Placeholders::SnippetLookup SnippetSource::lookup() const {
    // A copy, so the lookup outlives a rescan.
    const QList<Snippets::Snippet> snippets = m_snippets;
    return [snippets](const QString &name) -> std::optional<QString> {
        for (const Snippets::Snippet &snippet : snippets)
            if (snippet.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0)
                return snippet.text;
        return std::nullopt;
    };
}

void SnippetSource::rescan() {
    QList<Snippets::Snippet> next;
    const QFileInfoList files = QDir(m_directory).entryInfoList({"*" + Snippets::Extension}, QDir::Files, QDir::Name);
    for (const QFileInfo &info : files) {
        QFile file(info.absoluteFilePath());
        // A snippet is text to paste: a huge file is a mistake, not one.
        if (info.size() > 1024 * 1024 || !file.open(QIODevice::ReadOnly))
            continue;
        next << Snippets::parse(QString::fromUtf8(file.readAll()), info.absoluteFilePath());
    }
    m_snippets = next;
    watch();
    emit changed();
}

QString SnippetSource::create(const QString &name, const QString &text, QString *error, const QString &keyword) {
    if (!Private::makeDirectory(m_directory, m_directory, error))
        return QString();
    Snippets::Snippet snippet;
    snippet.name = name.simplified();
    snippet.keyword = keyword;
    snippet.text = text;
    snippet.file = Snippets::fileNameFor(snippet.name, m_directory);
    const QString path = m_directory + "/" + snippet.file;
    if (!Private::makeFile(path, error))
        return QString();
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    const QByteArray content = Snippets::serialize(snippet).toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        QFile::remove(path);
        return QString();
    }
    rescan();
    return snippet.file;
}

bool SnippetSource::update(const QString &file, const QString &name, const QString &keyword, const QString &text,
                           QString *error) {
    const Snippets::Snippet *found = snippet(file);
    if (!found) {
        if (error)
            *error = QStringLiteral("not found");
        return false;
    }
    Snippets::Snippet next = *found;
    next.name = name.simplified();
    next.keyword = keyword;
    next.text = text;
    QSaveFile save(next.path);
    save.setDirectWriteFallback(false);
    const QByteArray content = Snippets::serialize(next).toUtf8();
    if (!save.open(QIODevice::WriteOnly) || save.write(content) != content.size() || !save.commit()) {
        if (error)
            *error = save.errorString();
        return false;
    }
    rescan();
    return true;
}

const Snippets::Snippet *SnippetSource::withKeyword(const QString &keyword, const QString &except) const {
    const QString wanted = keyword.simplified();
    if (wanted.isEmpty())
        return nullptr;
    for (const Snippets::Snippet &snippet : m_snippets)
        if (snippet.file != except && snippet.keyword.simplified().compare(wanted, Qt::CaseInsensitive) == 0)
            return &snippet;
    return nullptr;
}

bool SnippetSource::remove(const QString &file, QString *error) {
    const Snippets::Snippet *found = snippet(file);
    if (!found) {
        if (error)
            *error = QStringLiteral("not found");
        return false;
    }
    QFile target(found->path);
    if (!target.remove()) {
        if (error)
            *error = target.errorString();
        return false;
    }
    rescan();
    return true;
}

void SnippetSource::watch() {
    // The folder, or the nearest one above it until it is made, and every
    // snippet in it: an editor may write a file in place.
    QStringList wanted;
    QString folder = m_directory;
    while (!folder.isEmpty() && !QFileInfo(folder).isDir() && folder != QDir::rootPath())
        folder = QFileInfo(folder).absolutePath();
    wanted << folder;
    if (folder == m_directory)
        for (const Snippets::Snippet &snippet : std::as_const(m_snippets))
            wanted << snippet.path;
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
