#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>
#include <unistd.h>

#include "clipboardhistory.h"
#include "clipboardstore.h"
#include "clipboardwatcher.h"
#include "support.h"

using namespace ClipboardHistory;

namespace {

constexpr qint64 Day = 86400000;
const qint64 now = QDateTime(QDate(2026, 11, 4), QTime(15, 0)).toMSecsSinceEpoch();

Observation text(const QString &t, const QString &hash = QString()) {
    Observation o;
    o.type = "text";
    o.text = t;
    o.hash = hash.isEmpty() ? t : hash;
    o.bytes = t.size();
    o.source = Source{"com.mitchellh.ghostty", "Ghostty"};
    return o;
}

QStringList ids(const QList<Entry> &entries) {
    QStringList out;
    for (const Entry &e : entries)
        out << e.id;
    return out;
}

mode_t modeOf(const QString &path) {
    struct stat info {};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? (info.st_mode & 07777) : mode_t(-1);
}

} // namespace

// omacast's ClipboardHistory.js cases (tests/clipboard-history.test.js),
// then the store on disk and the watcher.
class ClipboardTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates)); }

    void categorizesLikeRaycast() {
        QCOMPARE(categorize(text("hello world")), QStringList{"text"});
        QCOMPARE(categorize(text("https://omarchy.org/x?y=1")), QStringList{"link"});
        QCOMPARE(categorize(text("mailto:a@b.co")), (QStringList{"link", "email"}));
        QCOMPARE(categorize(text("#1e1e2e")), QStringList{"color"});
        QCOMPARE(categorize(text("rgb(255, 0, 10)")), QStringList{"color"});
        QCOMPARE(categorize(text("file:///home/u/a%20b.png")), (QStringList{"file", "image"}));
        QCOMPARE(categorize(text("file:///a\nfile:///b")), QStringList{"file"});
        QCOMPARE(categorize(text("see https://x.org")), QStringList{"text"});
        Observation image;
        image.type = "image";
        image.hash = "h";
        QCOMPARE(categorize(image), QStringList{"image"});
        QCOMPARE(colorHex("#abc"), QString("#aabbcc"));
        QCOMPARE(colorHex("rgba(0,0,0,0.5)"), QString("#00000080"));
        QCOMPARE(colorHex("rgb(300,0,0)"), QString());
        QCOMPARE(filePaths("file:///home/u/a%20b.png"), QStringList{"/home/u/a b.png"});
    }

    void dedupesByHashAndSelfCopiesDontCount() {
        Added r = add({}, text("a"), now - 2000, "1");
        r = add(r.entries, text("b"), now - 1000, "2");
        r = add(r.entries, text("a"), now, "3");
        QCOMPARE(r.added, false);
        QCOMPARE(r.entries.size(), 2);
        QCOMPARE(r.entries[0].id, QString("1"));
        QCOMPARE(r.entries[0].copyCount, 2);
        QCOMPARE(r.entries[0].createdAt, now - 2000);
        Observation firefox = text("b");
        firefox.source = Source{"firefox", "Firefox"};
        r = add(r.entries, firefox, now + 1, "4", true);
        QCOMPARE(r.entries[0].id, QString("2"));
        QCOMPARE(r.entries[0].copyCount, 1);
        QCOMPARE(r.entries[0].source->name, QString("Ghostty"));
        QVERIFY(!add(r.entries, text("  \n"), now, "5").entry);
    }

    void pruneKeepsPinnedEntriesAndHonoursRetentionAndTheCap() {
        Entry old = *add({}, text("old"), now - 8 * Day, "o").entry;
        old.path = "/c/old.txt";
        Entry pinned = old;
        pinned.id = "p";
        pinned.hash = "p";
        pinned.pinned = 0;
        pinned.path = "/c/shared.png";
        Entry fresh = *add({}, text("new"), now, "n").entry;
        fresh.path = "/c/shared.png";
        const Pruned r = prune({fresh, old, pinned}, now, "P1W");
        QCOMPARE(ids(r.entries), (QStringList{"n", "p"}));
        QCOMPARE(orphanedPaths(r.removed, r.entries), QStringList{"/c/old.txt"});
        QCOMPARE(prune({old}, now, "unlimited").entries.size(), 1);
        QList<Entry> many;
        for (int i = 0; i < MaxEntries + 5; ++i) {
            Entry e = fresh;
            e.id = QString::number(i);
            many << e;
        }
        QCOMPARE(prune(many, now, "unlimited").entries.size(), MaxEntries);
    }

    void titlesDetailAndIgnoredApps() {
        const Entry e = *add({}, text("two words"), now, "1").entry;
        const Detail d = detail(e);
        QCOMPARE(d.text, QString("two words"));
        QCOMPARE(d.info.value(0), qMakePair(QString("Source"), QString("Ghostty")));
        QCOMPARE(d.info.value(1), qMakePair(QString("Content type"), QString("Text")));
        QCOMPARE(d.info.value(2), qMakePair(QString("Characters"), QString("9")));
        QCOMPARE(d.info.value(3), qMakePair(QString("Words"), QString("2")));
        QCOMPARE(detail(*add({}, text("#ff0000"), now, "3").entry).color, QString("#ff0000"));
        QCOMPARE(title(*add({}, text("file:///x/y.txt"), now, "4").entry), QString("y.txt"));
        QCOMPARE(title(*add({}, text("file:///x/y.txt\nfile:///x/z.txt"), now, "5").entry), QString("2 Files"));
        QVERIFY(isIgnoredSource(Source{"org.keepassxc.KeePassXC", "KeePassXC"}, {"org.keepassxc.keepassxc"}));
        QVERIFY(!isIgnoredSource(std::nullopt, {"x"}));
    }

    void matchesSearchTheTextAndTheSourceWithinItsType() {
        const Entry note = *add({}, text("yesterday note"), now, "y").entry;
        const Entry link = *add({}, text("https://a.org"), now, "l").entry;
        QVERIFY(matches(note, "note", "all"));
        QVERIFY(matches(note, "ghostty", "all"));
        QVERIFY(!matches(note, "note", "link"));
        QVERIFY(matches(link, QString(), "link"));
        QVERIFY(!matches(link, "zzz", "all"));
    }

    void entriesRoundTripThroughJson() {
        Entry e = *add({}, text("https://a.org"), now, "1").entry;
        e.pinned = 2;
        const auto back = fromJson(toJson(e));
        QVERIFY(back);
        QCOMPARE(back->id, e.id);
        QCOMPARE(back->categories, e.categories);
        QCOMPARE(*back->pinned, 2);
        QCOMPARE(back->source->appId, QString("com.mitchellh.ghostty"));
        // omacast's entries, which have the same shape.
        const QJsonObject omacast = QJsonDocument::fromJson(
            R"({"id":"m1","type":"image","path":"/x/a.png","mime":"image/png","hash":"h","bytes":10,
                "categories":["image"],"source":null,"copyCount":3,"createdAt":5,"updatedAt":6,"pinned":null})").object();
        const auto image = fromJson(omacast);
        QVERIFY(image);
        QCOMPARE(image->copyCount, 3);
        QVERIFY(!image->pinned);
        QVERIFY(!image->source);
        QVERIFY(!fromJson(QJsonObject{{"id", "x"}, {"type", "image"}, {"hash", "h"}}));
    }

    void theCaptureScriptsLinesAreObservations() {
        const auto t = parseObservation(R"({"type":"text","text":"hi","mime":"text/plain","hash":"ab","bytes":2})");
        QVERIFY(t);
        QCOMPARE(t->text, QString("hi"));
        QVERIFY(!parseObservation("not json"));
        QVERIFY(!parseObservation(R"({"type":"image","hash":"ab"})"));
    }

    void theStoreIsPrivateAndKeepsEntriesNewestFirst() {
        QTemporaryDir dir;
        const mode_t before = ::umask(022);
        {
            ClipboardStore store(dir.path());
            QCOMPARE(modeOf(store.directory()), mode_t(0700));
            QSignalSpy changed(&store, &ClipboardStore::changed);
            QVERIFY(store.record(text("first"), now - 1000));
            QVERIFY(store.record(text("second"), now));
            QCOMPARE(changed.size(), 2);
            QCOMPARE(store.entries().value(0).text, QString("second"));
            QVERIFY(store.flush());
            QCOMPARE(modeOf(store.path()), mode_t(0600));
        }
        ::umask(before);
        ClipboardStore again(dir.path());
        QCOMPARE(again.entries().size(), 2);
        QCOMPARE(QJsonDocument::fromJson(Support::read(again.path())).object().value("schemaVersion").toInt(), 1);
    }

    void theSelectionAtStartAndOmagosOwnCopiesDontCount() {
        QTemporaryDir dir;
        ClipboardStore store(dir.path());
        QVERIFY(store.record(text("a"), now - 2000));
        Observation initial = text("a");
        initial.initial = true;
        QVERIFY(!store.record(initial, now));
        QCOMPARE(store.entries().value(0).copyCount, 1);

        store.record(text("b"), now - 1000);
        store.markSelf("a", now);
        QVERIFY(store.record(text("a"), now + 100));
        QCOMPARE(store.entries().value(0).text, QString("a"));
        QCOMPARE(store.entries().value(0).copyCount, 1);
        // Later than five seconds it is a copy like any other.
        QVERIFY(store.record(text("a"), now + ClipboardStore::SelfCopyMs + 200));
        QCOMPARE(store.entries().value(0).copyCount, 2);
    }

    void anIgnoredAppsCopyIsLeftOutWithItsFile() {
        QTemporaryDir dir;
        ClipboardStore store(dir.path());
        const QString file = store.directory() + "/abc.png";
        Support::write(file, "png");
        Observation image;
        image.type = "image";
        image.path = file;
        image.hash = "abc";
        image.mime = "image/png";
        image.source = Source{"org.keepassxc.KeePassXC", "KeePassXC"};
        QVERIFY(!store.record(image, now, {"org.keepassxc.keepassxc"}));
        QVERIFY(store.entries().isEmpty());
        QVERIFY(!QFile::exists(file));
    }

    void pinsDeletesAndRetentionTakeTheirFilesAlong() {
        QTemporaryDir dir;
        ClipboardStore store(dir.path());
        const QString file = store.directory() + "/old.png";
        Support::write(file, "png");
        Observation image;
        image.type = "image";
        image.path = file;
        image.hash = "old";
        store.record(image, now - 8 * Day);
        store.record(text("keep"), now - 8 * Day);
        const QString keep = store.entries().value(0).id;
        store.setPinned(keep, true, now - 8 * Day);
        QCOMPARE(*store.entry(keep)->pinned, 0);

        store.prune(now);
        QCOMPARE(store.entries().size(), 1);
        QVERIFY(!QFile::exists(file));

        // A file outside the folder is never deleted.
        const QString outside = dir.path() + "/elsewhere.png";
        Support::write(outside, "png");
        Observation stray = image;
        stray.path = outside;
        stray.hash = "stray";
        store.record(stray, now);
        QVERIFY(store.remove(store.entries().value(0).id, now));
        QVERIFY(QFile::exists(outside));

        store.record(text("gone"), now);
        QCOMPARE(store.clearUnpinned(now), 1);
        QCOMPARE(ids(store.entries()), QStringList{keep});
    }

    void aStoreFromANewerOmagoIsLeftAlone() {
        QTemporaryDir dir;
        Support::write(dir.path() + "/db/clipboard.json", R"({"schemaVersion": 9, "entries": []})");
        ClipboardStore store(dir.path());
        QVERIFY(store.readOnly());
        QVERIFY(!store.record(text("a"), now));
        QCOMPARE(Support::read(dir.path() + "/db/clipboard.json"), QByteArray(R"({"schemaVersion": 9, "entries": []})"));
    }

    void mergedEntriesAreAddedOnceInOrder() {
        QTemporaryDir dir;
        ClipboardStore store(dir.path());
        store.record(text("mine"), now);
        Entry older = *add({}, text("older"), now - Day, "x").entry;
        Entry same = *add({}, text("mine"), now - Day, "y").entry;
        QCOMPARE(store.merge({older, same}, now), 1);
        QCOMPARE(store.entries().size(), 2);
        QCOMPARE(store.entries().value(1).text, QString("older"));
    }

    void theWatcherReportsEachLineAndMarksTheFirst() {
        QTemporaryDir dir;
        const QString script = dir.path() + "/watch";
        Support::write(script, "#!/bin/sh\n"
                               "echo '{\"type\":\"text\",\"text\":\"one\",\"hash\":\"1\",\"bytes\":3}'\n"
                               "echo 'garbage'\n"
                               "echo '{\"type\":\"text\",\"text\":\"two\",\"hash\":\"2\",\"bytes\":3}'\n"
                               "exec sleep 30\n");
        QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        ClipboardWatcher watcher(dir.path(), {script});
        QSignalSpy captured(&watcher, &ClipboardWatcher::captured);
        watcher.setEnabled(true);
        QTRY_COMPARE(captured.size(), 2);
        const auto first = captured[0][0].value<Observation>();
        const auto second = captured[1][0].value<Observation>();
        QCOMPARE(first.text, QString("one"));
        QVERIFY(first.initial);
        QVERIFY(!second.initial);
        watcher.setEnabled(false);
        QVERIFY(!watcher.running());
    }

    void aWatcherThatEndsIsStartedAgainAndOneThatKeepsEndingStops() {
        QTemporaryDir dir;
        const QString counter = dir.path() + "/count";
        const QString script = dir.path() + "/watch";
        Support::write(script, ("#!/bin/sh\necho x >> '" + counter + "'\n").toUtf8());
        QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        ClipboardWatcher watcher(dir.path(), {script});
        watcher.setRestartDelay(10);
        QSignalSpy failed(&watcher, &ClipboardWatcher::failed);
        watcher.setEnabled(true);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(Support::read(counter).count('\n'), 5);
        QVERIFY(!watcher.enabled());
    }

    void aMissingWlPasteSaysSo() {
        QTemporaryDir dir;
        ClipboardWatcher watcher(dir.path(), {dir.path() + "/no-such-program"});
        QSignalSpy failed(&watcher, &ClipboardWatcher::failed);
        watcher.setEnabled(true);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed[0][0].toString().contains("could not be started"));
    }

    // The capture script itself, against a stand-in wl-paste that offers
    // `types` and hands out `payload`.
    static QByteArray capture(const QString &folder, const QByteArray &types, const QByteArray &payload,
                              const QByteArray &state = "data") {
        const QString bin = folder + "/bin";
        Support::write(bin + "/wl-paste", "#!/bin/bash\n"
                                          "if [[ $1 == --list-types ]]; then printf '%s' \"$TYPES\"; exit 0; fi\n"
                                          "printf '%s' \"$PAYLOAD\"\n");
        QFile::setPermissions(bin + "/wl-paste", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QFile script(":/clipboard-capture.sh");
        if (!script.open(QIODevice::ReadOnly))
            return "no script";
        QDir().mkpath(folder + "/clipboard");
        QProcess bash;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("PATH", bin + ":" + env.value("PATH"));
        env.insert("TYPES", QString::fromUtf8(types));
        env.insert("PAYLOAD", QString::fromUtf8(payload));
        env.insert("CLIPBOARD_STATE", QString::fromUtf8(state));
        bash.setProcessEnvironment(env);
        bash.start("bash", {"-c", QString::fromUtf8(script.readAll()), "omago-clipboard", folder + "/clipboard"});
        bash.write(payload);
        bash.closeWriteChannel();
        bash.waitForFinished(10000);
        return bash.readAllStandardOutput();
    }

    void theCaptureScriptReportsTextFilesAndImages() {
        QTemporaryDir dir;
        auto observed = [](const QByteArray &line) { return parseObservation(line.trimmed()).value_or(Observation{}); };

        const Observation plain = observed(capture(dir.path(), "text/plain;charset=utf-8\nTEXT", "hello \"world\""));
        QCOMPARE(plain.type, QString("text"));
        QCOMPARE(plain.text, QString("hello \"world\""));
        QCOMPARE(plain.mime, QString("text/plain"));
        QCOMPARE(plain.hash.size(), 32);
        QVERIFY(plain.path.isEmpty());

        const Observation files = observed(capture(dir.path(), "text/uri-list\ntext/plain", "file:///home/u/a.png"));
        QCOMPARE(files.mime, QString("text/uri-list"));

        const Observation image = observed(capture(dir.path(), "image/png\ntext/html", "PNGDATA"));
        QCOMPARE(image.type, QString("image"));
        QCOMPARE(image.path, dir.path() + "/clipboard/" + image.hash + ".png");
        QCOMPARE(Support::read(image.path), QByteArray("PNGDATA"));
        QCOMPARE(modeOf(image.path), mode_t(0600));

        const QByteArray long_(40000, 'x');
        const Observation longText = observed(capture(dir.path(), "text/plain", long_));
        QCOMPARE(longText.bytes, qint64(40000));
        QCOMPARE(longText.text.size(), InlineTextLimit);
        QCOMPARE(Support::read(longText.path), long_);
    }

    void theCaptureScriptLeavesPasswordsAlone() {
        QTemporaryDir dir;
        QCOMPARE(capture(dir.path(), "text/plain\nx-kde-passwordManagerHint", "secret"), QByteArray());
        QCOMPARE(capture(dir.path(), "text/plain", "secret", "sensitive"), QByteArray());
        QCOMPARE(QDir(dir.path() + "/clipboard").entryList(QDir::Files | QDir::Hidden), QStringList());
    }

    void theRealCommandKeepsTheScriptOffTheCopiesPath() {
        ClipboardWatcher watcher("/run/x");
        const QStringList command = watcher.command();
        QCOMPARE(command.mid(0, 7), (QStringList{"setpriv", "--pdeathsig", "TERM", "wl-paste", "--watch", "bash", "-c"}));
        QVERIFY(command.value(7).contains("x-kde-passwordManagerHint"));
        QCOMPARE(command.mid(8), (QStringList{"omago-clipboard", "/run/x"}));
    }
};

QTEST_GUILESS_MAIN(ClipboardTests)
#include "clipboard_tests.moc"
