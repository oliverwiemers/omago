#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

#include "bookmarks.h"
#include "demo.h"
#include "support.h"

namespace {

QStringList titles(const QList<Bookmarks::Bookmark> &bookmarks) {
    QStringList out;
    for (const Bookmarks::Bookmark &bookmark : bookmarks)
        out << bookmark.title;
    return out;
}

QStringList keys(const QList<Bookmarks::Profile> &profiles) {
    QStringList out;
    for (const Bookmarks::Profile &profile : profiles)
        out << profile.key + "=" + profile.name;
    return out;
}

int mode(const QString &path) {
    struct stat info {};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? int(info.st_mode & 0777) : -1;
}

const Bookmarks::Bookmark *byTitle(const QList<Bookmarks::Bookmark> &bookmarks, const QString &title) {
    for (const Bookmarks::Bookmark &bookmark : bookmarks)
        if (bookmark.title == title)
            return &bookmark;
    return nullptr;
}

// A Chromium Bookmarks file with the corners a reader has to get right.
QByteArray chromiumJson() {
    return Support::read(QStringLiteral(OMAGO_TESTS_DIR) + "/fixtures/chromium-bookmarks.json");
}

} // namespace

class BookmarksTests : public QObject {
    Q_OBJECT

    mode_t m_umask = 0;

private slots:
    void init() { m_umask = ::umask(022); }
    void cleanup() { ::umask(m_umask); }

    void everyBrowsersProfilesAreFound() {
        QTemporaryDir home;
        const QString config = home.path() + "/.config";
        Support::write(config + "/chromium/Default/Bookmarks", "{}");
        Support::write(config + "/chromium/Profile 2/Bookmarks", "{}");
        Support::write(config + "/chromium/Profile 10/Bookmarks", "{}");
        // A profile with no bookmarks yet has no file, and is left out.
        QDir().mkpath(config + "/chromium/Profile 3");
        Support::write(config + "/chromium/Local State",
                       "{\"profile\": {\"info_cache\": {\"Default\": {\"name\": \"Personal\"}, "
                       "\"Profile 2\": {\"name\": \"Work\"}}}}");
        Support::write(config + "/BraveSoftware/Brave-Browser/Default/Bookmarks", "{}");
        Support::write(home.path() + "/.mozilla/firefox/abcd1234.default-release/places.sqlite", "");
        Support::write(home.path() + "/.mozilla/firefox/efgh5678.dev/places.sqlite", "");
        Support::write(home.path() + "/.mozilla/firefox/profiles.ini",
                       "[Profile0]\nName=default-release\nIsRelative=1\nPath=abcd1234.default-release\n\n"
                       "[Profile1]\nName=Development\nIsRelative=1\nPath=efgh5678.dev\n");
        Support::write(config + "/zen/x1y2.Default (release)/places.sqlite", "");
        QDir().mkpath(home.path() + "/.zen/empty.profile");

        const QList<Bookmarks::Profile> found = Bookmarks::profiles(home.path(), config);
        // A browser's only profile goes without a name; Default comes first,
        // then the numbered ones in their order.
        QCOMPARE(keys(found), (QStringList{"chromium/Default=Personal", "chromium/Profile 2=Work",
                                           "chromium/Profile 10=Profile 10", "bravesoftware-brave-browser/Default=",
                                           "firefox/abcd1234.default-release=default-release",
                                           "firefox/efgh5678.dev=Development", "zen/x1y2.Default (release)="}));
        QCOMPARE(found.value(0).browser, QString("Chromium"));
        QCOMPARE(found.value(0).bookmarks(), config + "/chromium/Default/Bookmarks");
        QCOMPARE(found.value(3).browser, QString("Brave"));
        QCOMPARE(found.value(4).browser, QString("Firefox"));
        QVERIFY(found.value(4).firefox);
        QCOMPARE(found.value(4).bookmarks(), home.path() + "/.mozilla/firefox/abcd1234.default-release/places.sqlite");
        QCOMPARE(found.value(4).favicons(), home.path() + "/.mozilla/firefox/abcd1234.default-release/favicons.sqlite");
        QCOMPARE(found.value(6).browser, QString("Zen"));
    }

    void chromiumBookmarksKeepTheirFolders() {
        const Bookmarks::Profile profile{"Chromium", "chromium/Default", QString(), "/nowhere"};
        const QList<Bookmarks::Bookmark> read = Bookmarks::readChromium(chromiumJson(), profile);
        // Bookmarklets and the browser's own pages can't be opened from
        // outside it.
        QCOMPARE(titles(read), (QStringList{"Manual", "Board", "Repo", "", "Phone"}));
        QCOMPARE(read.value(0).id, QString("bookmark:chromium/Default:g-manual"));
        QCOMPARE(read.value(0).folders, QStringList());
        QCOMPARE(read.value(1).folders, QStringList{"Work"});
        QCOMPARE(read.value(2).folders, (QStringList{"Work", "Code"}));
        // Without a guid, the id.
        QCOMPARE(read.value(2).id, QString("bookmark:chromium/Default:11"));
        QCOMPARE(read.value(3).url, QString("http://plain.example.net/a"));
        QCOMPARE(read.value(4).browser, QString("Chromium"));
        QVERIFY(Bookmarks::readChromium("not json", profile).isEmpty());
    }

    void firefoxBookmarksLeaveOutRootsAndTags() {
        QTemporaryDir dir;
        Demo::writeFirefox(dir.path(), {{"Arch News", "https://archlinux.org/news/"},
                                        {"Qt Docs", "https://doc.qt.io/qt-6/", {"Reading"}},
                                        {"Deep", "https://deep.example.org/", {"Reading", "Later"}},
                                        {"Smart", "place:sort=8&maxResults=10"}});
        const Bookmarks::Profile profile{"Firefox", "firefox/demo", QString(), dir.path(), true};
        const QList<Bookmarks::Bookmark> read = Bookmarks::readFirefox(dir.path() + "/places.sqlite", profile);
        // The tag on Deep is no bookmark of its own, and a smart folder's
        // place: query is no link.
        QCOMPARE(titles(read), (QStringList{"Arch News", "Qt Docs", "Deep"}));
        QCOMPARE(byTitle(read, "Arch News")->folders, QStringList());
        QCOMPARE(byTitle(read, "Qt Docs")->folders, QStringList{"Reading"});
        QCOMPARE(byTitle(read, "Deep")->folders, (QStringList{"Reading", "Later"}));
        QVERIFY(byTitle(read, "Qt Docs")->id.startsWith("bookmark:firefox/demo:bookmark"));
        QVERIFY(Bookmarks::readFirefox(dir.path() + "/missing.sqlite", profile).isEmpty());
    }

    void hostsNameTheirIconFiles_data() {
        QTest::addColumn<QString>("url");
        QTest::addColumn<QString>("host");
        QTest::newRow("www") << "https://www.example.org/a" << "example.org";
        QTest::newRow("case") << "http://EXAMPLE.org" << "example.org";
        QTest::newRow("sub") << "https://en.wikipedia.org/wiki/Special:Search?search={query}" << "en.wikipedia.org";
        QTest::newRow("idn") << "https://bücher.de/" << "xn--bcher-kva.de";
        QTest::newRow("port") << "https://localhost:8080/x" << "localhost";
        QTest::newRow("ftp") << "ftp://files.example.org/" << "";
        QTest::newRow("script") << "javascript:alert(1)" << "";
        QTest::newRow("ipv6") << "https://[::1]/" << "";
        QTest::newRow("empty") << "" << "";
    }
    void hostsNameTheirIconFiles() {
        QFETCH(QString, url);
        QFETCH(QString, host);
        QCOMPARE(Bookmarks::hostOf(url), host);
    }

    void eachUrlIsListedOnceWithItsSitesIconKeptPrivate() {
        QTemporaryDir dir;
        const QString config = dir.path() + "/.config";
        // Three sizes of one site's icon: the one 32 pixels wide is kept.
        Demo::writeChromium(config + "/chromium/Default",
                            {{"Board", "https://board.example.com/", {"Work"}, Demo::siteIcon(Qt::red, 16), 16},
                             {"Board Again", "https://board.example.com/b", {}, Demo::siteIcon(Qt::green, 32), 32},
                             {"Board Big", "https://board.example.com/c", {}, Demo::siteIcon(Qt::blue, 64), 64},
                             {"Search", "https://search.example.net/", {}, Demo::siteIcon(Qt::gray), 32, false}});
        Demo::writeFirefox(dir.path() + "/.mozilla/firefox/demo.default",
                           {{"Board in Firefox", "https://board.example.com/"},
                            {"Docs", "https://docs.example.org/", {}, Demo::siteIcon(Qt::yellow)}});
        const QList<Bookmarks::Profile> profiles = Bookmarks::profiles(dir.path(), config);
        QCOMPARE(profiles.size(), 2);

        const QString scratch = dir.path() + "/runtime/omago";
        const QString icons = dir.path() + "/cache/favicons";
        const QByteArray places = Support::read(profiles.value(1).bookmarks());
        const Bookmarks::Snapshot snapshot = Bookmarks::read(profiles, true, {"search.example.net"}, scratch, icons);
        // The same link in two browsers is listed once, from the first.
        QCOMPARE(titles(snapshot.bookmarks), (QStringList{"Board", "Board Again", "Board Big", "Docs"}));
        QCOMPARE(snapshot.bookmarks.value(0).browser, QString("Chromium"));
        // Icons for the bookmarks' sites, from either browser, and for a
        // site asked for besides (a quicklink's).
        QCOMPARE(snapshot.icons.value("board.example.com"), icons + "/board.example.com.png");
        QCOMPARE(QImage(icons + "/board.example.com.png").width(), 32);
        QCOMPARE(QImage(icons + "/board.example.com.png").pixelColor(2, 16), QColor(Qt::green));
        QVERIFY(snapshot.icons.contains("docs.example.org"));
        QVERIFY(snapshot.icons.contains("search.example.net"));
        QCOMPARE(snapshot.icons.size(), 3);
        // Kept private, and the copies are gone; the browser's own file is
        // as it was.
        QCOMPARE(mode(icons), 0700);
        QCOMPARE(mode(icons + "/docs.example.org.png"), 0600);
        QCOMPARE(mode(scratch), 0700);
        QCOMPARE(QDir(scratch).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList());
        QCOMPARE(Support::read(profiles.value(1).bookmarks()), places);

        // With bookmarks off only the icons asked for are read.
        const Bookmarks::Snapshot icon = Bookmarks::read(profiles, false, {"search.example.net"}, scratch, icons);
        QVERIFY(icon.bookmarks.isEmpty());
        QCOMPARE(icon.icons.keys(), QStringList{"search.example.net"});
    }

    void firefoxsLogIsReadWhileTheBrowserHoldsIt() {
        QTemporaryDir dir;
        const QString profile = dir.path() + "/.mozilla/firefox/demo.default";
        Demo::writeFirefox(profile, {{"Old", "https://old.example.org/"}});
        // A running Firefox has the newest bookmarks in its log, not yet in
        // the file.
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "browser");
            db.setDatabaseName(profile + "/places.sqlite");
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("PRAGMA journal_mode=WAL"));
            QVERIFY(query.exec("PRAGMA wal_autocheckpoint=0"));
            QVERIFY(query.exec("INSERT INTO moz_places(id, url, title) VALUES (100, 'https://new.example.org/', 'New')"));
            QVERIFY(query.exec("INSERT INTO moz_bookmarks(type, fk, parent, position, title, guid) "
                               "VALUES (1, 100, 3, 9, 'New', 'newbookmark_')"));
            QVERIFY(QFileInfo(profile + "/places.sqlite-wal").size() > 0);

            const Bookmarks::Snapshot snapshot =
                Bookmarks::read(Bookmarks::profiles(dir.path(), dir.path() + "/.config"), true, {}, dir.path() + "/scratch",
                                dir.path() + "/icons");
            QCOMPARE(titles(snapshot.bookmarks), (QStringList{"Old", "New"}));
            query.finish();
            db.close();
        }
        QSqlDatabase::removeDatabase("browser");
    }

    void aBookmarkIsARowThatOpensItsLink() {
        const Bookmarks::Bookmark bookmark{"bookmark:firefox/x:g1", "Qt Docs", "https://www.doc.qt.io/qt-6/",
                                           {"Reading", "Later"}, "Firefox", "Work"};
        const RootSearch::Candidate c = Bookmarks::candidate(bookmark, "/cache/favicons/doc.qt.io.png");
        QCOMPARE(c.id, bookmark.id);
        QCOMPARE(c.kind, QString("bookmark"));
        // Ranked as files are, below apps and commands.
        QCOMPARE(c.type, QString("file"));
        QCOMPARE(c.title, QString("Qt Docs"));
        QCOMPARE(c.subtitle, QString("doc.qt.io/qt-6/"));
        QCOMPARE(c.keywords, (QStringList{"Reading", "Later", "doc.qt.io"}));
        QCOMPARE(c.typeLabel, QString("Firefox Bookmark"));
        QCOMPARE(c.origin, QString("Firefox (Work)"));
        QCOMPARE(c.detail, QString("Reading › Later"));
        QCOMPARE(c.icon, QString("/cache/favicons/doc.qt.io.png"));
        QCOMPARE(c.url, bookmark.url);
        QVERIFY(c.when == RootSearch::When::Searching);
        // One without a title shows its link.
        QCOMPARE(Bookmarks::candidate({"bookmark:x:y", QString(), "https://example.org/", {}, "Chromium", QString()}).title,
                 QString("example.org"));
        const QList<RootSearch::Action> actions = RootSearch::actionsFor(c);
        QCOMPARE(actions.value(0).id, QString("open"));
        QCOMPARE(actions.value(0).title, QString("Open in Browser"));
        QCOMPARE(actions.value(1).id, QString("open-private"));
        QCOMPARE(actions.value(3).id, QString("copy"));
    }

    void theSourceReadsAgainOnlyWhenAFileChanged() {
        QTemporaryDir dir;
        const QString config = dir.path() + "/.config";
        Demo::writeChromium(config + "/chromium/Default", {{"First", "https://first.example.org/"}});
        BookmarkSource source(dir.path(), config, dir.path() + "/runtime/omago", dir.path() + "/cache/favicons");
        QSignalSpy changed(&source, &BookmarkSource::changed);
        source.refresh();
        QVERIFY(source.loading());
        QVERIFY(changed.wait());
        QCOMPARE(titles(source.bookmarks()), QStringList{"First"});

        // Nothing changed: nothing is read.
        source.refresh();
        QVERIFY(!source.loading());

        // A changed file is read again, in the background.
        Demo::writeChromium(config + "/chromium/Default",
                            {{"First", "https://first.example.org/"}, {"Second", "https://second.example.org/"}});
        {
            QFile file(config + "/chromium/Default/Bookmarks");
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(5), QFileDevice::FileModificationTime));
        }
        source.refresh();
        QVERIFY(changed.wait());
        QCOMPARE(titles(source.bookmarks()), (QStringList{"First", "Second"}));
        QCOMPARE(source.icon("https://second.example.org/x"), QString());

        // Turned off, it lists none.
        source.setEnabled(false);
        QVERIFY(source.bookmarks().isEmpty());
        source.wait();
        QVERIFY(source.bookmarks().isEmpty());
        QVERIFY(!source.enabled());
    }
};

QTEST_MAIN(BookmarksTests)
#include "bookmarks_tests.moc"
