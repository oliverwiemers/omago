#include "quicklinks.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include "placeholders.h"

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Quicklinks)
};

// What a subtitle shows of a link: without https://, its placeholders as
// written.
QString shown(const QString &link) {
    QString text = link;
    static const QRegularExpression web(QStringLiteral("^https?://(www\\.)?"), QRegularExpression::CaseInsensitiveOption);
    text.remove(web);
    return text;
}

// Top-level domains a host typed without a scheme may end in; others
// (README.md, notes.txt) are taken as words, not as links.
const QSet<QString> &domains() {
    static const QSet<QString> known{
        "com", "org", "net", "io", "dev", "app", "ai", "co", "me", "info", "biz", "xyz", "tv", "gg", "sh", "so",
        "to", "fm", "ly", "cc", "edu", "gov", "page", "site", "online", "tech", "cloud", "store", "blog", "wiki",
        "de", "uk", "us", "eu", "ch", "at", "nl", "fr", "it", "es", "se", "no", "dk", "fi", "pl", "cz", "be", "pt",
        "ie", "lu", "gr", "hu", "ro", "sk", "si", "hr", "ee", "lv", "lt", "is", "ru", "ua", "tr", "il", "jp", "cn",
        "kr", "tw", "hk", "sg", "in", "br", "mx", "ar", "cl", "ca", "au", "nz", "za", "social", "zone", "space",
        "systems", "network", "email", "link", "news", "studio", "design", "works", "codes", "run", "lol", "fyi"};
    return known;
}

} // namespace

const QString Quicklinks::Prefix = QStringLiteral("quicklink:");
const QString Quicklinks::FallbackPrefix = QStringLiteral("fallback:");
const QString Quicklinks::UrlId = QStringLiteral("url");

QList<Quicklinks::Link> Quicklinks::defaults() {
    // The Tuna-style Omago's links. Asking an assistant is a search too: the
    // question opens in a new chat, ready to send.
    QList<Link> links;
    auto add = [&](const char *name, const char *link, bool fallback = false) {
        Link l;
        l.name = QString::fromUtf8(name);
        l.link = QString::fromUtf8(link);
        l.fallback = fallback;
        links << l;
    };
    add("Google", "https://www.google.com/search?q={query}", true);
    add("DuckDuckGo", "https://duckduckgo.com/?q={query}", true);
    add("Wikipedia", "https://en.wikipedia.org/wiki/Special:Search?search={query}");
    add("YouTube", "https://www.youtube.com/results?search_query={query}");
    add("GitHub", "https://github.com/search?q={query}");
    add("Stack Overflow", "https://stackoverflow.com/search?q={query}");
    add("Arch Wiki", "https://wiki.archlinux.org/index.php?search={query}");
    add("ChatGPT", "https://chatgpt.com/?q={query}");
    add("Claude", "https://claude.ai/new?q={query}");
    assignIds(&links);
    return links;
}

QString Quicklinks::slug(const QString &name) {
    static const QRegularExpression other(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QString s = name.toLower().replace(other, QStringLiteral("-"));
    while (s.startsWith('-'))
        s.remove(0, 1);
    while (s.endsWith('-'))
        s.chop(1);
    return s.isEmpty() ? QStringLiteral("link") : s;
}

void Quicklinks::assignIds(QList<Link> *links) {
    QSet<QString> taken;
    for (Link &link : *links) {
        const QString base = slug(link.name);
        QString id = base;
        for (int n = 2; taken.contains(id); ++n)
            id = QStringLiteral("%1-%2").arg(base).arg(n);
        taken << id;
        link.id = id;
    }
}

QList<Quicklinks::Link> Quicklinks::fromJson(const QJsonArray &array) {
    QList<Link> links;
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        Link link;
        link.name = object.value("name").toString().simplified();
        link.link = object.value("link").toString().trimmed();
        if (link.name.isEmpty() || link.link.isEmpty())
            continue;
        link.openWith = object.value("openWith").toString().trimmed();
        link.icon = object.value("icon").toString().trimmed();
        link.fallback = object.value("fallback").toBool();
        link.raw = object;
        links << link;
    }
    assignIds(&links);
    return links;
}

QJsonObject Quicklinks::toJson(const Link &link) {
    QJsonObject object = link.raw;
    object.insert("name", link.name);
    object.insert("link", link.link);
    auto optional = [&object](const char *key, const QString &value) {
        if (value.isEmpty())
            object.remove(key);
        else
            object.insert(key, value);
    };
    optional("openWith", link.openWith);
    optional("icon", link.icon);
    if (link.fallback)
        object.insert("fallback", true);
    else
        object.remove("fallback");
    return object;
}

RootSearch::Candidate Quicklinks::candidate(const Link &link) {
    RootSearch::Candidate c;
    c.id = Prefix + link.id;
    c.type = QStringLiteral("quicklink");
    c.kind = QStringLiteral("quicklink");
    c.title = link.name;
    c.subtitle = shown(link.link);
    c.keywords = {QStringLiteral("quicklink"), QStringLiteral("link"), Text::tr("Quicklink").toLower()};
    c.typeLabel = Text::tr("Quicklink");
    c.icon = link.icon;
    c.glyph = link.openWith == "webapp" ? QStringLiteral(u"\uf2d0") : QStringLiteral(u"\uf0c1");
    c.url = link.link;
    c.target = link.id;
    c.provider = link.openWith;
    c.arguments = Placeholders::arguments(link.link);
    c.fallback = link.fallback;
    c.when = RootSearch::When::Searching;
    return c;
}

RootSearch::Candidate Quicklinks::fallbackCandidate(const Link &link, const QString &query) {
    RootSearch::Candidate c = candidate(link);
    c.id = FallbackPrefix + link.id;
    c.kind = QStringLiteral("fallback");
    c.subtitle = query;
    c.typeLabel = Text::tr("Fallback");
    c.alias.clear();
    return c;
}

QList<RootSearch::Action> Quicklinks::openActions(const QString &openWith) {
    const RootSearch::Action browser{"open-browser", Text::tr("Open in Browser"), {}, "primary", QStringLiteral(u"\uf35d")};
    const RootSearch::Action privately{"open-private", Text::tr("Open in Private Window"), {}, "primary",
                                       QStringLiteral(u"\uf21b")};
    const RootSearch::Action webapp{"open-webapp", Text::tr("Open as Web App"), {}, "primary", QStringLiteral(u"\uf2d0")};
    QList<RootSearch::Action> list;
    if (openWith == "private")
        list << privately << browser << webapp;
    else if (openWith == "webapp")
        list << webapp << browser << privately;
    else
        list << browser << privately << webapp;
    // ↵ runs the first as "open", Ctrl+↵ the second.
    list[0].id = QStringLiteral("open");
    list[0].shortcut = QStringLiteral("↵");
    list[1].shortcut = QStringLiteral("Ctrl ↵");
    return list;
}

std::optional<QString> Quicklinks::typedUrl(const QString &query) {
    const QString q = query.trimmed();
    if (q.isEmpty() || q.contains(QRegularExpression(QStringLiteral("\\s"))))
        return std::nullopt;
    static const QRegularExpression scheme(QStringLiteral("^[a-zA-Z][a-zA-Z0-9+.-]*://\\S+$"));
    if (scheme.match(q).hasMatch())
        return QUrl(q).isValid() ? std::optional(q) : std::nullopt;
    static const QRegularExpression local(QStringLiteral("^(localhost|\\d{1,3}(\\.\\d{1,3}){3})(:\\d{1,5})?([/?#]\\S*)?$"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (local.match(q).hasMatch())
        return QStringLiteral("http://") + q;
    static const QRegularExpression host(
        QStringLiteral("^((?:[a-z0-9](?:[a-z0-9-]*[a-z0-9])?\\.)+)([a-z]{2,24})(:\\d{1,5})?([/?#]\\S*)?$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = host.match(q);
    if (!match.hasMatch())
        return std::nullopt;
    // A known ending, or a www. or a path that says it is a link.
    const bool known = domains().contains(match.captured(2).toLower());
    if (!known && !q.startsWith(QStringLiteral("www."), Qt::CaseInsensitive) && match.captured(4).size() < 2)
        return std::nullopt;
    return QStringLiteral("https://") + q;
}

RootSearch::Candidate Quicklinks::urlCandidate(const QString &url, const QString &query) {
    RootSearch::Candidate c;
    c.id = UrlId;
    c.type = QStringLiteral("command");
    c.kind = QStringLiteral("url");
    c.title = query.trimmed();
    c.subtitle = Text::tr("Open in Browser");
    c.typeLabel = Text::tr("Link");
    c.glyph = QStringLiteral(u"\uf0ac");
    c.url = url;
    return c;
}

QuicklinkStore::QuicklinkStore(const QString &root, QObject *parent)
    : QObject(parent), m_store(root, root + "/quicklinks.json", 1) {
    read();
    // A hand edit replaces the file; it is read again and listed at once.
    auto reread = [this] {
        m_store.reload();
        read();
        emit changed();
    };
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, reread);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this, reread] {
        watch();
        reread();
    });
    watch();
}

void QuicklinkStore::read() {
    const QJsonObject data = m_store.data();
    m_links = data.contains("quicklinks") ? Quicklinks::fromJson(data.value("quicklinks").toArray()) : Quicklinks::defaults();
}

QList<Quicklinks::Link> QuicklinkStore::links() const {
    QList<Quicklinks::Link> all = m_links;
    QSet<QString> names;
    for (const Quicklinks::Link &link : m_links)
        names << link.name.toLower();
    for (const Quicklinks::Link &link : m_config)
        if (!names.contains(link.name.toLower()))
            all << link;
    Quicklinks::assignIds(&all);
    return all;
}

std::optional<Quicklinks::Link> QuicklinkStore::link(const QString &id) const {
    for (const Quicklinks::Link &link : links())
        if (link.id == id)
            return link;
    return std::nullopt;
}

void QuicklinkStore::setConfigLinks(const QList<Config::Link> &links) {
    QList<Quicklinks::Link> next;
    for (const Config::Link &from : links) {
        Quicklinks::Link link;
        link.name = from.name;
        // The Tuna-style {{input}} is a query.
        link.link = QString(from.url).replace(QStringLiteral("{{input}}"), QStringLiteral("{query}"));
        link.fromConfig = true;
        next << link;
    }
    m_config = next;
    emit changed();
}

bool QuicklinkStore::write(const QList<Quicklinks::Link> &links) {
    if (m_store.readOnly())
        return false;
    QJsonArray array;
    for (const Quicklinks::Link &link : links)
        if (!link.fromConfig)
            array << Quicklinks::toJson(link);
    QJsonObject data = m_store.data();
    data.insert("quicklinks", array);
    m_store.setData(data);
    read();
    emit changed();
    return m_store.flush();
}

bool QuicklinkStore::add(const Quicklinks::Link &link) {
    QList<Quicklinks::Link> next = m_links;
    next << link;
    return write(next);
}

bool QuicklinkStore::remove(const QString &id) {
    QList<Quicklinks::Link> next = m_links;
    next.removeIf([&id](const Quicklinks::Link &link) { return link.id == id; });
    if (next.size() == m_links.size())
        return false;
    return write(next);
}

bool QuicklinkStore::setFallback(const QString &id, bool fallback) {
    QList<Quicklinks::Link> next = m_links;
    bool found = false;
    for (Quicklinks::Link &link : next)
        if (link.id == id) {
            link.fallback = fallback;
            found = true;
        }
    return found && write(next);
}

bool QuicklinkStore::materialize() {
    if (QFileInfo::exists(m_store.path()) && m_store.data().contains("quicklinks"))
        return true;
    return write(m_links);
}

int QuicklinkStore::merge(const QList<Quicklinks::Link> &links) {
    QList<Quicklinks::Link> next = m_links;
    QSet<QString> names;
    for (const Quicklinks::Link &link : m_links)
        names << link.name.toLower();
    int added = 0;
    for (const Quicklinks::Link &link : links) {
        if (names.contains(link.name.toLower()))
            continue;
        names << link.name.toLower();
        next << link;
        ++added;
    }
    if (added > 0 && !write(next))
        return 0;
    return added;
}

void QuicklinkStore::watch() {
    // The file once there, and its folder for one written anew.
    QStringList wanted;
    QString folder = QFileInfo(m_store.path()).absolutePath();
    while (!folder.isEmpty() && !QFileInfo(folder).isDir() && folder != QDir::rootPath())
        folder = QFileInfo(folder).absolutePath();
    wanted << folder;
    if (QFileInfo::exists(m_store.path()))
        wanted << m_store.path();
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    for (const QString &path : watched)
        if (!wanted.contains(path))
            m_watcher.removePath(path);
    for (const QString &path : wanted)
        if (!watched.contains(path))
            m_watcher.addPath(path);
}
