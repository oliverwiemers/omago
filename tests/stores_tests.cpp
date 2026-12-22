#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>
#include <unistd.h>

#include "jsonstore.h"
#include "paths.h"
#include "stores.h"
#include "support.h"

namespace {

mode_t modeOf(const QString &path) {
    struct stat info {};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? (info.st_mode & 07777) : mode_t(-1);
}

QString octal(mode_t mode) { return QString::number(mode, 8); }

QJsonObject readJson(const QString &path) { return QJsonDocument::fromJson(Support::read(path)).object(); }

} // namespace

// Omago's own files: where they are, that nobody else can read them, and
// that a file Omago can't understand is never overwritten.
class StoresTests : public QObject {
    Q_OBJECT

    mode_t m_umask = 0;

private slots:
    // The desktop's usual umask, under which a careless write is world-readable.
    void init() { m_umask = ::umask(022); }
    void cleanup() { ::umask(m_umask); }

    void pathsFollowAbsoluteXdgVariablesOnly() {
        QTemporaryDir dir;
        qputenv("XDG_CONFIG_HOME", (dir.path() + "/c").toUtf8());
        qputenv("XDG_DATA_HOME", (dir.path() + "/d").toUtf8());
        qputenv("XDG_CACHE_HOME", "relative/cache");
        const Paths paths = Paths::standard();
        QCOMPARE(paths.config, dir.path() + "/c/omago");
        QCOMPARE(paths.configFile(), dir.path() + "/c/omago/config.toml");
        QCOMPARE(paths.data, dir.path() + "/d/omago");
        QCOMPARE(paths.database(), dir.path() + "/d/omago/db");
        QCOMPARE(paths.cache, QDir::homePath() + "/.cache/omago");
        for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
            qunsetenv(name);
        // What Omago learns never lands among what the user writes.
        const Paths fallback = Paths::standard();
        QCOMPARE(fallback.config, QDir::homePath() + "/.config/omago");
        QCOMPARE(fallback.data, QDir::homePath() + "/.local/share/omago");
        QVERIFY(!fallback.data.startsWith(fallback.config));
    }

    void aFirstWriteIsPrivateFromTheStart() {
        QTemporaryDir dir;
        const Paths paths = Paths::under(dir.path() + "/home");
        {
            JsonStore store(paths.data, paths.database() + "/frecency.json", 1);
            QVERIFY(!QFileInfo::exists(paths.data));
            store.setData(QJsonObject{{"items", QJsonObject{{"app:firefox", QJsonObject{{"anchor", 1.5}}}}}});
            // Gathered for a moment, not written on every change.
            QVERIFY(!QFileInfo::exists(store.path()));
            QTRY_VERIFY(QFileInfo::exists(store.path()));
            QVERIFY(store.problem().isEmpty());
        }
        QCOMPARE(octal(modeOf(paths.data)), QString("700"));
        QCOMPARE(octal(modeOf(paths.database())), QString("700"));
        QCOMPARE(octal(modeOf(paths.database() + "/frecency.json")), QString("600"));
        // The folders above Omago's own are the desktop's business.
        QCOMPARE(octal(modeOf(dir.path() + "/home")), QString("755"));

        const QJsonObject written = readJson(paths.database() + "/frecency.json");
        QCOMPARE(written.value("schemaVersion").toInt(), 1);
        QVERIFY(written.value("schemaHistory").isArray());
        QCOMPARE(written.value("items").toObject().value("app:firefox").toObject().value("anchor").toDouble(), 1.5);
        // Pretty, with a newline at the end, so a diff of it reads.
        const QByteArray raw = Support::read(paths.database() + "/frecency.json");
        QVERIFY(raw.endsWith("}\n"));
        QVERIFY(raw.contains("\n    "));
    }

    void modesAreTightenedAndNeverLoosened() {
        QTemporaryDir dir;
        const QString data = dir.path() + "/omago";
        QVERIFY(QDir().mkpath(data + "/db"));
        QVERIFY(::chmod(QFile::encodeName(data).constData(), 0755) == 0);
        // A folder the user made stricter than Omago would stays so.
        QVERIFY(::chmod(QFile::encodeName(data + "/db").constData(), 0711) == 0);
        QVERIFY(Support::write(data + "/db/calculator.json", "{\"schemaVersion\": 1, \"history\": []}\n"));
        QVERIFY(::chmod(QFile::encodeName(data + "/db/calculator.json").constData(), 0664) == 0);

        JsonStore store(data, data + "/db/calculator.json", 1);
        QCOMPARE(store.data().value("history").toArray().size(), 0);
        store.setData(QJsonObject{{"history", QJsonArray{QJsonObject{{"query", "2+2"}}}}});
        QVERIFY(store.flush());
        QCOMPARE(octal(modeOf(data)), QString("700"));
        QCOMPARE(octal(modeOf(data + "/db")), QString("700"));
        QCOMPARE(octal(modeOf(data + "/db/calculator.json")), QString("600"));

        QVERIFY(::chmod(QFile::encodeName(data + "/db").constData(), 0500) == 0);
        QVERIFY(Private::makeDirectory(data, data + "/db"));
        QCOMPARE(octal(modeOf(data + "/db")), QString("500"));
        QVERIFY(::chmod(QFile::encodeName(data + "/db").constData(), 0700) == 0);
    }

    void privateHelpersStayInsideTheirRoot() {
        QTemporaryDir dir;
        QString error;
        QVERIFY(!Private::makeDirectory(dir.path() + "/omago", dir.path() + "/elsewhere", &error));
        QVERIFY(error.contains("not inside"));
        QVERIFY(!QFileInfo::exists(dir.path() + "/elsewhere"));
        QVERIFY(Private::makeFile(dir.path() + "/made"));
        QCOMPARE(octal(modeOf(dir.path() + "/made")), QString("600"));
        QCOMPARE(Support::read(dir.path() + "/made"), QByteArray());
    }

    void anEmptyFileIsAnEmptyStore() {
        // What a file made ahead of its first write holds.
        QTemporaryDir dir;
        QVERIFY(Private::makeFile(dir.path() + "/emoji.json"));
        JsonStore store(dir.path(), dir.path() + "/emoji.json", 1);
        QVERIFY(!store.readOnly());
        QVERIFY(store.problem().isEmpty());
        QVERIFY(store.data().isEmpty());
    }

    void aFileThatDoesNotParseIsLeftAlone() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/frecency.json";
        const QByteArray broken = "{\n  \"schemaVersion\": 1,\n  \"items\": {,\n}\n";
        QVERIFY(Support::write(path, broken));
        JsonStore store(dir.path(), path, 1);
        QVERIFY(store.readOnly());
        QVERIFY2(store.problem().startsWith("frecency.json line 3:"), qPrintable(store.problem()));
        store.setData(QJsonObject{{"items", QJsonObject()}});
        QVERIFY(!store.flush());
        QCOMPARE(Support::read(path), broken);
    }

    void aFileFromANewerOmagoIsOnlyRead() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/clipboard.json";
        const QByteArray newer = "{\"schemaVersion\": 7, \"entries\": [{\"id\": \"a\"}], \"newThing\": true}\n";
        QVERIFY(Support::write(path, newer));
        JsonStore store(dir.path(), path, 1);
        QVERIFY(store.readOnly());
        QVERIFY(store.problem().contains("newer Omago"));
        // What it can make out is still there to read.
        QCOMPARE(store.data().value("entries").toArray().size(), 1);
        store.setData(QJsonObject{{"entries", QJsonArray()}});
        QTest::qWait(JsonStore::writeDelayMs + 100);
        QCOMPARE(Support::read(path), newer);
    }

    void anUnreadableFileIsLeftAlone() {
        if (::geteuid() == 0)
            QSKIP("root reads any file");
        QTemporaryDir dir;
        const QString path = dir.path() + "/frecency.json";
        QVERIFY(Support::write(path, "{\"schemaVersion\": 1, \"items\": {}}\n"));
        QVERIFY(::chmod(QFile::encodeName(path).constData(), 0) == 0);
        JsonStore store(dir.path(), path, 1);
        QVERIFY(store.readOnly());
        QVERIFY(store.problem().contains("can't be read"));
        store.setData(QJsonObject{{"items", QJsonObject{{"x", 1}}}});
        QVERIFY(!store.flush());
        QVERIFY(::chmod(QFile::encodeName(path).constData(), 0600) == 0);
        QCOMPARE(Support::read(path), QByteArray("{\"schemaVersion\": 1, \"items\": {}}\n"));
    }

    void anOlderSchemaIsMigratedAndRemembered() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/frecency.json";
        QVERIFY(Support::write(path, "{\"schemaVersion\": 1, \"scores\": {\"app:foot\": 3}}\n"));
        JsonStore store(dir.path(), path, 2, [](const QJsonObject &old, int from) {
            QJsonObject now;
            if (from == 1)
                now.insert("items", old.value("scores"));
            return now;
        });
        QVERIFY(!store.readOnly());
        QCOMPARE(store.data().value("items").toObject().value("app:foot").toInt(), 3);
        QVERIFY(store.flush());
        const QJsonObject written = readJson(path);
        QCOMPARE(written.value("schemaVersion").toInt(), 2);
        const QJsonObject step = written.value("schemaHistory").toArray().last().toObject();
        QCOMPARE(step.value("from").toInt(), 1);
        QCOMPARE(step.value("to").toInt(), 2);
        QVERIFY(!written.contains("scores"));
    }

    void whatWaitsIsWrittenWhenTheStoreGoes() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/db/emoji.json";
        {
            JsonStore store(dir.path(), path, 1);
            store.setData(QJsonObject{{"pinned", QJsonArray{"🌊"}}});
        }
        QCOMPARE(readJson(path).value("pinned").toArray().first().toString(), QString("🌊"));
    }

    void commandSettingsLiveInTheConfigFolderInOmacastsShape() {
        QTemporaryDir dir;
        const Paths paths = Paths::under(dir.path());
        {
            CommandStore store(paths.config);
            store.update("app:chromium", [](RootSearch::Settings &s) { s.alias = "ff"; });
            store.update("app:signal-desktop", [](RootSearch::Settings &s) { s.enabled = false; });
            store.setFavoriteOrders({{"omarchy:system.lock", 0}});
            store.update("app:chromium", [](RootSearch::Settings &s) { s.alias = "ch"; });
            QVERIFY(store.flush());
        }
        const QString path = paths.config + "/commands.json";
        QCOMPARE(octal(modeOf(path)), QString("600"));
        QCOMPARE(octal(modeOf(paths.config)), QString("700"));
        const QJsonObject commands = readJson(path).value("commands").toObject();
        QCOMPARE(commands.value("app:chromium").toObject(), (QJsonObject{{"alias", "ch"}}));
        QCOMPARE(commands.value("app:signal-desktop").toObject(), (QJsonObject{{"enabled", false}}));
        QCOMPARE(commands.value("omarchy:system.lock").toObject(), (QJsonObject{{"favoriteOrder", 0}}));
        CommandStore again(paths.config);
        QCOMPARE(again.settings("app:chromium").alias, QString("ch"));
        QVERIFY(!again.settings("app:signal-desktop").enabled);
        QCOMPARE(again.settings("omarchy:system.lock").favoriteOrder, std::optional<int>(0));
        // Taking everything away drops the command.
        again.update("app:chromium", [](RootSearch::Settings &s) { s.alias.clear(); });
        again.setFavoriteOrders({{"omarchy:system.lock", std::nullopt}});
        QVERIFY(!again.commands().contains("app:chromium"));
        QVERIFY(!again.commands().contains("omarchy:system.lock"));
    }

    void aHandEditToCommandsIsReadAgain() {
        QTemporaryDir dir;
        const QString config = dir.path() + "/config";
        Support::write(config + "/commands.json", R"({"schemaVersion": 1, "commands": {}})");
        CommandStore store(config);
        QSignalSpy changed(&store, &CommandStore::changed);
        Support::write(config + "/commands.json", R"({"schemaVersion": 1, "commands": {"app:foot": {"alias": "T"}}})");
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 3000);
        QCOMPARE(store.settings("app:foot").alias, QString("t"));
    }

    void visitsAndQueriesAreLearnedInTheDataFolder() {
        QTemporaryDir dir;
        const Paths paths = Paths::under(dir.path());
        const qint64 now = 1'800'000'000'000;
        {
            FrecencyStore store(paths.data);
            store.recordVisit("app:firefox", " web ", now);
            store.recordVisit("app:firefox", "fire", now + 1000);
            store.recordVisit("app:foot", "", now + 2000);
            QVERIFY(store.flush());
        }
        const QString path = paths.database() + "/frecency.json";
        QCOMPARE(octal(modeOf(path)), QString("600"));
        const QJsonObject data = readJson(path);
        QCOMPARE(data.value("searchHistory").toArray(), (QJsonArray{"fire", "web"}));
        const QJsonObject firefox = data.value("items").toObject().value("app:firefox").toObject();
        QCOMPARE(firefox.value("openedAt").toDouble(), double(now + 1000));
        QCOMPARE(firefox.value("searchTerms").toArray().size(), 2);
        FrecencyStore again(paths.data);
        QCOMPARE(again.searchHistory(), (QStringList{"fire", "web"}));
        QVERIFY(Frecency::score(again.items().value("app:firefox").anchor, double(now) / 1000) > 100);
        again.reset("app:firefox");
        QVERIFY(!again.items().contains("app:firefox"));
        QVERIFY(again.items().contains("app:foot"));
    }

    void theSearchHistoryKeepsTwentyDistinctQueries() {
        QStringList history;
        for (int i = 0; i < 25; ++i)
            history = FrecencyStore::pushSearchHistory(history, QString::number(i));
        QCOMPARE(history.size(), 20);
        QCOMPARE(history.first(), QString("24"));
        history = FrecencyStore::pushSearchHistory(history, " 10 ");
        QCOMPARE(history.first(), QString("10"));
        QCOMPARE(history.count("10"), 1);
        QCOMPARE(FrecencyStore::pushSearchHistory(history, "  "), history);
    }

    void calculationsAreKeptNewestFirstInOmacastsShape() {
        QTemporaryDir dir;
        const Paths paths = Paths::under(dir.path());
        const qint64 now = 1'800'000'000'000;
        {
            CalculatorStore store(paths.data);
            QSignalSpy changed(&store, &CalculatorStore::changed);
            store.save({{}, "2+2", "4", "4", "math", 0}, now);
            store.save({{}, "10 km in mi", "6.2137 mi", "6.2137 mi", "conversion", 0}, now + 1000);
            // The same question again moves to the top, once.
            store.save({{}, "2+2", "4", "4", "math", 0}, now + 2000);
            QCOMPARE(changed.count(), 3);
            QCOMPARE(store.history().size(), 2);
            QCOMPARE(store.history().first().query, QString("2+2"));
            QCOMPARE(store.history().first().createdAt, now + 2000);
            QVERIFY(store.flush());
        }
        const QString path = paths.database() + "/calculator.json";
        QCOMPARE(octal(modeOf(path)), QString("600"));
        const QJsonObject data = readJson(path);
        QCOMPARE(data.value("schemaVersion").toInt(), 1);
        const QJsonArray history = data.value("history").toArray();
        QCOMPARE(history.size(), 2);
        const QJsonObject first = history.first().toObject();
        QCOMPARE(first.value("id").toString(), QString::number(now + 2000));
        QCOMPARE(first.value("query").toString(), QString("2+2"));
        QCOMPARE(first.value("result").toString(), QString("4"));
        QCOMPARE(first.value("copy").toString(), QString("4"));
        QCOMPARE(first.value("kind").toString(), QString("math"));
        QCOMPARE(first.value("createdAt").toDouble(), double(now + 2000));

        CalculatorStore again(paths.data);
        QCOMPARE(again.history().size(), 2);
        const QString older = again.history().last().id;
        QVERIFY(again.entry(older));
        QVERIFY(again.remove(older));
        QVERIFY(!again.remove(older));
        QCOMPARE(again.history().size(), 1);
        again.clear();
        QVERIFY(again.history().isEmpty());
    }

    void calculationsOlderThanNinetyDaysGo() {
        QList<Calculator::HistoryEntry> history;
        const qint64 now = 1'800'000'000'000;
        history = Calculator::pushHistory(history, {"1", "1+1", "2", "2", "math", 0}, now - Calculator::HistoryMaxAgeMs);
        history = Calculator::pushHistory(history, {"2", "2+2", "4", "4", "math", 0}, now);
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().query, QString("2+2"));
    }
};

QTEST_GUILESS_MAIN(StoresTests)
#include "stores_tests.moc"
