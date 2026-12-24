#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVector>
#include <atomic>
#include <memory>
#include <optional>

#include "clipboardhistory.h"
#include "rootsearch.h"

// Files: an index of the home folder, kept by Omago itself, what was opened
// lately, and the rows and details both are shown with.
//
// The index is Omago's own rather than plocate's: plocate takes what is
// searched for only as an argument, where every local user can read it, so
// Omago walks the home folder itself (in the background, never crossing
// into another file system), keeps the names in ~/.cache/omago/files.idx
// and searches them in memory.
namespace Files {

extern const QString Prefix;        // file:<absolute path>
extern const QString ProjectPrefix; // project:<absolute path>

// What the index leaves out besides hidden entries: folders that hold what
// tools made, not what people keep.
QStringList defaultIgnore();

struct Settings {
    bool enabled = true;
    bool hidden = false;  // hidden files and folders are indexed too
    QStringList ignore = defaultIgnore(); // names left out wherever they are
};

// One indexed entry. Paths are kept relative to the home folder.
struct Item {
    quint32 offset = 0; // into Snapshot::names
    quint32 length = 0;
    qint64 modified = 0; // seconds since the epoch
    quint8 flags = 0;
};
enum Flag : quint8 { Folder = 1, Project = 2 };

struct Snapshot {
    QString home;
    QByteArray names; // the relative paths, one after another
    QVector<Item> items;
    qint64 builtAt = 0; // ms since the epoch

    QByteArray relative(const Item &item) const { return names.mid(item.offset, item.length); }
    QString path(const Item &item) const;
};

// Walks `home`, children before their parent's later siblings; a folder
// holding a .git is a project. `cancel` stops it early when it turns true.
Snapshot walk(const QString &home, const Settings &settings, const std::atomic_bool *cancel = nullptr);
// The top level of `folder` (relative to home) read again into `snapshot`:
// the hot folders (Downloads, Desktop, Documents) change while Omago runs.
Snapshot withFolder(const Snapshot &snapshot, const QString &folder, const Settings &settings);

// The index file: written private to the user, read back whole; an older
// or broken file gives nothing.
QByteArray serialize(const Snapshot &snapshot);
std::optional<Snapshot> deserialize(const QByteArray &data, const QString &home);

// all, folders, documents, images, media (audio and video), pdfs, code
QStringList filters();
// Which of the filters (besides all) a file belongs to, by its name.
QString kindOf(const QString &name, bool folder);
bool matches(const QString &filter, const QString &name, bool folder);
// The filter as its chip and the help name it.
QString filterTitle(const QString &filter);

struct Hit {
    QString path; // absolute
    bool folder = false;
    bool project = false;
    qint64 modified = 0;
    double score = 0;
};

// The best `limit` entries for `query` under `filter`: every word in the
// path, ranked by where (the name first, its start best), then how recent,
// then how deep. `boosts` raise paths opened from Omago (relative, by how
// often).
QList<Hit> search(const Snapshot &snapshot, const QString &query, const QString &filter, int limit,
                  qint64 nowSeconds, const QHash<QString, double> &boosts = {});

// What GTK apps and file managers opened lately (recently-used.xbel),
// newest first, local files only.
struct Recent {
    QString path;
    qint64 visited = 0; // ms
    QString mimeType;
};
QList<Recent> readRecent(const QByteArray &xbel);

// The rows: a file or folder, or a project (a folder with a .git).
RootSearch::Candidate candidate(const QString &path, bool folder, const QString &home);
RootSearch::Candidate projectCandidate(const QString &path, const QString &home);
// "~/Documents" for a path under home.
QString shortPath(const QString &path, const QString &home);
// A typed path to browse ("~/Doc", "/etc/"): the folder it is in and the
// start of a name in it; nothing when the text is no path.
struct Browse {
    QString folder; // absolute
    QString name;
};
std::optional<Browse> browse(const QString &query, const QString &home);
// The entries of `browse.folder` whose name has `browse.name` in it, those
// that start with it first; hidden ones only when the name starts with a
// dot.
QList<RootSearch::Candidate> browseRows(const Browse &browse, const QString &filter, const QString &home, int limit);
// What the detail pane shows: a picture or the start of a text when there
// is one, and what is known about the file. `thumbnail` is a picture of it
// made elsewhere (a PDF's first page).
// `home` is shortened to ~.
ClipboardHistory::Detail detail(const QString &path, const QString &thumbnail = QString(), const QString &home = QString());
// The freedesktop thumbnail cache's picture of a file, if a file manager
// made one.
QString cachedThumbnail(const QString &path, const QString &cacheHome);

} // namespace Files

// The files source: the index, kept fresh, searched in the background, and
// the recently used files.
class FileIndex : public QObject {
    Q_OBJECT

public:
    // `cacheFile` is where the index is kept; `recentFile` GTK's
    // recently-used.xbel.
    FileIndex(const QString &home, const QString &cacheFile, const QString &recentFile, QObject *parent = nullptr);
    ~FileIndex() override;

    QString home() const { return m_home; }
    void setSettings(const Files::Settings &settings);
    const Files::Settings &settings() const { return m_settings; }

    // The last snapshot built or read; empty until one is.
    std::shared_ptr<const Files::Snapshot> snapshot() const { return m_snapshot; }
    bool building() const { return m_building; }
    // Builds the index again when it is older than `maxAgeMs` (on show).
    void refreshIfOlder(qint64 maxAgeMs);
    void rebuild();

    // Searches in the background; `found` follows with the hits, unless a
    // newer search was asked for meanwhile.
    void search(const QString &query, const QString &filter, int limit, const QHash<QString, double> &boosts = {});
    QList<Files::Recent> recent() const { return m_recent; }
    // The projects in the index, by path.
    QStringList projects() const { return m_projects; }

    // Waits for the background work under way, for tests.
    void wait();

    static constexpr int hotSettleMs = 300;
    // How old an index may get before a show builds it again.
    static constexpr qint64 staleMs = 15 * 60 * 1000;

signals:
    // A new snapshot, or new recent files.
    void changed();
    void found(const QString &query, const QString &filter, const QList<Files::Hit> &hits);

private:
    void setSnapshot(std::shared_ptr<const Files::Snapshot> snapshot);
    void readRecentFile();
    void watchHot();
    void updateHot();
    void runSearch();

    QString m_home;
    QString m_cacheFile;
    QString m_recentFile;
    Files::Settings m_settings;
    std::shared_ptr<const Files::Snapshot> m_snapshot;
    QStringList m_projects;
    QList<Files::Recent> m_recent;
    bool m_building = false;
    bool m_buildAgain = false;
    // A walk stops when the index is turned off or Omago quits; nothing is
    // handed back once it quits.
    std::atomic_bool m_stop{false};
    std::atomic_bool m_closing{false};
    // The search asked for last, and whether one is running.
    struct Asked {
        QString query;
        QString filter;
        int limit = 0;
        QHash<QString, double> boosts;
    };
    std::optional<Asked> m_asked;
    bool m_searching = false;
    QFileSystemWatcher m_recentWatcher;
    QFileSystemWatcher m_hotWatcher;
    QSet<QString> m_hotChanged;
    QTimer m_hotSettle;
    QThreadPool m_builder;
    QThreadPool m_searcher;
};

// Pictures of files that have none to show by themselves: a PDF's first
// page (pdftoppm) and a frame of a video (ffmpeg), made in the background
// into Omago's private cache, once per file and change. The file's path is
// in the tool's arguments, as it is in any app that opens it.
class Thumbnailer : public QObject {
    Q_OBJECT

public:
    // Kept in `cache`/thumbnails. `shared` is the freedesktop thumbnail
    // cache's folder (~/.cache), whose pictures file managers made, or empty.
    explicit Thumbnailer(const QString &cache, const QString &shared = QString(), QObject *parent = nullptr);
    ~Thumbnailer() override;

    // The picture of `path` when there is one; otherwise it is made, if a
    // tool can, and `ready` follows.
    QString thumbnail(const QString &path);
    // Where the tools are looked for, for tests ($PATH otherwise).
    void setProgramPath(const QString &path) { m_programPath = path; }
    QString folder() const { return m_folder; }

    static constexpr int Size = 512;
    static constexpr int TimeoutMs = 15000;
    static constexpr int Running = 2;

signals:
    void ready(const QString &path);

private:
    // The tool's command line for `path`, writing `out`; empty when none
    // makes a picture of it.
    QStringList command(const QString &path, const QString &out) const;
    void startNext();

    QString m_cache;
    QString m_folder;
    QString m_shared;
    QString m_programPath;
    QStringList m_queue; // the latest asked for last
    QSet<QString> m_running;
    QSet<QString> m_failed; // path and modification time
    QList<QProcess *> m_processes;
};
