#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

#include "files.h"
#include "support.h"

namespace {

// A made-up home folder.
void populate(const QString &home) {
    Support::write(home + "/Documents/Taxes/report-2026.pdf", "%PDF");
    Support::write(home + "/Documents/reports/summary.txt", "Sales went up.\nCosts went down.\n");
    Support::write(home + "/Downloads/report.pdf", "%PDF");
    Support::write(home + "/Downloads/old/inside.txt", "x");
    Support::write(home + "/Work/omago/.git/HEAD", "ref: refs/heads/main\n");
    Support::write(home + "/Work/omago/src/reporter.cpp", "int main() {}\n");
    Support::write(home + "/Work/omago/node_modules/left-pad/index.js", "x");
    Support::write(home + "/.config/app/settings.ini", "x");
    Support::write(home + "/Pictures/Über uns.png", "x");
    QFile::link(home + "/Documents", home + "/Linked");
    mkfifo(QFile::encodeName(home + "/pipe").constData(), 0600);
}

QStringList relative(const Files::Snapshot &snapshot) {
    QStringList out;
    for (const Files::Item &item : snapshot.items)
        out << QString::fromUtf8(snapshot.relative(item)) + ((item.flags & Files::Folder) ? "/" : "")
                   + ((item.flags & Files::Project) ? "*" : "");
    out.sort();
    return out;
}

QStringList titles(const QList<Files::Hit> &hits, const QString &home) {
    QStringList out;
    for (const Files::Hit &hit : hits)
        out << QDir(home).relativeFilePath(hit.path);
    return out;
}

const char *xbel =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<xbel version=\"1.0\" xmlns:bookmark=\"http://www.freedesktop.org/standards/desktop-bookmarks\"\n"
    "      xmlns:mime=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
    "  <bookmark href=\"file:///home/ada/Documents/My%20File.txt\" added=\"2026-12-01T10:00:00.000000Z\"\n"
    "            modified=\"2026-12-01T10:00:00.000000Z\" visited=\"2026-12-03T09:00:00.000000Z\">\n"
    "    <info><metadata owner=\"http://freedesktop.org\">\n"
    "      <mime:mime-type type=\"text/plain\"/>\n"
    "      <bookmark:applications><bookmark:application name=\"Plain\" exec=\"plain %u\" modified=\"2026-12-03T09:00:00Z\" count=\"2\"/></bookmark:applications>\n"
    "    </metadata></info>\n"
    "  </bookmark>\n"
    "  <bookmark href=\"https://example.com/page\" added=\"2026-12-05T10:00:00Z\" modified=\"2026-12-05T10:00:00Z\" visited=\"2026-12-05T10:00:00Z\"/>\n"
    "  <bookmark href=\"file:///home/ada/Pictures/cat.png\" added=\"2026-12-04T10:00:00Z\" modified=\"2026-12-04T10:00:00Z\" visited=\"2026-12-02T10:00:00Z\">\n"
    "    <info><metadata owner=\"http://freedesktop.org\"><mime:mime-type type=\"image/png\"/></metadata></info>\n"
    "  </bookmark>\n"
    "</xbel>\n";

} // namespace

class FilesTests : public QObject {
    Q_OBJECT

private slots:
    void theWalkLeavesOutHiddenIgnoredAndOddEntries() {
        QTemporaryDir dir;
        populate(dir.path());
        const Files::Snapshot snapshot = Files::walk(dir.path(), Files::Settings());
        QCOMPARE(snapshot.home, dir.path());
        QCOMPARE(relative(snapshot), (QStringList{
                                         "Documents/",
                                         "Documents/Taxes/",
                                         "Documents/Taxes/report-2026.pdf",
                                         "Documents/reports/",
                                         "Documents/reports/summary.txt",
                                         "Downloads/",
                                         "Downloads/old/",
                                         "Downloads/old/inside.txt",
                                         "Downloads/report.pdf",
                                         // A link is listed, never followed.
                                         "Linked",
                                         "Pictures/",
                                         "Pictures/Über uns.png",
                                         "Work/",
                                         "Work/omago/*",
                                         "Work/omago/src/",
                                         "Work/omago/src/reporter.cpp",
                                     }));
        // Hidden entries when asked for, but never what is inside a .git.
        Files::Settings hidden;
        hidden.hidden = true;
        hidden.ignore.clear();
        const QStringList all = relative(Files::walk(dir.path(), hidden));
        QVERIFY(all.contains(".config/app/settings.ini"));
        QVERIFY(all.contains("Work/omago/node_modules/left-pad/index.js"));
        QVERIFY(!all.join(' ').contains(".git"));
    }

    void searchRanksTheNameFirst() {
        QTemporaryDir dir;
        populate(dir.path());
        const Files::Snapshot snapshot = Files::walk(dir.path(), Files::Settings());
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        QCOMPARE(titles(Files::search(snapshot, "report", "all", 10, now), dir.path()),
                 (QStringList{"Downloads/report.pdf", "Documents/reports", "Documents/Taxes/report-2026.pdf",
                              "Work/omago/src/reporter.cpp", "Documents/reports/summary.txt"}));
        // Every word, anywhere in the path.
        QCOMPARE(titles(Files::search(snapshot, "tax REPORT", "all", 10, now), dir.path()),
                 QStringList{"Documents/Taxes/report-2026.pdf"});
        QCOMPARE(titles(Files::search(snapshot, "report", "pdfs", 10, now), dir.path()),
                 (QStringList{"Downloads/report.pdf", "Documents/Taxes/report-2026.pdf"}));
        QCOMPARE(titles(Files::search(snapshot, "report", "folders", 10, now), dir.path()), QStringList{"Documents/reports"});
        QCOMPARE(titles(Files::search(snapshot, "report", "code", 10, now), dir.path()),
                 QStringList{"Work/omago/src/reporter.cpp"});
        QCOMPARE(titles(Files::search(snapshot, "report", "all", 2, now), dir.path()).size(), 2);
        QVERIFY(Files::search(snapshot, "   ", "all", 10, now).isEmpty());
        QVERIFY(Files::search(snapshot, "nothing-like-it", "all", 10, now).isEmpty());
        // Beyond ASCII, case still doesn't count.
        QCOMPARE(titles(Files::search(snapshot, "über", "all", 10, now), dir.path()), QStringList{"Pictures/Über uns.png"});
        // A project, and what was opened from Omago before.
        const QList<Files::Hit> project = Files::search(snapshot, "omago", "all", 10, now);
        QCOMPARE(QDir(dir.path()).relativeFilePath(project.value(0).path), QString("Work/omago"));
        QVERIFY(project.value(0).project && project.value(0).folder);
        QCOMPARE(titles(Files::search(snapshot, "report", "all", 1, now, {{"Documents/reports/summary.txt", 40}}), dir.path()),
                 QStringList{"Documents/reports/summary.txt"});
    }

    void aHotFolderIsReadAgainByItself() {
        QTemporaryDir dir;
        populate(dir.path());
        const Files::Snapshot before = Files::walk(dir.path(), Files::Settings());
        Support::write(dir.path() + "/Downloads/new.zip", "PK");
        QVERIFY(QDir(dir.path() + "/Downloads/old").removeRecursively());
        QVERIFY(QFile::remove(dir.path() + "/Downloads/report.pdf"));
        const Files::Snapshot after = Files::withFolder(before, "Downloads", Files::Settings());
        QStringList expected = relative(before);
        expected.removeAll("Downloads/old/");
        expected.removeAll("Downloads/old/inside.txt");
        expected.removeAll("Downloads/report.pdf");
        expected << "Downloads/new.zip";
        expected.sort();
        QCOMPARE(relative(after), expected);
        QCOMPARE(after.builtAt, before.builtAt);
    }

    void theIndexIsKeptAndReadBack() {
        QTemporaryDir dir;
        populate(dir.path());
        const Files::Snapshot snapshot = Files::walk(dir.path(), Files::Settings());
        const QByteArray data = Files::serialize(snapshot);
        const auto read = Files::deserialize(data, dir.path());
        QVERIFY(read);
        QCOMPARE(relative(*read), relative(snapshot));
        QCOMPARE(read->builtAt, snapshot.builtAt);
        QCOMPARE(read->items.value(3).modified, snapshot.items.value(3).modified);
        // Another home's, a cut one or another format: nothing.
        QVERIFY(!Files::deserialize(data, dir.path() + "/other"));
        QVERIFY(!Files::deserialize(data.left(data.size() - 3), dir.path()));
        QVERIFY(!Files::deserialize("not an index", dir.path()));
    }

    void recentFilesAreReadNewestFirst() {
        const QList<Files::Recent> recent = Files::readRecent(xbel);
        QCOMPARE(recent.size(), 2);
        QCOMPARE(recent[0].path, QString("/home/ada/Pictures/cat.png"));
        QCOMPARE(recent[0].mimeType, QString("image/png"));
        QCOMPARE(recent[1].path, QString("/home/ada/Documents/My File.txt"));
        QCOMPARE(recent[1].visited, QDateTime::fromString("2026-12-03T09:00:00Z", Qt::ISODate).toMSecsSinceEpoch());
        QCOMPARE(recent[1].mimeType, QString("text/plain"));
        QVERIFY(Files::readRecent("<xbel><bookmark").isEmpty());
    }

    void rowsAndKinds() {
        const RootSearch::Candidate file = Files::candidate("/home/ada/Documents/report.pdf", false, "/home/ada");
        QCOMPARE(file.id, QString("file:/home/ada/Documents/report.pdf"));
        QCOMPARE(file.kind, QString("file"));
        QCOMPARE(file.type, QString("file"));
        QCOMPARE(file.title, QString("report.pdf"));
        QCOMPARE(file.subtitle, QString("~/Documents"));
        QCOMPARE(file.icon, QString("application-pdf|x-office-document"));
        QCOMPARE(file.target, QString("/home/ada/Documents/report.pdf"));
        const RootSearch::Candidate folder = Files::candidate("/home/ada/Documents", true, "/home/ada");
        QCOMPARE(folder.kind, QString("folder"));
        QCOMPARE(folder.subtitle, QString("~"));
        QCOMPARE(folder.icon, QString("folder"));
        const RootSearch::Candidate project = Files::projectCandidate("/home/ada/Work/omago", "/home/ada");
        QCOMPARE(project.id, QString("project:/home/ada/Work/omago"));
        QCOMPARE(project.kind, QString("project"));
        QCOMPARE(project.title, QString("omago"));
        QCOMPARE(project.subtitle, QString("~/Work"));
        QCOMPARE(Files::shortPath("/srv/data", "/home/ada"), QString("/srv/data"));
        QCOMPARE(Files::shortPath("/home/adam/x", "/home/ada"), QString("/home/adam/x"));

        QCOMPARE(Files::kindOf("a.PDF", false), QString("pdfs"));
        QCOMPARE(Files::kindOf("cat.jpeg", false), QString("images"));
        QCOMPARE(Files::kindOf("song.flac", false), QString("media"));
        QCOMPARE(Files::kindOf("notes.md", false), QString("documents"));
        QCOMPARE(Files::kindOf("main.rs", false), QString("code"));
        QCOMPARE(Files::kindOf("x.pdf", true), QString("folders"));
        QCOMPARE(Files::kindOf("README", false), QString());
        QCOMPARE(Files::filters().first(), QString("all"));
    }

    void theDetailShowsTheFile() {
        QTemporaryDir dir;
        populate(dir.path());
        const ClipboardHistory::Detail text = Files::detail(dir.path() + "/Documents/reports/summary.txt");
        QCOMPARE(text.category, QString("text"));
        QCOMPARE(text.text, QString("Sales went up.\nCosts went down.\n"));
        QCOMPARE(text.info.value(0), qMakePair(QString("Name"), QString("summary.txt")));
        QCOMPARE(text.info.value(2).first, QString("Size"));
        QCOMPARE(text.info.value(4), qMakePair(QString("Where"), dir.path() + "/Documents/reports"));

        Support::write(dir.path() + "/binary.txt", QByteArray("a\0b", 3));
        QCOMPARE(Files::detail(dir.path() + "/binary.txt").category, QString("file"));
        const ClipboardHistory::Detail picture = Files::detail(dir.path() + "/Pictures/Über uns.png");
        QCOMPARE(picture.category, QString("image"));
        QCOMPARE(picture.image, dir.path() + "/Pictures/Über uns.png");
        const ClipboardHistory::Detail pdf = Files::detail(dir.path() + "/Downloads/report.pdf", "/tmp/first-page.png");
        QCOMPARE(pdf.image, QString("/tmp/first-page.png"));
        const ClipboardHistory::Detail folder = Files::detail(dir.path() + "/Documents");
        QCOMPARE(folder.category, QString("folder"));
        QCOMPARE(folder.info.value(1), qMakePair(QString("Kind"), QString("Folder")));
        QCOMPARE(folder.info.value(2), qMakePair(QString("Items"), QString("2")));
    }

    void aFileManagersThumbnailIsFound() {
        QTemporaryDir dir;
        // md5("file:///home/ada/My%20Film.mkv")
        const QByteArray uri = "file:///home/ada/My%20Film.mkv";
        const QString name = QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex() + ".png";
        QCOMPARE(Files::cachedThumbnail("/home/ada/My Film.mkv", dir.path()), QString());
        Support::write(dir.path() + "/thumbnails/large/" + name, "png");
        QCOMPARE(Files::cachedThumbnail("/home/ada/My Film.mkv", dir.path()), dir.path() + "/thumbnails/large/" + name);
    }

    void theIndexIsBuiltKeptPrivateAndSearched() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home";
        populate(home);
        const QString cache = dir.path() + "/cache/omago/files.idx";
        const QString recent = dir.path() + "/data/recently-used.xbel";
        Support::write(recent, xbel);
        FileIndex index(home, cache, recent);
        index.wait();
        QVERIFY(index.snapshot());
        QCOMPARE(index.projects(), QStringList{home + "/Work/omago"});
        QCOMPARE(index.recent().size(), 2);
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
                                          | QFile::WriteOther | QFile::ExeOther;
        QCOMPARE(QFile::permissions(cache) & others, QFile::Permissions());
        QCOMPARE(QFile::permissions(dir.path() + "/cache/omago") & others, QFile::Permissions());

        QSignalSpy found(&index, &FileIndex::found);
        index.search("report", "pdfs", 10);
        index.wait();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0][0].toString(), QString("report"));
        QCOMPARE(found[0][2].value<QList<Files::Hit>>().size(), 2);

        // A new download is there without waiting for the next build.
        QSignalSpy changed(&index, &FileIndex::changed);
        Support::write(home + "/Downloads/report-final.pdf", "%PDF");
        QTRY_VERIFY(!changed.isEmpty());
        index.wait();
        QTRY_COMPARE(found.size(), 2);
        QCOMPARE(found[1][2].value<QList<Files::Hit>>().size(), 3);

        // Read back at once by the next daemon, without walking again.
        const qint64 built = index.snapshot()->builtAt;
        FileIndex next(home, cache, recent);
        next.wait();
        QVERIFY(next.snapshot());
        QCOMPARE(next.snapshot()->builtAt, built);

        // Turned off: nothing kept.
        Files::Settings off;
        off.enabled = false;
        index.setSettings(off);
        QVERIFY(!index.snapshot());
        QVERIFY(!QFile::exists(cache));
        index.search("report", "all", 10);
        QCOMPARE(found.last()[2].value<QList<Files::Hit>>().size(), 0);
    }

    void aTypedPathListsItsFolder() {
        QCOMPARE(Files::browse("report", "/home/ada"), std::nullopt);
        const auto docs = Files::browse(" ~/Documents/Rep ", "/home/ada");
        QVERIFY(docs);
        QCOMPARE(docs->folder, QString("/home/ada/Documents"));
        QCOMPARE(docs->name, QString("Rep"));
        QCOMPARE(Files::browse("~", "/home/ada")->folder, QString("/home/ada"));
        QCOMPARE(Files::browse("/etc", "/home/ada")->folder, QString("/"));
        QCOMPARE(Files::browse("/etc", "/home/ada")->name, QString("etc"));

        QTemporaryDir dir;
        const QString home = dir.path();
        populate(home);
        auto listed = [&](const QString &query, const QString &filter = "all") {
            QStringList out;
            for (const RootSearch::Candidate &row : Files::browseRows(*Files::browse(query, home), filter, home, 10))
                out << row.title;
            return out;
        };
        QCOMPARE(listed("~/Documents/"), (QStringList{"reports", "Taxes"}));
        QCOMPARE(listed("~/Downloads/r"), (QStringList{"report.pdf"}));
        // Hidden only when asked for with a dot.
        QVERIFY(!listed("~/").contains(".config"));
        QCOMPARE(listed("~/.con"), QStringList{".config"});
        QVERIFY(listed("~/", "folders").contains("Downloads"));
        QVERIFY(!listed("~/", "folders").contains("pipe"));
    }

    void pdfsAndVideosGetAPictureMadeOnce() {
        QTemporaryDir dir;
        const QString bin = dir.path() + "/bin";
        // A pdftoppm that writes a picture where it is asked to; an ffmpeg
        // that fails.
        Support::write(bin + "/pdftoppm", "#!/bin/sh\nfor last; do :; done\necho \"$@\" >> \"" + (dir.path() + "/calls").toUtf8()
                                           + "\"\nprintf png > \"$last.png\"\n");
        Support::makeExecutable(bin + "/pdftoppm");
        Support::write(bin + "/ffmpeg", "#!/bin/sh\nexit 1\n");
        Support::makeExecutable(bin + "/ffmpeg");
        const QString pdf = dir.path() + "/home/My Report.pdf";
        Support::write(pdf, "%PDF-1.4\n");
        const QString video = dir.path() + "/home/clip.mp4";
        Support::write(video, QByteArray("\x00\x00\x00\x18" "ftypmp42", 12));
        Thumbnailer thumbnails(dir.path() + "/cache");
        thumbnails.setProgramPath(bin);
        QSignalSpy ready(&thumbnails, &Thumbnailer::ready);
        QCOMPARE(thumbnails.thumbnail(pdf), QString());
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready[0][0].toString(), pdf);
        const QString made = thumbnails.thumbnail(pdf);
        QVERIFY(made.startsWith(dir.path() + "/cache/thumbnails/"));
        QCOMPARE(Support::read(made), QByteArray("png"));
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
                                          | QFile::WriteOther | QFile::ExeOther;
        QCOMPARE(QFile::permissions(made) & others, QFile::Permissions());
        QCOMPARE(QFile::permissions(dir.path() + "/cache/thumbnails") & others, QFile::Permissions());
        QVERIFY(Support::read(dir.path() + "/calls").contains("-singlefile -f 1 -l 1 -scale-to 512 " + pdf.toUtf8()));
        // Made once; one that failed isn't tried again until it changes.
        QCOMPARE(thumbnails.thumbnail(pdf), made);
        QCOMPARE(thumbnails.thumbnail(video), QString());
        QTest::qWait(200);
        QCOMPARE(ready.size(), 1);
        QCOMPARE(thumbnails.thumbnail(video), QString());
        QTest::qWait(100);
        QCOMPARE(ready.size(), 1);
        // A text file has no tool, and no picture.
        Support::write(dir.path() + "/home/notes.txt", "hi\n");
        QCOMPARE(thumbnails.thumbnail(dir.path() + "/home/notes.txt"), QString());
        // Without the tools there is nothing to make.
        Thumbnailer none(dir.path() + "/cache2");
        none.setProgramPath(dir.path() + "/nowhere");
        QCOMPARE(none.thumbnail(video), QString());
        QVERIFY(!QFileInfo::exists(dir.path() + "/cache2/thumbnails"));
    }

    void recentFilesAreFollowed() {
        QTemporaryDir dir;
        const QString recent = dir.path() + "/recently-used.xbel";
        FileIndex index(dir.path() + "/home", dir.path() + "/files.idx", recent);
        index.wait();
        QVERIFY(index.recent().isEmpty());
        QSignalSpy changed(&index, &FileIndex::changed);
        Support::write(recent + ".tmp", xbel);
        QVERIFY(QFile::rename(recent + ".tmp", recent));
        QTRY_COMPARE(index.recent().size(), 2);
    }
};

QTEST_GUILESS_MAIN(FilesTests)
#include "files_tests.moc"
