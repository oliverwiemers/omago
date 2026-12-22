#include "bookmarks.h"

#include <QAtomicInteger>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUrl>

#include "paths.h"

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Bookmarks)
};

// Where each Chromium-family browser keeps its profiles, under ~/.config:
// every one Omarchy offers, and a few more.
struct Chromium {
    const char *path;
    const char *name;
};
constexpr Chromium chromiumBrowsers[] = {
    {"chromium", "Chromium"},
    {"google-chrome", "Google Chrome"},
    {"google-chrome-beta", "Chrome Beta"},
    {"google-chrome-unstable", "Chrome Dev"},
    {"BraveSoftware/Brave-Browser", "Brave"},
    {"BraveSoftware/Brave-Browser-Beta", "Brave Beta"},
    {"BraveSoftware/Brave-Browser-Nightly", "Brave Nightly"},
    {"BraveSoftware/Brave-Origin", "Brave Origin"},
    {"BraveSoftware/Brave-Origin-Beta", "Brave Origin Beta"},
    {"BraveSoftware/Brave-Origin-Nightly", "Brave Origin Nightly"},
    {"microsoft-edge", "Edge"},
    {"microsoft-edge-beta", "Edge Beta"},
    {"microsoft-edge-dev", "Edge Dev"},
    {"vivaldi", "Vivaldi"},
    {"vivaldi-snapshot", "Vivaldi Snapshot"},
    {"helium", "Helium"},
    {"net.imput.helium", "Helium"},
    {"thorium", "Thorium"},
    {"opera", "Opera"},
};

// Firefox and its forks, under ~ (the old place) or ~/.config (the new).
struct Firefox {
    const char *path;
    bool underConfig;
    const char *key;
    const char *name;
};
constexpr Firefox firefoxBrowsers[] = {
    {".mozilla/firefox", false, "firefox", "Firefox"},
    {"mozilla/firefox", true, "firefox", "Firefox"},
    {".zen", false, "zen", "Zen"},
    {"zen", true, "zen", "Zen"},
    {".librewolf", false, "librewolf", "LibreWolf"},
    {"librewolf/librewolf", true, "librewolf", "LibreWolf"},
    {".floorp", false, "floorp", "Floorp"},
};

// Firefox's own folders, which a bookmark's path leaves out, and the tags
// folder, whose entries are tags rather than bookmarks.
const QString firefoxTags = QStringLiteral("tags________");
bool isFirefoxRoot(const QString &guid) {
    static const QSet<QString> roots{"root________", "menu________", "toolbar_____", "unfiled_____", "mobile______"};
    return roots.contains(guid);
}

// Only links a browser can be sent: a bookmarklet or a browser's own page
// (chrome://settings) can't be opened from outside it.
bool openable(const QString &url) {
    const QString scheme = QUrl(url).scheme().toLower();
    return scheme == "http" || scheme == "https";
}

// What a subtitle shows of a link: without https:// and www.
QString shown(const QString &url) {
    static const QRegularExpression web(QStringLiteral("^https?://(www\\.)?"), QRegularExpression::CaseInsensitiveOption);
    QString text = url;
    text.remove(web);
    if (text.endsWith('/') && text.count('/') == 1)
        text.chop(1);
    return text;
}

QString keyFor(const QString &path) {
    return path.toLower().replace('/', '-');
}

// Each Chromium profile's own name, from the browser's Local State.
QHash<QString, QString> chromiumNames(const QString &directory) {
    QFile file(directory + "/Local State");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject cache =
        QJsonDocument::fromJson(file.readAll()).object().value("profile").toObject().value("info_cache").toObject();
    QHash<QString, QString> names;
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it)
        names.insert(it.key(), it.value().toObject().value("name").toString());
    return names;
}

// Each Firefox profile's own name, from profiles.ini, by folder.
QHash<QString, QString> firefoxNames(const QString &directory) {
    QFile file(directory + "/profiles.ini");
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QHash<QString, QString> names;
    QString name;
    QString path;
    auto flush = [&]() {
        if (!name.isEmpty() && !path.isEmpty())
            names.insert(QFileInfo(path).fileName(), name);
        name.clear();
        path.clear();
    };
    for (const QString &raw : QString::fromUtf8(file.readAll()).split('\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith('[')) {
            flush();
        } else if (line.startsWith("Name=")) {
            name = line.mid(QStringLiteral("Name=").size());
        } else if (line.startsWith("Path=")) {
            path = line.mid(QStringLiteral("Path=").size());
        }
    }
    flush();
    return names;
}

// A Firefox profile folder's name without its random start:
// default-release for abcd1234.default-release.
QString folderName(const QString &folder) {
    const qsizetype dot = folder.indexOf('.');
    return dot > 0 && dot + 1 < folder.size() ? folder.mid(dot + 1) : folder;
}

// A connection to one SQLite file, opened in the thread that uses it and
// gone with it.
class Database {
public:
    explicit Database(const QString &path) {
        static QAtomicInteger<quint64> count;
        m_name = QStringLiteral("omago-bookmarks-%1").arg(count.fetchAndAddRelaxed(1));
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        db.setDatabaseName(path);
        m_open = db.open();
    }
    ~Database() {
        {
            QSqlDatabase db = QSqlDatabase::database(m_name, false);
            db.close();
        }
        QSqlDatabase::removeDatabase(m_name);
    }
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool open() const { return m_open; }
    QSqlDatabase handle() const { return QSqlDatabase::database(m_name, false); }

private:
    QString m_name;
    bool m_open = false;
};

// Copies a database and its write-ahead log into `folder`, private, so
// the copy reads as the browser sees it; the path of the copy, or nothing.
QString copyDatabase(const QString &source, const QString &folder) {
    const QString target = folder + "/" + QFileInfo(source).fileName();
    if (!QFile::copy(source, target))
        return {};
    Private::tighten(target);
    for (const QString &suffix : {QStringLiteral("-wal"), QStringLiteral("-journal")}) {
        if (QFile::exists(source + suffix) && QFile::copy(source + suffix, target + suffix))
            Private::tighten(target + suffix);
    }
    return target;
}

// The icon nearest 32 pixels wide that isn't smaller, or the largest
// smaller one.
int iconScore(int width) {
    return width >= 32 ? width - 32 : 100000 + (32 - width);
}

// An icon as PNG, whatever the browser kept it as; nothing if Qt can't read it.
QByteArray asPng(const QByteArray &data) {
    if (data.startsWith("\x89PNG\r\n\x1a\n"))
        return data;
    QImage image = QImage::fromData(data);
    if (image.isNull())
        return {};
    if (image.width() > 64 || image.height() > 64)
        image = image.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return png;
}

// Writes an icon unless the same is there already; the file, or nothing.
QString writeIcon(const QString &folder, const QString &host, const QByteArray &png) {
    const QString path = folder + "/" + host + ".png";
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == png)
        return path;
    existing.close();
    if (!Private::makeFile(path))
        return {};
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(png) != png.size() || !file.commit())
        return {};
    return path;
}

} // namespace

const QString Bookmarks::Prefix = QStringLiteral("bookmark:");

QString Bookmarks::Profile::bookmarks() const {
    return directory + (firefox ? "/places.sqlite" : "/Bookmarks");
}

QString Bookmarks::Profile::favicons() const {
    return directory + (firefox ? "/favicons.sqlite" : "/Favicons");
}

QList<Bookmarks::Profile> Bookmarks::profiles(const QString &home, const QString &configHome) {
    QList<Profile> out;
    for (const Chromium &browser : chromiumBrowsers) {
        const QString root = configHome + "/" + QLatin1String(browser.path);
        const QDir dir(root);
        if (!dir.exists())
            continue;
        QList<Profile> found;
        // Opera keeps its one profile in its folder itself.
        if (QFile::exists(root + "/Bookmarks"))
            found << Profile{QString::fromLatin1(browser.name), keyFor(QLatin1String(browser.path)), QString(), root};
        QStringList folders = dir.entryList({QStringLiteral("Default"), QStringLiteral("Profile *")},
                                            QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        // Default first, then Profile 1, Profile 2… in their order.
        std::sort(folders.begin(), folders.end(), [](const QString &a, const QString &b) {
            if ((a == "Default") != (b == "Default"))
                return a == "Default";
            return QStringView(a).mid(8).toInt() < QStringView(b).mid(8).toInt();
        });
        for (const QString &folder : folders)
            if (QFile::exists(root + "/" + folder + "/Bookmarks"))
                found << Profile{QString::fromLatin1(browser.name), keyFor(QLatin1String(browser.path)) + "/" + folder,
                                 folder, root + "/" + folder};
        if (found.size() > 1) {
            const QHash<QString, QString> names = chromiumNames(root);
            for (Profile &profile : found)
                profile.name = names.value(profile.name, profile.name);
        } else if (!found.isEmpty()) {
            found.first().name.clear();
        }
        out << found;
    }

    QHash<QString, int> perBrowser;
    QList<Profile> firefox;
    for (const Firefox &browser : firefoxBrowsers) {
        const QString root = (browser.underConfig ? configHome : home) + "/" + QLatin1String(browser.path);
        const QDir dir(root);
        if (!dir.exists())
            continue;
        const QHash<QString, QString> names = firefoxNames(root);
        for (const QString &folder : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (!QFile::exists(root + "/" + folder + "/places.sqlite"))
                continue;
            Profile profile{QString::fromLatin1(browser.name), QLatin1String(browser.key) + "/" + folder,
                            names.value(folder, folderName(folder)), root + "/" + folder, true};
            firefox << profile;
            ++perBrowser[profile.browser];
        }
    }
    for (Profile &profile : firefox)
        if (perBrowser.value(profile.browser) < 2)
            profile.name.clear();
    out << firefox;
    return out;
}

QList<Bookmarks::Bookmark> Bookmarks::readChromium(const QByteArray &json, const Profile &profile) {
    QList<Bookmark> out;
    std::function<void(const QJsonObject &, const QStringList &)> walk = [&](const QJsonObject &node,
                                                                              const QStringList &folders) {
        const QString type = node.value("type").toString();
        if (type == "folder") {
            const QStringList path = folders + QStringList{node.value("name").toString()};
            for (const QJsonValue &child : node.value("children").toArray())
                walk(child.toObject(), path);
            return;
        }
        const QString url = node.value("url").toString();
        if (type != "url" || !openable(url))
            return;
        QString id = node.value("guid").toString();
        if (id.isEmpty())
            id = node.value("id").toString();
        out << Bookmark{Prefix + profile.key + ":" + id, node.value("name").toString().trimmed(), url, folders,
                        profile.browser, profile.name};
    };
    // The roots (Bookmarks bar, Other bookmarks) are left out of a path;
    // the folders under them are kept.
    const QJsonObject roots = QJsonDocument::fromJson(json).object().value("roots").toObject();
    for (const char *root : {"bookmark_bar", "other", "synced"})
        for (const QJsonValue &child : roots.value(QLatin1String(root)).toObject().value("children").toArray())
            walk(child.toObject(), {});
    return out;
}

QList<Bookmarks::Bookmark> Bookmarks::readFirefox(const QString &database, const Profile &profile) {
    Database db(database);
    if (!db.open())
        return {};
    struct Folder {
        qint64 parent = 0;
        QString title;
        QString guid;
    };
    QHash<qint64, Folder> folders;
    {
        QSqlQuery query(db.handle());
        if (!query.exec(QStringLiteral("SELECT id, parent, title, guid FROM moz_bookmarks WHERE type = 2")))
            return {};
        while (query.next())
            folders.insert(query.value(0).toLongLong(),
                           Folder{query.value(1).toLongLong(), query.value(2).toString(), query.value(3).toString()});
    }
    // A folder's path, or nothing for the tags folder and what is in it.
    QHash<qint64, std::optional<QStringList>> paths;
    std::function<std::optional<QStringList>(qint64, int)> pathOf = [&](qint64 id, int depth) -> std::optional<QStringList> {
        if (const auto known = paths.constFind(id); known != paths.constEnd())
            return *known;
        const auto folder = folders.constFind(id);
        if (folder == folders.constEnd() || depth > 64)
            return QStringList();
        if (folder->guid == firefoxTags)
            return std::nullopt;
        std::optional<QStringList> path = folder->parent == id ? QStringList() : pathOf(folder->parent, depth + 1);
        if (path && !isFirefoxRoot(folder->guid))
            *path << folder->title;
        paths.insert(id, path);
        return path;
    };

    QList<Bookmark> out;
    QSqlQuery query(db.handle());
    if (!query.exec(QStringLiteral("SELECT b.guid, b.title, p.url, p.title, b.parent FROM moz_bookmarks b "
                                   "JOIN moz_places p ON p.id = b.fk WHERE b.type = 1 ORDER BY b.parent, b.position")))
        return {};
    while (query.next()) {
        const QString url = query.value(2).toString();
        if (!openable(url))
            continue;
        const std::optional<QStringList> path = pathOf(query.value(4).toLongLong(), 0);
        if (!path)
            continue;
        QString title = query.value(1).toString().trimmed();
        if (title.isEmpty())
            title = query.value(3).toString().trimmed();
        out << Bookmark{Prefix + profile.key + ":" + query.value(0).toString(), title, url, *path, profile.browser,
                        profile.name};
    }
    return out;
}

QString Bookmarks::hostOf(const QString &url) {
    const QUrl parsed(url);
    const QString scheme = parsed.scheme().toLower();
    if (scheme != "http" && scheme != "https")
        return {};
    QString host = parsed.host(QUrl::EncodeUnicode).toLower();
    if (host.startsWith("www."))
        host = host.mid(QStringLiteral("www.").size());
    // It names a file, so only what a host name may hold.
    static const QRegularExpression valid(QStringLiteral("^[a-z0-9]([a-z0-9.-]*[a-z0-9])?$"));
    if (!valid.match(host).hasMatch() || host.contains(".."))
        return {};
    return host;
}

QHash<QString, QByteArray> Bookmarks::icons(const QString &database, bool firefox, const QSet<QString> &hosts) {
    if (hosts.isEmpty())
        return {};
    Database db(database);
    if (!db.open())
        return {};
    // First which icon each host is best served by, without the images;
    // then only those images.
    struct Best {
        qint64 id = 0;
        int score = 0;
    };
    QHash<QString, Best> best;
    {
        QSqlQuery query(db.handle());
        const QString sql =
            firefox ? QStringLiteral("SELECT p.page_url, i.id, i.width FROM moz_pages_w_icons p "
                                     "JOIN moz_icons_to_pages ip ON ip.page_id = p.id JOIN moz_icons i ON i.id = ip.icon_id "
                                     "UNION ALL SELECT icon_url, id, width FROM moz_icons WHERE root = 1")
                    : QStringLiteral("SELECT m.page_url, b.id, b.width FROM icon_mapping m "
                                     "JOIN favicon_bitmaps b ON b.icon_id = m.icon_id");
        if (!query.exec(sql))
            return {};
        while (query.next()) {
            const QString host = hostOf(query.value(0).toString());
            if (!hosts.contains(host))
                continue;
            const int score = iconScore(query.value(2).toInt());
            auto known = best.find(host);
            if (known == best.end())
                best.insert(host, Best{query.value(1).toLongLong(), score});
            else if (score < known->score)
                *known = Best{query.value(1).toLongLong(), score};
        }
    }
    QHash<QString, QByteArray> out;
    QSqlQuery image(db.handle());
    image.prepare(firefox ? QStringLiteral("SELECT data FROM moz_icons WHERE id = ?")
                          : QStringLiteral("SELECT image_data FROM favicon_bitmaps WHERE id = ?"));
    for (auto it = best.constBegin(); it != best.constEnd(); ++it) {
        image.bindValue(0, it->id);
        if (image.exec() && image.next()) {
            const QByteArray data = image.value(0).toByteArray();
            if (!data.isEmpty())
                out.insert(it.key(), data);
        }
    }
    return out;
}

RootSearch::Candidate Bookmarks::candidate(const Bookmark &bookmark, const QString &icon) {
    RootSearch::Candidate c;
    c.id = bookmark.id;
    // As files are: below apps and commands when they match as well.
    c.type = QStringLiteral("file");
    c.kind = QStringLiteral("bookmark");
    c.title = bookmark.title.isEmpty() ? shown(bookmark.url) : bookmark.title;
    c.subtitle = shown(bookmark.url);
    c.keywords = bookmark.folders;
    if (const QString host = hostOf(bookmark.url); !host.isEmpty())
        c.keywords << host;
    c.typeLabel = Text::tr("%1 Bookmark").arg(bookmark.browser);
    c.icon = icon;
    c.glyph = QStringLiteral(u"\uf02e");
    c.url = bookmark.url;
    c.target = bookmark.url;
    c.provider = QStringLiteral("browser");
    c.detail = bookmark.folders.join(QStringLiteral(" › "));
    c.origin = bookmark.profile.isEmpty() ? bookmark.browser : QStringLiteral("%1 (%2)").arg(bookmark.browser, bookmark.profile);
    c.when = RootSearch::When::Searching;
    return c;
}

Bookmarks::Snapshot Bookmarks::read(const QList<Profile> &profiles, bool withBookmarks, const QSet<QString> &extraHosts,
                                    const QString &scratch, const QString &iconFolder) {
    Snapshot snapshot;
    QSet<QString> urls;
    QSet<QString> hosts = extraHosts;
    if (!Private::makeDirectory(scratch, scratch))
        return snapshot;
    for (const Profile &profile : withBookmarks ? profiles : QList<Profile>()) {
        QList<Bookmark> found;
        if (profile.firefox) {
            // The browser keeps places.sqlite locked while it runs: a
            // private copy is read, and gone after.
            QTemporaryDir copy(scratch + "/places-XXXXXX");
            if (copy.isValid())
                if (const QString database = copyDatabase(profile.bookmarks(), copy.path()); !database.isEmpty())
                    found = readFirefox(database, profile);
        } else {
            QFile file(profile.bookmarks());
            if (file.open(QIODevice::ReadOnly))
                found = readChromium(file.readAll(), profile);
        }
        for (const Bookmark &bookmark : std::as_const(found)) {
            if (urls.contains(bookmark.url))
                continue;
            urls << bookmark.url;
            snapshot.bookmarks << bookmark;
            if (const QString host = hostOf(bookmark.url); !host.isEmpty())
                hosts << host;
        }
    }

    // Icons: from the first profile that has one for a host.
    if (iconFolder.isEmpty() || !Private::makeDirectory(iconFolder, iconFolder))
        return snapshot;
    for (const Profile &profile : profiles) {
        if (hosts.isEmpty())
            break;
        if (!QFile::exists(profile.favicons()))
            continue;
        QTemporaryDir copy(scratch + "/favicons-XXXXXX");
        if (!copy.isValid())
            continue;
        const QString database = copyDatabase(profile.favicons(), copy.path());
        if (database.isEmpty())
            continue;
        const QHash<QString, QByteArray> found = icons(database, profile.firefox, hosts);
        for (auto it = found.constBegin(); it != found.constEnd(); ++it) {
            const QByteArray png = asPng(it.value());
            if (png.isEmpty())
                continue;
            if (const QString file = writeIcon(iconFolder, it.key(), png); !file.isEmpty()) {
                snapshot.icons.insert(it.key(), file);
                hosts.remove(it.key());
            }
        }
    }
    return snapshot;
}

BookmarkSource::BookmarkSource(const QString &home, const QString &configHome, const QString &scratch,
                               const QString &iconFolder, QObject *parent)
    : QObject(parent), m_home(home), m_configHome(configHome), m_scratch(scratch), m_iconFolder(iconFolder) {
    m_pool.setMaxThreadCount(1);
}

BookmarkSource::~BookmarkSource() {
    m_pool.waitForDone();
}

QString BookmarkSource::icon(const QString &url) const {
    const QString host = Bookmarks::hostOf(url);
    return host.isEmpty() ? QString() : m_icons.value(host);
}

void BookmarkSource::setExtraHosts(const QSet<QString> &hosts) {
    if (hosts == m_extraHosts)
        return;
    const bool missing = !hosts.isEmpty() && std::any_of(hosts.begin(), hosts.end(), [this](const QString &host) {
        return !m_extraHosts.contains(host) && !m_icons.contains(host);
    });
    m_extraHosts = hosts;
    // A new site's icon is looked for at the next read, which comes now.
    if (missing) {
        m_stamps.clear();
        refresh();
    }
}

void BookmarkSource::setEnabled(bool enabled) {
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    m_stamps.clear();
    if (!enabled && !m_bookmarks.isEmpty()) {
        m_bookmarks.clear();
        emit changed();
    }
    refresh();
}

QHash<QString, QDateTime> BookmarkSource::stamps(const QList<Bookmarks::Profile> &profiles) const {
    QHash<QString, QDateTime> out;
    for (const Bookmarks::Profile &profile : profiles) {
        out.insert(profile.bookmarks(), QFileInfo(profile.bookmarks()).lastModified());
        // Firefox writes to the log first, and folds it into the file later.
        if (profile.firefox) {
            const QString wal = profile.bookmarks() + "-wal";
            out.insert(wal, QFileInfo(wal).lastModified());
        }
    }
    return out;
}

void BookmarkSource::refresh() {
    if (m_loading) {
        m_again = true;
        return;
    }
    const QList<Bookmarks::Profile> found = Bookmarks::profiles(m_home, m_configHome);
    const QHash<QString, QDateTime> now = stamps(found);
    if (found.isEmpty() ? m_bookmarks.isEmpty() && m_icons.isEmpty() : now == m_stamps)
        return;
    m_stamps = now;
    m_loading = true;
    // With bookmarks off the profiles are still read for the quicklinks'
    // icons.
    m_pool.start([this, found, enabled = m_enabled, extra = m_extraHosts, scratch = m_scratch,
                  iconFolder = m_iconFolder]() {
        const Bookmarks::Snapshot snapshot = Bookmarks::read(found, enabled, extra, scratch, iconFolder);
        QMetaObject::invokeMethod(
            this,
            [this, snapshot]() {
                m_loading = false;
                m_bookmarks = snapshot.bookmarks;
                m_icons = snapshot.icons;
                emit changed();
                if (m_again) {
                    m_again = false;
                    refresh();
                }
            },
            Qt::QueuedConnection);
    });
}

void BookmarkSource::wait() {
    m_pool.waitForDone();
    QCoreApplication::sendPostedEvents(this);
}
