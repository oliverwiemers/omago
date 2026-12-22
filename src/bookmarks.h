#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include "rootsearch.h"

// Browser bookmarks, read where the browsers keep them and never changed:
// the Bookmarks file of every Chromium-family profile, and places.sqlite of
// every Firefox, Zen and LibreWolf profile, read from a private copy since
// the browser holds it locked. Their icons come from the browsers' own
// favicon caches, so no site is asked for one.
namespace Bookmarks {

struct Profile {
    QString browser;   // as shown: Chromium, Firefox
    QString key;       // chromium/Default, firefox/abcd1234.default-release
    QString name;      // the profile's own name; empty for a browser's only profile
    QString directory;
    bool firefox = false;
    // The files read: Bookmarks or places.sqlite, and the favicon cache.
    QString bookmarks() const;
    QString favicons() const;
};

struct Bookmark {
    QString id; // bookmark:<profile key>:<the browser's guid>
    QString title;
    QString url;
    QStringList folders; // outermost first, the browser's own roots left out
    QString browser;
    QString profile;
};

extern const QString Prefix;

// The profiles on this machine: Chromium's under `configHome`, Firefox's
// and its forks' under `home` and `configHome`.
QList<Profile> profiles(const QString &home, const QString &configHome);
QList<Bookmark> readChromium(const QByteArray &json, const Profile &profile);
// From a copy of places.sqlite, which may be changed while it is read.
QList<Bookmark> readFirefox(const QString &database, const Profile &profile);
// The host a site's icon is kept under: example.org for
// https://www.example.org/a; empty for a link that isn't to the web.
QString hostOf(const QString &url);
// The best icon for each of `hosts` in a profile's favicon cache (a copy),
// as the image's bytes.
QHash<QString, QByteArray> icons(const QString &database, bool firefox, const QSet<QString> &hosts);

RootSearch::Candidate candidate(const Bookmark &bookmark, const QString &icon = QString());

// Everything read from the profiles in one go, off the GUI thread: the
// bookmarks (unless `withBookmarks` is false), each URL once from the first
// profile that has it, and an icon file in `iconFolder` for each of their
// hosts and `extraHosts` one was found for.
struct Snapshot {
    QList<Bookmark> bookmarks;
    QHash<QString, QString> icons; // host -> file
};
Snapshot read(const QList<Profile> &profiles, bool withBookmarks, const QSet<QString> &extraHosts,
              const QString &scratch, const QString &iconFolder);

} // namespace Bookmarks

// The bookmarks of every profile, read again when Omago is shown and one of
// their files changed since.
class BookmarkSource : public QObject {
    Q_OBJECT

public:
    // `scratch` is a private folder for the database copies (in the runtime
    // directory), `iconFolder` where the icons are kept (in the cache).
    BookmarkSource(const QString &home, const QString &configHome, const QString &scratch, const QString &iconFolder,
                   QObject *parent = nullptr);
    ~BookmarkSource() override;

    const QList<Bookmarks::Bookmark> &bookmarks() const { return m_bookmarks; }
    // The icon file for a site, for bookmarks and quicklinks alike.
    QString icon(const QString &url) const;
    // Sites whose icons are wanted besides the bookmarks' (quicklinks').
    void setExtraHosts(const QSet<QString> &hosts);
    void setEnabled(bool enabled);
    bool enabled() const { return m_enabled; }
    // Looks for changed files, and reads them again in the background if
    // any did; `changed` follows.
    void refresh();
    bool loading() const { return m_loading; }
    // Waits for a read under way, for tests.
    void wait();

signals:
    void changed();

private:
    QHash<QString, QDateTime> stamps(const QList<Bookmarks::Profile> &profiles) const;

    QString m_home;
    QString m_configHome;
    QString m_scratch;
    QString m_iconFolder;
    QSet<QString> m_extraHosts;
    bool m_enabled = true;
    bool m_loading = false;
    bool m_again = false;
    QHash<QString, QDateTime> m_stamps;
    QList<Bookmarks::Bookmark> m_bookmarks;
    QHash<QString, QString> m_icons;
    // One reader at a time, waited for before the source goes.
    QThreadPool m_pool;
};
