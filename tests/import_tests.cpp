#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>

#include "clipboardstore.h"
#include "emojistore.h"
#include "importer.h"
#include "stores.h"
#include "support.h"

namespace {

constexpr qint64 Day = 86400000;
const qint64 now = QDateTime(QDate(2026, 11, 4), QTime(15, 0)).toMSecsSinceEpoch();

void document(const QString &folder, const QString &name, QJsonObject data, int version = 1) {
    data.insert("schemaVersion", version);
    QVERIFY(Support::write(folder + "/db/" + name, QJsonDocument(data).toJson()));
}

QJsonObject visit(qint64 atMs, double anchor, const QString &term = QString()) {
    QJsonArray terms;
    if (!term.isEmpty())
        terms << QJsonObject{{"term", term}, {"at", double(atMs)}};
    return QJsonObject{{"anchor", anchor}, {"openedAt", double(atMs)}, {"searchTerms", terms}};
}

ClipboardHistory::Entry entry(const QString &id, const QString &type, const QString &hash, qint64 atMs,
                              const QString &text = QString(), const QString &path = QString()) {
    ClipboardHistory::Entry e;
    e.id = id;
    e.type = type;
    e.text = text;
    e.path = path;
    e.mime = type == "image" ? "image/png" : "text/plain";
    e.hash = hash;
    e.categories = {type};
    e.createdAt = atMs;
    e.updatedAt = atMs;
    return e;
}

int mode(const QString &path) {
    struct stat info{};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? int(info.st_mode & 0777) : -1;
}

} // namespace

// omacast's five stores, as it writes them, imported into Omago's.
class ImportTests : public QObject {
    Q_OBJECT

private slots:
    void omacastsSettingsAndWhatItLearnedAreAddedToOmagos() {
        QTemporaryDir home;
        const QString omacast = home.path() + "/omacast";
        const QString config = home.path() + "/config", data = home.path() + "/data";

        // What Omago has already, which stays.
        CommandStore commands(config);
        commands.update("app:omacalc", [](RootSearch::Settings &s) { s.favoriteOrder = 0; });
        commands.update("app:mine", [](RootSearch::Settings &s) { s.alias = "tt"; });
        commands.update("app:foot", [](RootSearch::Settings &s) { s.alias = "ft"; });
        FrecencyStore frecency(data);
        frecency.recordVisit("app:foot", "fo", now - 60000);
        CalculatorStore calculator(data);
        calculator.save({"10", "1+1", "2", "2", "math", now - Day}, now - Day);
        ClipboardStore clipboard(data);
        clipboard.merge({entry("mine", "text", "known", now - 60000, "known")}, now);
        EmojiStore emoji(data, Support::emojiKeywords(home.path()));
        emoji.setPinned(QString::fromUtf8("🌊"), true);

        // omacast's.
        document(omacast, "settings.json",
                 QJsonObject{{"general", QJsonObject{{"windowMode", "compact"}}},
                             {"commands", QJsonObject{{"app:firefox", QJsonObject{{"alias", "FF"}, {"favoriteOrder", 1}}},
                                                      {"app:foot", QJsonObject{{"alias", "f"}, {"favoriteOrder", 0}}},
                                                      {"builtin:switch-theme", QJsonObject{{"enabled", false}}},
                                                      {"app:taken", QJsonObject{{"alias", "tt"}}}}}});
        const double nowSec = double(now) / 1000;
        document(omacast, "frecency.json",
                 QJsonObject{{"items", QJsonObject{{"app:firefox", visit(now - Day, nowSec + 1e6, "fi")},
                                                   {"app:foot", visit(now - 2 * Day, 10)}}},
                             {"searchHistory", QJsonArray{"fire", "fo"}}});
        document(omacast, "calculator.json",
                 QJsonObject{{"history", QJsonArray{CalculatorStore::toJson({"1", "2+2", "4", "4", "math", now - 2 * Day}),
                                                    CalculatorStore::toJson({"10", "1+1", "2", "2", "math", now - 3 * Day}),
                                                    CalculatorStore::toJson({"3", "old", "1", "1", "math", now - 100 * Day})}}});
        QVERIFY(Support::write(omacast + "/clipboard/abc.png", "made-up picture"));
        QVERIFY(Support::write(home.path() + "/elsewhere.png", "not omacast's"));
        document(omacast, "clipboard.json",
                 QJsonObject{{"entries", QJsonArray{
                     ClipboardHistory::toJson(entry("a", "text", "hello", now - 3600000, "hello")),
                     ClipboardHistory::toJson(entry("b", "image", "abc", now - 7200000, QString(), omacast + "/clipboard/abc.png")),
                     ClipboardHistory::toJson(entry("c", "image", "gone", now - 7200000, QString(), omacast + "/clipboard/gone.png")),
                     ClipboardHistory::toJson(entry("d", "image", "out", now - 7200000, QString(), home.path() + "/elsewhere.png")),
                     ClipboardHistory::toJson(entry("e", "text", "known", now - 7200000, "known")),
                 }}});
        document(omacast, "emoji.json",
                 QJsonObject{{"items", QJsonObject{{QString::fromUtf8("🔥"), visit(now - Day, nowSec + 5e5)}}},
                             {"pinned", QJsonArray{QString::fromUtf8("🔥"), QString::fromUtf8("🌊")}},
                             {"skinTone", "dark"}});

        const Import::Report report =
            Import::omacast(omacast, {&commands, &frecency, &calculator, &clipboard, &emoji}, now);
        QVERIFY(report.found);

        // Aliases where Omago has none and nobody else has it, favourites
        // after Omago's in omacast's order, a disabled command.
        QCOMPARE(report.commands, 3);
        QCOMPARE(commands.settings("app:firefox").alias, QString("ff"));
        QCOMPARE(commands.settings("app:foot").alias, QString("ft"));
        QCOMPARE(commands.settings("app:foot").favoriteOrder, std::optional<int>(1));
        QCOMPARE(commands.settings("app:firefox").favoriteOrder, std::optional<int>(2));
        QVERIFY(!commands.settings("builtin:switch-theme").enabled);
        QVERIFY(commands.settings("app:taken").alias.isEmpty());

        // A score Omago doesn't have comes over; a lower one doesn't.
        QCOMPARE(report.visits, 1);
        QCOMPARE(frecency.items().value("app:firefox").searchTerms.value(0).term, QString("fi"));
        QVERIFY(frecency.items().value("app:foot").anchor.value() > 10);
        QCOMPARE(frecency.searchHistory(), QStringList({"fo", "fire"}));

        // Calculations not saved yet, within the history's 90 days.
        QCOMPARE(report.calculations, 1);
        QCOMPARE(calculator.history().size(), 2);
        QCOMPARE(calculator.history().value(0).query, QString("1+1"));
        QCOMPARE(calculator.history().value(1).query, QString("2+2"));

        // Copies Omago hasn't seen, with their files copied into its own
        // folder, privately; a missing file or one from elsewhere stays out.
        QCOMPARE(report.clipboard, 2);
        QCOMPARE(clipboard.entries().size(), 3);
        const auto picture = clipboard.entry("b");
        QVERIFY(picture.has_value());
        QCOMPARE(picture->path, clipboard.directory() + "/abc.png");
        QCOMPARE(Support::read(picture->path), QByteArray("made-up picture"));
        QCOMPARE(mode(picture->path), 0600);
        QVERIFY(!QFile::exists(clipboard.directory() + "/elsewhere.png"));
        QVERIFY(report.problems.contains("2 clipboard entries were left out: their files are missing"));
        QVERIFY(QFile::exists(omacast + "/clipboard/abc.png")); // omacast's own stay

        // Emoji: the use, the pin after Omago's, and the tone.
        QCOMPARE(report.emoji, 2);
        QCOMPARE(emoji.pinned(), QStringList({QString::fromUtf8("🌊"), QString::fromUtf8("🔥")}));
        QCOMPARE(emoji.tone(), QString("dark"));

        // Everything is on disk once it says so, and again changes nothing.
        QVERIFY(QJsonDocument::fromJson(Support::read(config + "/commands.json")).object().value("commands").toObject().contains("app:firefox"));
        const QString summary = Import::summary(report, omacast);
        QVERIFY(summary.startsWith("Imported from " + omacast + ":"));
        QVERIFY(summary.contains("  3 command settings"));
        QVERIFY(summary.contains("Note: 2 clipboard entries were left out"));
        const Import::Report again =
            Import::omacast(omacast, {&commands, &frecency, &calculator, &clipboard, &emoji}, now);
        QCOMPARE(again.commands, 0);
        QCOMPARE(again.visits, 0);
        QCOMPARE(again.calculations, 0);
        QCOMPARE(again.clipboard, 0);
        QCOMPARE(again.emoji, 0);
    }

    void anEmptyFolderOrANewerSchemaImportsNothing() {
        QTemporaryDir home;
        CommandStore commands(home.path() + "/config");
        Import::Report report = Import::omacast(home.path() + "/nothing", {&commands}, now);
        QVERIFY(!report.found);
        QCOMPARE(Import::summary(report, "/x"), QString("There is nothing of omacast's in /x"));

        document(home.path() + "/omacast", "settings.json",
                 QJsonObject{{"commands", QJsonObject{{"app:firefox", QJsonObject{{"alias", "ff"}}}}}}, 2);
        QVERIFY(Support::write(home.path() + "/omacast/db/frecency.json", "{ not json"));
        report = Import::omacast(home.path() + "/omacast", {&commands}, now);
        QVERIFY(report.found);
        QCOMPARE(report.commands, 0);
        QVERIFY(report.problems.contains("settings.json is from a newer omacast"));
        QVERIFY(report.problems.value(1).startsWith("frecency.json is not valid JSON"));
        QVERIFY(commands.settings("app:firefox").alias.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ImportTests)
#include "import_tests.moc"
