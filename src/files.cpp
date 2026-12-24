#include "files.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMimeDatabase>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QStringDecoder>
#include <QUrl>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "paths.h"

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Files)
};

constexpr int MaxDepth = 24;
constexpr int MaxItems = 2000000;
constexpr quint32 Magic = 0x4f4d4649; // "OMFI"
constexpr quint32 Version = 1;
// A text file is shown from its start, this much of it.
constexpr int PreviewBytes = 4096;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

const QSet<QString> &extensions(const QString &kind) {
    static const QHash<QString, QSet<QString>> kinds{
        {"pdfs", {"pdf"}},
        {"images", {"png", "jpg", "jpeg", "gif", "webp", "bmp", "svg", "tif", "tiff", "heic", "heif", "avif", "ico",
                    "jxl", "raw", "cr2", "nef", "arw", "dng", "psd", "xcf", "kra"}},
        {"media", {"mp3", "flac", "ogg", "opus", "m4a", "wav", "aac", "wma", "mp4", "mkv", "webm", "mov", "avi",
                   "m4v", "wmv", "flv", "mpg", "mpeg"}},
        {"documents", {"txt", "md", "markdown", "rtf", "doc", "docx", "odt", "ods", "odp", "odg", "xls", "xlsx", "ppt",
                       "pptx", "csv", "tsv", "epub", "tex", "org", "pages", "numbers", "key", "pdf"}},
        {"code", {"c", "cc", "cpp", "cxx", "h", "hh", "hpp", "py", "js", "mjs", "ts", "tsx", "jsx", "rs", "go",
                  "java", "kt", "rb", "php", "sh", "bash", "zsh", "fish", "lua", "json", "yaml", "yml", "toml",
                  "xml", "html", "css", "scss", "qml", "cmake", "swift", "zig", "nix", "sql", "vue", "svelte"}},
    };
    static const QSet<QString> none;
    const auto found = kinds.constFind(kind);
    return found == kinds.constEnd() ? none : *found;
}

QString extensionOf(const QString &name) {
    const qsizetype dot = name.lastIndexOf('.');
    return dot <= 0 ? QString() : name.mid(dot + 1).toLower();
}

bool inFilter(const QString &filter, const QString &name, bool folder) {
    if (filter.isEmpty() || filter == "all")
        return true;
    if (filter == "folders")
        return folder;
    return !folder && extensions(filter).contains(extensionOf(name));
}

unsigned char lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// Where `needle` (lower case) starts in `hay`, ignoring ASCII case; -1 if not.
qsizetype find(const char *hay, qsizetype hayLength, const QByteArray &needle, qsizetype from = 0) {
    const qsizetype n = needle.size();
    if (n == 0)
        return from;
    const auto *h = reinterpret_cast<const unsigned char *>(hay);
    const auto *w = reinterpret_cast<const unsigned char *>(needle.constData());
    for (qsizetype i = from; i + n <= hayLength; ++i) {
        if (lower(h[i]) != w[0])
            continue;
        qsizetype j = 1;
        while (j < n && lower(h[i + j]) == w[j])
            ++j;
        if (j == n)
            return i;
    }
    return -1;
}

bool separator(char c) { return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c & 0x80)); }

// What one word adds to an entry's score, or a negative value when it isn't
// in the path at all.
double wordScore(const char *path, qsizetype length, qsizetype base, qsizetype stem, const QByteArray &word) {
    // In the name: at its start, after a separator, or anywhere.
    for (qsizetype at = find(path, length, word, base); at >= 0; at = find(path, length, word, at + 1)) {
        if (at == base)
            return word.size() == stem - base ? 24 : 16;
        if (separator(path[at - 1]))
            return 14;
    }
    if (find(path, length, word, base) >= 0)
        return 9;
    // In a folder above it.
    for (qsizetype at = find(path, base, word); at >= 0; at = find(path, base, word, at + 1))
        if (at == 0 || path[at - 1] == '/')
            return 4;
    return find(path, base, word) >= 0 ? 2 : -1;
}

double recency(qint64 modified, qint64 now) {
    const qint64 age = now - modified;
    return age < 86400 ? 4 : age < 7 * 86400 ? 3 : age < 30 * 86400 ? 2 : age < 365 * 86400 ? 1 : 0;
}

} // namespace

const QString Files::Prefix = QStringLiteral("file:");
const QString Files::ProjectPrefix = QStringLiteral("project:");

QStringList Files::defaultIgnore() {
    return {"node_modules", "__pycache__", "vendor", "dist", "build", "target", "venv", "site-packages"};
}

QString Files::Snapshot::path(const Item &item) const {
    return home + '/' + QFile::decodeName(relative(item));
}

Files::Snapshot Files::walk(const QString &home, const Settings &settings, const std::atomic_bool *cancel) {
    Snapshot snapshot;
    snapshot.home = home;
    snapshot.builtAt = nowMs();
    const QByteArray root = QFile::encodeName(home);
    struct stat top {};
    if (lstat(root.constData(), &top) != 0 || !S_ISDIR(top.st_mode))
        return snapshot;
    QSet<QByteArray> ignore;
    for (const QString &name : settings.ignore)
        ignore.insert(QFile::encodeName(name));

    struct Pending {
        QByteArray relative;
        int item = -1; // its own entry; -1 for home
        int depth = 0;
    };
    std::vector<Pending> stack{Pending{}};
    while (!stack.empty() && snapshot.items.size() < MaxItems) {
        if (cancel && cancel->load())
            break;
        const Pending folder = stack.back();
        stack.pop_back();
        const QByteArray absolute = folder.relative.isEmpty() ? root : root + '/' + folder.relative;
        const int fd = open(absolute.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0)
            continue;
        DIR *dir = fdopendir(fd);
        if (!dir) {
            close(fd);
            continue;
        }
        bool git = false;
        std::vector<Pending> below;
        while (const dirent *entry = readdir(dir)) {
            const char *name = entry->d_name;
            if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0)
                continue;
            if (std::strcmp(name, ".git") == 0) {
                git = true;
                continue;
            }
            if ((name[0] == '.' && !settings.hidden) || ignore.contains(QByteArray(name)))
                continue;
            struct stat st {};
            if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
                continue;
            const bool isFolder = S_ISDIR(st.st_mode);
            // Sockets and pipes are no files to open.
            if (!isFolder && !S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode))
                continue;
            const QByteArray relative = folder.relative.isEmpty() ? QByteArray(name) : folder.relative + '/' + name;
            Item item;
            item.offset = quint32(snapshot.names.size());
            item.length = quint32(relative.size());
            item.modified = qint64(st.st_mtim.tv_sec);
            item.flags = isFolder ? Folder : 0;
            snapshot.names += relative;
            snapshot.items << item;
            // Another file system (a network share, a USB stick) is left
            // alone, as are links to folders.
            if (isFolder && st.st_dev == top.st_dev && folder.depth < MaxDepth)
                below.push_back(Pending{relative, int(snapshot.items.size()) - 1, folder.depth + 1});
            if (snapshot.items.size() >= MaxItems)
                break;
        }
        closedir(dir);
        if (git && folder.item >= 0)
            snapshot.items[folder.item].flags |= Project;
        // A project's own folders are still searched for files.
        stack.insert(stack.end(), below.rbegin(), below.rend());
    }
    return snapshot;
}

Files::Snapshot Files::withFolder(const Snapshot &snapshot, const QString &folder, const Settings &settings) {
    const QByteArray prefix = QFile::encodeName(folder) + '/';
    // What the folder holds now, one level deep.
    Snapshot fresh;
    fresh.home = snapshot.home;
    QSet<QByteArray> present;
    QHash<QByteArray, QPair<qint64, quint8>> now;
    const QString absolute = snapshot.home + '/' + folder;
    QDir dir(absolute);
    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
    if (settings.hidden)
        filters |= QDir::Hidden;
    for (const QFileInfo &info : dir.entryInfoList(filters)) {
        const QString name = info.fileName();
        if (name == ".git" || settings.ignore.contains(name))
            continue;
        if (!info.isDir() && !info.isFile() && !info.isSymLink())
            continue;
        const QByteArray relative = prefix + QFile::encodeName(name);
        present.insert(relative);
        const bool isFolder = info.isDir() && !info.isSymLink();
        quint8 flags = isFolder ? Folder : 0;
        if (isFolder && QFileInfo::exists(info.absoluteFilePath() + "/.git"))
            flags |= Project;
        now.insert(relative, qMakePair(info.lastModified().toSecsSinceEpoch(), flags));
    }
    Snapshot next;
    next.home = snapshot.home;
    next.builtAt = snapshot.builtAt;
    next.names.reserve(snapshot.names.size());
    next.items.reserve(snapshot.items.size() + now.size());
    QSet<QByteArray> kept;
    for (const Item &item : snapshot.items) {
        const QByteArray relative = snapshot.relative(item);
        if (relative.startsWith(prefix)) {
            const qsizetype slash = relative.indexOf('/', prefix.size());
            const QByteArray child = slash < 0 ? relative : relative.left(slash);
            // Gone, with everything in it.
            if (!present.contains(child))
                continue;
            // Read again below.
            if (slash < 0) {
                kept.insert(relative);
                continue;
            }
        }
        Item copy = item;
        copy.offset = quint32(next.names.size());
        next.names += relative;
        next.items << copy;
    }
    for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
        Item item;
        item.offset = quint32(next.names.size());
        item.length = quint32(it.key().size());
        item.modified = it->first;
        item.flags = it->second;
        next.names += it.key();
        next.items << item;
    }
    return next;
}

QByteArray Files::serialize(const Snapshot &snapshot) {
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out << Magic << Version << snapshot.home << snapshot.builtAt << snapshot.names << quint32(snapshot.items.size());
    for (const Item &item : snapshot.items)
        out << item.offset << item.length << item.modified << item.flags;
    return data;
}

std::optional<Files::Snapshot> Files::deserialize(const QByteArray &data, const QString &home) {
    QDataStream in(data);
    quint32 magic = 0;
    quint32 version = 0;
    Snapshot snapshot;
    quint32 count = 0;
    in >> magic >> version;
    if (magic != Magic || version != Version)
        return std::nullopt;
    in >> snapshot.home >> snapshot.builtAt >> snapshot.names >> count;
    if (in.status() != QDataStream::Ok || snapshot.home != home || count > quint32(MaxItems))
        return std::nullopt;
    snapshot.items.reserve(int(count));
    for (quint32 i = 0; i < count; ++i) {
        Item item;
        in >> item.offset >> item.length >> item.modified >> item.flags;
        if (in.status() != QDataStream::Ok || qint64(item.offset) + item.length > snapshot.names.size())
            return std::nullopt;
        snapshot.items << item;
    }
    return snapshot;
}

QStringList Files::filters() { return {"all", "folders", "documents", "images", "media", "pdfs", "code"}; }

bool Files::matches(const QString &filter, const QString &name, bool folder) { return inFilter(filter, name, folder); }

QString Files::filterTitle(const QString &filter) {
    if (filter == "folders")
        return Text::tr("Folders");
    if (filter == "documents")
        return Text::tr("Documents");
    if (filter == "images")
        return Text::tr("Images");
    if (filter == "media")
        return Text::tr("Audio & Video");
    if (filter == "pdfs")
        return Text::tr("PDFs");
    if (filter == "code")
        return Text::tr("Code");
    return Text::tr("All Files");
}

QString Files::kindOf(const QString &name, bool folder) {
    if (folder)
        return QStringLiteral("folders");
    const QString extension = extensionOf(name);
    for (const char *kind : {"pdfs", "images", "media", "documents", "code"})
        if (extensions(QString::fromLatin1(kind)).contains(extension))
            return QString::fromLatin1(kind);
    return QString();
}

QList<Files::Hit> Files::search(const Snapshot &snapshot, const QString &query, const QString &filter, int limit,
                                qint64 nowSeconds, const QHash<QString, double> &boosts) {
    QList<QByteArray> words;
    bool ascii = true;
    for (const QString &word : query.toLower().split(' ', Qt::SkipEmptyParts)) {
        words << word.toUtf8();
        for (const QChar c : word)
            ascii = ascii && c.unicode() < 0x80;
    }
    if (words.isEmpty() || limit <= 0)
        return {};
    QHash<QByteArray, double> boosted;
    for (auto it = boosts.constBegin(); it != boosts.constEnd(); ++it)
        boosted.insert(QFile::encodeName(it.key()), it.value());

    struct Scored {
        double score;
        int index;
    };
    // The best so far, the worst of them on top.
    auto worse = [](const Scored &a, const Scored &b) { return a.score > b.score; };
    std::vector<Scored> best;
    best.reserve(size_t(limit) + 1);
    const char *names = snapshot.names.constData();
    for (int i = 0; i < snapshot.items.size(); ++i) {
        const Item &item = snapshot.items[i];
        const char *path = names + item.offset;
        const qsizetype length = item.length;
        qsizetype base = length;
        while (base > 0 && path[base - 1] != '/')
            --base;
        qsizetype stem = length;
        for (qsizetype j = length - 1; j > base; --j) {
            if (path[j] == '.') {
                stem = j;
                break;
            }
        }
        double score = 0;
        bool all = true;
        if (ascii) {
            for (const QByteArray &word : std::as_const(words)) {
                const double s = wordScore(path, length, base, stem, word);
                if (s < 0) {
                    all = false;
                    break;
                }
                score += s;
            }
        } else {
            // Beyond ASCII, case is Unicode's: slower, and rare.
            const QString text = QFile::decodeName(QByteArray(path, length));
            const QString name = text.mid(text.lastIndexOf('/') + 1);
            for (const QByteArray &word : std::as_const(words)) {
                const QString w = QString::fromUtf8(word);
                if (name.startsWith(w, Qt::CaseInsensitive))
                    score += 16;
                else if (name.contains(w, Qt::CaseInsensitive))
                    score += 9;
                else if (text.contains(w, Qt::CaseInsensitive))
                    score += 2;
                else {
                    all = false;
                    break;
                }
            }
        }
        if (!all)
            continue;
        const bool folder = item.flags & Folder;
        if (!inFilter(filter, QString::fromUtf8(path + base, length - base), folder))
            continue;
        score += recency(item.modified, nowSeconds);
        score -= 0.4 * std::min<qsizetype>(10, std::count(path, path + length, '/'));
        if (item.flags & Project)
            score += 2;
        if (!boosted.isEmpty())
            score += boosted.value(QByteArray(path, length));
        if (int(best.size()) == limit && score <= best.front().score)
            continue;
        best.push_back({score, i});
        std::push_heap(best.begin(), best.end(), worse);
        if (int(best.size()) > limit) {
            std::pop_heap(best.begin(), best.end(), worse);
            best.pop_back();
        }
    }
    std::sort(best.begin(), best.end(), [&snapshot](const Scored &a, const Scored &b) {
        if (a.score != b.score)
            return a.score > b.score;
        const Item &x = snapshot.items[a.index];
        const Item &y = snapshot.items[b.index];
        if (x.length != y.length)
            return x.length < y.length;
        return snapshot.relative(x) < snapshot.relative(y);
    });
    QList<Hit> hits;
    for (const Scored &scored : best) {
        const Item &item = snapshot.items[scored.index];
        hits << Hit{snapshot.path(item), bool(item.flags & Folder), bool(item.flags & Project), item.modified, scored.score};
    }
    return hits;
}

QList<Files::Recent> Files::readRecent(const QByteArray &xbel) {
    QList<Recent> recent;
    QSet<QString> seen;
    QXmlStreamReader xml(xbel);
    std::optional<Recent> current;
    auto stamp = [](const QStringView text) {
        const QDateTime time = QDateTime::fromString(text.toString(), Qt::ISODateWithMs);
        return time.isValid() ? time.toMSecsSinceEpoch() : 0;
    };
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == u"bookmark") {
            const QUrl url(xml.attributes().value("href").toString());
            current.reset();
            if (!url.isLocalFile())
                continue;
            Recent entry;
            entry.path = url.toLocalFile();
            entry.visited = std::max({stamp(xml.attributes().value("visited")), stamp(xml.attributes().value("modified")),
                                      stamp(xml.attributes().value("added"))});
            current = entry;
        } else if (xml.isStartElement() && xml.name() == u"mime-type" && current) {
            current->mimeType = xml.attributes().value("type").toString();
        } else if (xml.isEndElement() && xml.name() == u"bookmark" && current) {
            if (!seen.contains(current->path)) {
                seen.insert(current->path);
                recent << *current;
            }
            current.reset();
        }
    }
    std::stable_sort(recent.begin(), recent.end(), [](const Recent &a, const Recent &b) { return a.visited > b.visited; });
    return recent;
}

QString Files::shortPath(const QString &path, const QString &home) {
    if (path == home)
        return QStringLiteral("~");
    if (!home.isEmpty() && path.startsWith(home + '/'))
        return QStringLiteral("~") + path.mid(home.size());
    return path;
}

std::optional<Files::Browse> Files::browse(const QString &query, const QString &home) {
    QString text = query.trimmed();
    if (text == "~")
        text = "~/";
    if (text.startsWith("~/"))
        text = home + text.mid(1);
    else if (!text.startsWith('/'))
        return std::nullopt;
    const qsizetype slash = text.lastIndexOf('/');
    Browse out;
    out.folder = slash == 0 ? QStringLiteral("/") : QDir::cleanPath(text.left(slash));
    out.name = text.mid(slash + 1);
    return out;
}

QList<RootSearch::Candidate> Files::browseRows(const Browse &browse, const QString &filter, const QString &home, int limit) {
    QDir::Filters which = QDir::AllEntries | QDir::NoDotAndDotDot;
    if (browse.name.startsWith('.'))
        which |= QDir::Hidden;
    struct Entry {
        bool starts;
        QString name;
        bool folder;
    };
    QList<Entry> found;
    for (const QFileInfo &info : QDir(browse.folder).entryInfoList(which, QDir::Name | QDir::IgnoreCase)) {
        const QString name = info.fileName();
        const bool folder = info.isDir();
        if (!browse.name.isEmpty() && !name.contains(browse.name, Qt::CaseInsensitive))
            continue;
        if (!matches(filter, name, folder))
            continue;
        found << Entry{name.startsWith(browse.name, Qt::CaseInsensitive), name, folder};
    }
    // Names that start so first, then folders before files, as a file
    // manager lists them.
    std::stable_sort(found.begin(), found.end(), [](const Entry &a, const Entry &b) {
        if (a.starts != b.starts)
            return a.starts;
        return a.folder && !b.folder;
    });
    QList<RootSearch::Candidate> rows;
    const QString base = browse.folder == "/" ? QString() : browse.folder;
    for (const Entry &entry : std::as_const(found)) {
        if (rows.size() >= limit)
            break;
        rows << candidate(base + '/' + entry.name, entry.folder, home);
    }
    return rows;
}

RootSearch::Candidate Files::candidate(const QString &path, bool folder, const QString &home) {
    static const QMimeDatabase mimes;
    const QFileInfo info(path);
    RootSearch::Candidate c;
    c.id = Prefix + path;
    c.kind = folder ? QStringLiteral("folder") : QStringLiteral("file");
    c.type = QStringLiteral("file");
    c.title = info.fileName().isEmpty() ? path : info.fileName();
    c.subtitle = shortPath(info.absolutePath(), home);
    c.typeLabel = folder ? Text::tr("Folder") : Text::tr("File");
    const QMimeType mime = mimes.mimeTypeForFile(path, QMimeDatabase::MatchExtension);
    // The type's own icon where the theme has one, its kind's otherwise.
    c.icon = folder ? QStringLiteral("folder") : mime.iconName() + '|' + mime.genericIconName();
    c.glyph = folder ? QStringLiteral(u"\uf07b") : QStringLiteral(u"\uf15b");
    c.target = path;
    c.when = RootSearch::When::Searching;
    return c;
}

RootSearch::Candidate Files::projectCandidate(const QString &path, const QString &home) {
    const QFileInfo info(path);
    RootSearch::Candidate c;
    c.id = ProjectPrefix + path;
    c.kind = QStringLiteral("project");
    // Ranked as quicklinks are: below apps and commands, above files.
    c.type = QStringLiteral("quicklink");
    c.title = info.fileName();
    c.subtitle = shortPath(info.absolutePath(), home);
    c.keywords = {QStringLiteral("project"), Text::tr("Project").toLower()};
    c.typeLabel = Text::tr("Project");
    c.glyph = QStringLiteral(u"\uf1d3");
    c.target = path;
    c.when = RootSearch::When::Searching;
    return c;
}

ClipboardHistory::Detail Files::detail(const QString &path, const QString &thumbnail, const QString &home) {
    static const QMimeDatabase mimes;
    ClipboardHistory::Detail detail;
    const QFileInfo info(path);
    const QMimeType mime = mimes.mimeTypeForFile(info);
    const bool folder = info.isDir();
    if (folder) {
        detail.category = QStringLiteral("folder");
    } else if (mime.name().startsWith("image/") && mime.name() != "image/vnd.adobe.photoshop") {
        detail.category = QStringLiteral("image");
        detail.image = path;
    } else if (!thumbnail.isEmpty()) {
        detail.category = QStringLiteral("image");
        detail.image = thumbnail;
    } else if (mime.inherits(QStringLiteral("text/plain"))) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QByteArray start = file.read(PreviewBytes);
            QStringDecoder decode(QStringDecoder::Utf8);
            const QString text = decode(start);
            if (!decode.hasError() && !start.contains('\0')) {
                detail.category = QStringLiteral("text");
                detail.text = text;
            }
        }
    }
    if (detail.category.isEmpty())
        detail.category = QStringLiteral("file");
    detail.icon = folder ? QStringLiteral("folder") : mime.iconName() + '|' + mime.genericIconName();
    detail.info << qMakePair(Text::tr("Name"), info.fileName());
    detail.info << qMakePair(Text::tr("Kind"), folder ? Text::tr("Folder") : mime.comment());
    if (folder) {
        const int count = int(QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size());
        detail.info << qMakePair(Text::tr("Items"), QLocale().toString(count));
    } else {
        detail.info << qMakePair(Text::tr("Size"), QLocale().formattedDataSize(info.size(), 1, QLocale::DataSizeTraditionalFormat));
    }
    detail.info << qMakePair(Text::tr("Modified"), QLocale().toString(info.lastModified(), QLocale::ShortFormat));
    detail.info << qMakePair(Text::tr("Where"), shortPath(info.absolutePath(), home));
    return detail;
}

QString Files::cachedThumbnail(const QString &path, const QString &cacheHome) {
    const QByteArray uri = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded).toUtf8();
    const QString name = QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + ".png";
    for (const char *size : {"x-large", "large", "normal"}) {
        const QString file = cacheHome + "/thumbnails/" + QString::fromLatin1(size) + "/" + name;
        if (QFileInfo(file).isFile())
            return file;
    }
    return QString();
}

FileIndex::FileIndex(const QString &home, const QString &cacheFile, const QString &recentFile, QObject *parent)
    : QObject(parent), m_home(QDir::cleanPath(home)), m_cacheFile(cacheFile), m_recentFile(recentFile) {
    m_builder.setMaxThreadCount(1);
    m_searcher.setMaxThreadCount(1);
    m_hotSettle.setSingleShot(true);
    m_hotSettle.setInterval(hotSettleMs);
    connect(&m_hotSettle, &QTimer::timeout, this, &FileIndex::updateHot);
    connect(&m_hotWatcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &folder) {
        m_hotChanged.insert(QDir(m_home).relativeFilePath(folder));
        m_hotSettle.start();
    });
    // GTK writes the list anew and renames it into place.
    connect(&m_recentWatcher, &QFileSystemWatcher::fileChanged, this, &FileIndex::readRecentFile);
    connect(&m_recentWatcher, &QFileSystemWatcher::directoryChanged, this, &FileIndex::readRecentFile);
    readRecentFile();
    watchHot();

    // The index from last time, at once; a fresh one when it is old.
    m_building = true;
    m_builder.start([this, file = m_cacheFile, home = m_home]() {
        QFile cache(file);
        std::optional<Files::Snapshot> read;
        if (cache.open(QIODevice::ReadOnly))
            read = Files::deserialize(cache.readAll(), home);
        if (m_closing)
            return;
        QMetaObject::invokeMethod(
            this,
            [this, read]() {
                m_building = false;
                if (read && m_settings.enabled)
                    setSnapshot(std::make_shared<const Files::Snapshot>(*read));
                if (m_buildAgain) {
                    // Settings changed meanwhile.
                    m_buildAgain = false;
                    rebuild();
                } else {
                    refreshIfOlder(staleMs);
                }
            },
            Qt::QueuedConnection);
    });
}

FileIndex::~FileIndex() {
    m_closing = true;
    m_stop = true;
    m_builder.waitForDone();
    m_searcher.waitForDone();
}

void FileIndex::setSettings(const Files::Settings &settings) {
    const bool same = settings.enabled == m_settings.enabled && settings.hidden == m_settings.hidden
                      && settings.ignore == m_settings.ignore;
    m_settings = settings;
    if (same)
        return;
    if (!m_settings.enabled) {
        // Off: nothing kept, on disk or in memory, and a walk under way
        // stops without writing.
        m_stop = true;
        m_buildAgain = false;
        QFile::remove(m_cacheFile);
        m_snapshot.reset();
        m_projects.clear();
        emit changed();
        return;
    }
    rebuild();
}

void FileIndex::refreshIfOlder(qint64 maxAgeMs) {
    if (!m_settings.enabled || m_building)
        return;
    if (!m_snapshot || nowMs() - m_snapshot->builtAt > maxAgeMs)
        rebuild();
}

void FileIndex::rebuild() {
    if (!m_settings.enabled)
        return;
    if (m_building) {
        m_buildAgain = true;
        return;
    }
    m_building = true;
    m_stop = false;
    m_hotChanged.clear();
    m_builder.start([this, home = m_home, settings = m_settings, file = m_cacheFile]() {
        auto snapshot = std::make_shared<const Files::Snapshot>(Files::walk(home, settings, &m_stop));
        const bool stopped = m_stop;
        // Written here, off the window's thread: it may be megabytes.
        QString error;
        if (!stopped && Private::makeDirectory(QFileInfo(file).absolutePath(), QFileInfo(file).absolutePath(), &error)
            && Private::makeFile(file, &error)) {
            QSaveFile save(file);
            save.setDirectWriteFallback(false);
            const QByteArray data = Files::serialize(*snapshot);
            if (save.open(QIODevice::WriteOnly) && save.write(data) == data.size())
                save.commit();
        }
        if (m_closing)
            return;
        QMetaObject::invokeMethod(
            this,
            [this, snapshot, stopped]() {
                m_building = false;
                if (!stopped && m_settings.enabled)
                    setSnapshot(snapshot);
                if (m_buildAgain) {
                    m_buildAgain = false;
                    rebuild();
                } else if (!m_hotChanged.isEmpty()) {
                    updateHot();
                }
            },
            Qt::QueuedConnection);
    });
}

void FileIndex::updateHot() {
    if (!m_snapshot || m_hotChanged.isEmpty())
        return;
    if (m_building)
        return; // read once the build is done
    m_building = true;
    const QStringList folders(m_hotChanged.cbegin(), m_hotChanged.cend());
    m_hotChanged.clear();
    m_builder.start([this, snapshot = m_snapshot, folders, settings = m_settings]() {
        Files::Snapshot next = *snapshot;
        for (const QString &folder : folders)
            next = Files::withFolder(next, folder, settings);
        auto shared = std::make_shared<const Files::Snapshot>(std::move(next));
        if (m_closing)
            return;
        QMetaObject::invokeMethod(
            this,
            [this, shared]() {
                m_building = false;
                if (m_settings.enabled)
                    setSnapshot(shared);
                if (m_buildAgain) {
                    m_buildAgain = false;
                    rebuild();
                } else if (!m_hotChanged.isEmpty()) {
                    updateHot();
                }
            },
            Qt::QueuedConnection);
    });
}

void FileIndex::setSnapshot(std::shared_ptr<const Files::Snapshot> snapshot) {
    m_snapshot = std::move(snapshot);
    QStringList projects;
    for (const Files::Item &item : m_snapshot->items)
        if (item.flags & Files::Project)
            projects << m_snapshot->path(item);
    m_projects = projects;
    emit changed();
    // What was asked last is answered again from the new index.
    if (m_asked)
        runSearch();
}

void FileIndex::readRecentFile() {
    QFile file(m_recentFile);
    const QList<Files::Recent> recent = file.open(QIODevice::ReadOnly) ? Files::readRecent(file.readAll()) : QList<Files::Recent>();
    // GTK replaces the file, which drops its watch, and its folder may not
    // be there yet: the file and the nearest folder that is are watched,
    // and watched again after every change.
    const QStringList watched = m_recentWatcher.files() + m_recentWatcher.directories();
    if (!watched.isEmpty())
        m_recentWatcher.removePaths(watched);
    if (QFileInfo::exists(m_recentFile))
        m_recentWatcher.addPath(m_recentFile);
    QString folder = QFileInfo(m_recentFile).absolutePath();
    while (!QFileInfo(folder).isDir() && folder != QDir::rootPath() && !folder.isEmpty())
        folder = QFileInfo(folder).absolutePath();
    if (!folder.isEmpty())
        m_recentWatcher.addPath(folder);
    bool same = recent.size() == m_recent.size();
    for (int i = 0; same && i < recent.size(); ++i)
        same = recent[i].path == m_recent[i].path && recent[i].visited == m_recent[i].visited;
    if (same)
        return;
    m_recent = recent;
    emit changed();
}

void FileIndex::watchHot() {
    for (const char *name : {"Downloads", "Desktop", "Documents"}) {
        const QString folder = m_home + '/' + QString::fromLatin1(name);
        if (QFileInfo(folder).isDir())
            m_hotWatcher.addPath(folder);
    }
}

void FileIndex::search(const QString &query, const QString &filter, int limit, const QHash<QString, double> &boosts) {
    m_asked = Asked{query, filter, limit, boosts};
    if (m_searching)
        return;
    runSearch();
}

void FileIndex::runSearch() {
    if (!m_asked)
        return;
    if (m_searching)
        return;
    const Asked asked = *m_asked;
    if (!m_snapshot || !m_settings.enabled) {
        emit found(asked.query, asked.filter, {});
        return;
    }
    m_searching = true;
    m_searcher.start([this, snapshot = m_snapshot, asked]() {
        const QList<Files::Hit> hits =
            Files::search(*snapshot, asked.query, asked.filter, asked.limit, QDateTime::currentSecsSinceEpoch(), asked.boosts);
        if (m_closing)
            return;
        QMetaObject::invokeMethod(
            this,
            [this, asked, hits]() {
                m_searching = false;
                emit found(asked.query, asked.filter, hits);
                // Asked again meanwhile: the newer one now.
                if (m_asked && (m_asked->query != asked.query || m_asked->filter != asked.filter
                                || m_asked->limit != asked.limit))
                    runSearch();
            },
            Qt::QueuedConnection);
    });
}

void FileIndex::wait() {
    for (int i = 0; i < 10; ++i) {
        m_builder.waitForDone();
        m_searcher.waitForDone();
        QCoreApplication::sendPostedEvents(this);
        if (!m_building && !m_searching && m_builder.activeThreadCount() == 0 && m_searcher.activeThreadCount() == 0)
            return;
    }
}

namespace {

QString thumbnailName(const QString &path) {
    const QByteArray uri = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + ".png";
}

QString failedKey(const QString &path) {
    return path + '\n' + QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch());
}

} // namespace

Thumbnailer::Thumbnailer(const QString &cache, const QString &shared, QObject *parent)
    : QObject(parent), m_cache(cache), m_folder(cache + "/thumbnails"), m_shared(shared) {}

Thumbnailer::~Thumbnailer() {
    for (QProcess *process : std::as_const(m_processes)) {
        process->disconnect(this);
        process->kill();
        process->waitForFinished(1000);
    }
}

QStringList Thumbnailer::command(const QString &path, const QString &out) const {
    static const QMimeDatabase mimes;
    const QString mime = mimes.mimeTypeForFile(path).name();
    auto program = [this](const QString &name) {
        return m_programPath.isNull() ? QStandardPaths::findExecutable(name)
                                      : QStandardPaths::findExecutable(name, m_programPath.split(':', Qt::SkipEmptyParts));
    };
    if (mime == "application/pdf") {
        const QString tool = program(QStringLiteral("pdftoppm"));
        if (tool.isEmpty())
            return {};
        // pdftoppm adds the .png itself.
        QString base = out;
        base.chop(4);
        return {tool, "-png", "-singlefile", "-f", "1", "-l", "1", "-scale-to", QString::number(Size), path, base};
    }
    if (mime.startsWith("video/")) {
        const QString tool = program(QStringLiteral("ffmpeg"));
        if (tool.isEmpty())
            return {};
        // file: keeps a colon in the name from reading as a protocol.
        return {tool, "-nostdin", "-loglevel", "error", "-y", "-ss", "1", "-i", "file:" + path, "-frames:v", "1",
                "-vf", QStringLiteral("scale=%1:-2").arg(Size), out};
    }
    return {};
}

QString Thumbnailer::thumbnail(const QString &path) {
    const QFileInfo source(path);
    if (!source.isFile())
        return QString();
    // A file manager's picture, when it made one.
    if (!m_shared.isEmpty()) {
        const QString shared = Files::cachedThumbnail(path, m_shared);
        if (!shared.isEmpty() && QFileInfo(shared).lastModified() >= source.lastModified())
            return shared;
    }
    const QString file = m_folder + '/' + thumbnailName(path);
    const QFileInfo made(file);
    if (made.isFile() && made.lastModified() >= source.lastModified())
        return file;
    if (m_running.contains(path) || m_failed.contains(failedKey(path)))
        return QString();
    if (command(path, file).isEmpty())
        return QString();
    // The latest asked for is made first: the row the user stopped on.
    m_queue.removeAll(path);
    m_queue << path;
    startNext();
    return QString();
}

void Thumbnailer::startNext() {
    while (m_running.size() < Running && !m_queue.isEmpty()) {
        const QString path = m_queue.takeLast();
        const QString file = m_folder + '/' + thumbnailName(path);
        const QString part = file.chopped(4) + ".part.png";
        const QStringList line = command(path, part);
        QString error;
        if (line.isEmpty() || !Private::makeDirectory(m_cache, m_folder, &error)) {
            m_failed << failedKey(path);
            continue;
        }
        auto *process = new QProcess(this);
        m_processes << process;
        m_running << path;
        process->setProgram(line.first());
        process->setArguments(line.mid(1));
        process->setStandardInputFile(QProcess::nullDevice());
        process->setStandardOutputFile(QProcess::nullDevice());
        process->setStandardErrorFile(QProcess::nullDevice());
        // A broken file can keep a tool busy: it is stopped after a while.
        QTimer::singleShot(TimeoutMs, process, [process] { process->kill(); });
        connect(process, &QProcess::finished, this, [this, process, path, file, part](int code, QProcess::ExitStatus status) {
            m_processes.removeAll(process);
            m_running.remove(path);
            process->deleteLater();
            QString error;
            if (status == QProcess::NormalExit && code == 0 && QFileInfo(part).size() > 0 && Private::tighten(part, &error)) {
                QFile::remove(file);
                if (QFile::rename(part, file)) {
                    emit ready(path);
                    startNext();
                    return;
                }
            }
            QFile::remove(part);
            m_failed << failedKey(path);
            startNext();
        });
        connect(process, &QProcess::errorOccurred, this, [process](QProcess::ProcessError error) {
            // One that never started gets no finished signal.
            if (error == QProcess::FailedToStart)
                emit process->finished(-1, QProcess::CrashExit);
        });
        process->start();
    }
}
