#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

#include "support.h"
#include "transfer.h"
#include "yaml.h"

namespace {

QString fixture(const QString &name) {
    return QStringLiteral(OMAGO_TESTS_DIR) + "/fixtures/" + name;
}

const Snippets::Snippet *byKeyword(const QList<Snippets::Snippet> &snippets, const QString &keyword) {
    for (const Snippets::Snippet &snippet : snippets)
        if (snippet.keyword == keyword)
            return &snippet;
    return nullptr;
}

QString textOf(const QList<Snippets::Snippet> &snippets, const QString &keyword) {
    const Snippets::Snippet *snippet = byKeyword(snippets, keyword);
    return snippet ? snippet->text : QStringLiteral("<missing %1>").arg(keyword);
}

int mode(const QString &path) {
    struct stat info {};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? int(info.st_mode & 0777) : -1;
}

} // namespace

class TransferTests : public QObject {
    Q_OBJECT

    mode_t m_umask = 0;

private slots:
    void init() { m_umask = ::umask(022); }
    void cleanup() { ::umask(m_umask); }

    void yamlReadsWhatEspansoFilesHold() {
        QString error;
        const QVariantMap top = Yaml::read(QString::fromUtf8(Support::read(fixture("espanso/base.yml"))), &error).toMap();
        QCOMPARE(error, QString());
        const QVariantList matches = top.value("matches").toList();
        QCOMPARE(matches.size(), 12);
        QCOMPARE(matches[0].toMap().value("trigger").toString(), QString(":espanso"));
        QCOMPARE(matches[0].toMap().value("replace").toString(), QString("Hi there!"));
        // Single quotes, a literal block keeping its last line break, and
        // a # that is text there.
        QCOMPARE(matches[1].toMap().value("trigger").toString(), QString(":sig"));
        QCOMPARE(matches[1].toMap().value("replace").toString(), QString("Best regards,\nAda   # not a comment inside a block\n"));
        // A flow list, and a folded block without its last line break.
        QCOMPARE(matches[2].toMap().value("triggers").toStringList(), (QStringList{":addr", ":address"}));
        QCOMPARE(matches[2].toMap().value("replace").toString(), QString("12 Sample Street, 1234 Demotown"));
        // Nested lists of maps, and numbers as text.
        const QVariantMap var = matches[5].toMap().value("vars").toList().value(0).toMap();
        QCOMPARE(var.value("params").toMap().value("offset").toString(), QString("86400"));
        const QVariantList values = matches[6].toMap().value("vars").toList().value(0).toMap()
                                        .value("params").toMap().value("values").toList();
        QCOMPARE(values.value(0).toString(), QString("Hello"));
        QCOMPARE(values.value(1).toMap().value("label").toString(), QString("Good morning"));
        // Escapes, and a quoted string over several lines.
        QCOMPARE(matches[10].toMap().value("replace").toString(), QString("She said \"hi\"\tand left!"));
        QCOMPARE(matches[11].toMap().value("replace").toString(), QString("one two\nthree"));
        QCOMPARE(top.value("global_vars").toList().size(), 1);
    }

    void yamlSaysWhereItCantRead_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("error");
        QTest::newRow("quote") << "a: \"open\n" << "line 1: a quote is not closed";
        QTest::newRow("indentation") << "a: 1\n   b: 2\n" << "line 2: unexpected indentation";
        QTest::newRow("flow") << "a: [1, 2\n" << "line 1: a list or map is not closed";
        QTest::newRow("escape") << "a: \"\\q\"\n" << "line 1: unknown escape \\q";
    }
    void yamlSaysWhereItCantRead() {
        QFETCH(QString, text);
        QFETCH(QString, error);
        QString found;
        QVERIFY(!Yaml::read(text, &found).isValid() || !found.isEmpty());
        QCOMPARE(found, error);
    }

    void yamlFlowMapsAndQuotedKeys() {
        QString error;
        const QVariantMap top = Yaml::read("\"quoted key\": {format: \"%Y\", offset: 5}\nempty:\nlist:\n- a\n- b\n", &error).toMap();
        QCOMPARE(error, QString());
        QCOMPARE(top.value("quoted key").toMap().value("format").toString(), QString("%Y"));
        QCOMPARE(top.value("quoted key").toMap().value("offset").toString(), QString("5"));
        QVERIFY(top.contains("empty"));
        QVERIFY(!top.value("empty").isValid());
        QCOMPARE(top.value("list").toStringList(), (QStringList{"a", "b"}));
        QCOMPARE(Yaml::quoted("a \"b\"\n\\c"), QString("\"a \\\"b\\\"\\n\\\\c\""));
        QCOMPARE(Yaml::read(Yaml::quoted("tab\there \u00e6\x01")).toString(), QString("tab\there \u00e6\x01"));
    }

    void datesCarryOverBetweenStrftimeAndUnicodePatterns_data() {
        QTest::addColumn<QString>("strftime");
        QTest::addColumn<QString>("unicode");
        QTest::newRow("iso") << "%Y-%m-%d" << "yyyy-MM-dd";
        QTest::newRow("time") << "%H:%M:%S" << "HH:mm:ss";
        QTest::newRow("long") << "%A, %B %-d" << "EEEE, MMMM d";
        QTest::newRow("short") << "%a %b %y" << "EEE MMM yy";
        QTest::newRow("12h") << "%I:%M %p" << "hh:mm a";
        QTest::newRow("words") << "Week of %d at %H" << "'Week of 'dd' at 'HH";
        QTest::newRow("quote") << "%d o'clock" << "dd' o''clock'";
        QTest::newRow("percent") << "100%% %d" << "100% dd";
    }
    void datesCarryOverBetweenStrftimeAndUnicodePatterns() {
        QFETCH(QString, strftime);
        QFETCH(QString, unicode);
        QCOMPARE(Transfer::fromStrftime(strftime), unicode);
        QCOMPARE(Transfer::toStrftime(unicode), strftime);
    }

    void espansosMatchesBecomeSnippets() {
        const Transfer::Found found =
            Transfer::fromEspanso(QString::fromUtf8(Support::read(fixture("espanso/base.yml"))), "base.yml");
        QCOMPARE(textOf(found.snippets, ":espanso"), QString("Hi there!"));
        // A label names it; without one, its trigger.
        QCOMPARE(byKeyword(found.snippets, ":sig")->name, QString("Signature"));
        QCOMPARE(byKeyword(found.snippets, ":espanso")->name, QString(":espanso"));
        // The first of several triggers is its keyword.
        QCOMPARE(textOf(found.snippets, ":addr"), QString("12 Sample Street, 1234 Demotown"));
        QCOMPARE(textOf(found.snippets, ":cur"), QString("<div>{cursor}</div>"));
        QCOMPARE(textOf(found.snippets, ":clip"), QString("Copied: {clipboard}"));
        QCOMPARE(textOf(found.snippets, ":tomorrow"), QString("{date format=\"yyyy-MM-dd\" offset=\"+1d\"}"));
        // A choice asks in a dropdown; a global date works in any match.
        QCOMPARE(textOf(found.snippets, ":greet"),
                 QString("{argument name=\"greeting\" options=\"Hello, Morning\"}, {date format=\"EEEE, d. MMMM yyyy\"}"));
        // A shell command is never run for a snippet: kept as written, and said.
        QCOMPARE(textOf(found.snippets, ":ip"), QString("{{output}}"));
        QCOMPARE(found.snippets.size(), 10);
        QCOMPARE(found.problems.size(), 3);
        QVERIFY(found.problems.filter("base.yml: \u201c:ip\u201d: {{output}} runs a shell").size() == 1);
        QVERIFY(found.problems.filter("regex").size() == 1);
        QVERIFY(found.problems.filter("image").size() == 1);

        const Transfer::Found broken = Transfer::fromEspanso("matches:\n  - trigger: \"open\n", "broken.yml");
        QVERIFY(broken.snippets.isEmpty());
        QVERIFY(broken.problems.value(0).startsWith("broken.yml could not be read: line"));
    }

    void snippetsGoToEspansoAndBack() {
        const QList<Snippets::Snippet> snippets{
            {{}, {}, "Signature", ";sig", "Best,\n{cursor}Ada \"A\""},
            {{}, {}, "Clip", ";clip", "Copied: {clipboard} and {clipboard}"},
            {{}, {}, "Tomorrow", ";tom", "{date format=\"EEEE, d. MMMM\" offset=\"+1d\"} at {time format=\"HH:mm\"}"},
            {{}, {}, "Selection", ";sel", "Quote: {selection}"},
            {{}, {}, "No Keyword", {}, "never triggered"},
        };
        const QString yaml = Transfer::toEspanso(snippets);
        QVERIFY(yaml.contains("# Left out, with no keyword to trigger them: No Keyword\n"));
        QVERIFY(yaml.contains("# With placeholders espanso has no match for, kept as written: Selection\n"));
        QVERIFY(yaml.contains("replace: \"Best,\\n$|$Ada \\\"A\\\"\""));
        QVERIFY(yaml.contains("offset: 86400"));
        QVERIFY(yaml.contains("format: \"%A, %-d. %B\""));
        // espanso reads what Omago wrote as Omago wrote it.
        const Transfer::Found back = Transfer::fromEspanso(yaml, "out.yml");
        QCOMPARE(back.problems, QStringList());
        QCOMPARE(back.snippets.size(), 4);
        QCOMPARE(textOf(back.snippets, ";sig"), snippets[0].text);
        QCOMPARE(textOf(back.snippets, ";clip"), snippets[1].text);
        // A time is a date with a time's format there.
        QCOMPARE(textOf(back.snippets, ";tom"), QString("{date format=\"EEEE, d. MMMM\" offset=\"+1d\"} at {date format=\"HH:mm\"}"));
        QCOMPARE(textOf(back.snippets, ";sel"), snippets[3].text);
        QCOMPARE(byKeyword(back.snippets, ";sig")->name, QString("Signature"));
        QCOMPARE(Transfer::toEspanso({}), QString("# Snippets exported from Omago.\nmatches: []\n"));
    }

    void raycastsSnippetsAndQuicklinksComeAndGo() {
        const Transfer::Found snippets = Transfer::fromRaycastSnippets(Support::read(fixture("raycast-snippets.json")));
        QCOMPARE(snippets.snippets.size(), 2);
        QCOMPARE(textOf(snippets.snippets, "!sig"), QString("Best,\n{cursor}\nAda"));
        QCOMPARE(snippets.snippets[1].name, QString("Today"));
        QCOMPARE(snippets.snippets[1].keyword, QString());
        QCOMPARE(snippets.problems, QStringList{"\u201cEmpty\u201d has no text"});
        const QJsonArray out = QJsonDocument::fromJson(Transfer::toRaycastSnippets(snippets.snippets)).array();
        QCOMPARE(out.size(), 2);
        QCOMPARE(out[0].toObject(), (QJsonObject{{"name", "Signature"}, {"text", "Best,\n{cursor}\nAda"}, {"keyword", "!sig"}}));
        QVERIFY(!out[1].toObject().contains("keyword"));
        QVERIFY(Transfer::fromRaycastSnippets("{\"not\": \"a list\"}").problems.value(0).startsWith("it is no list"));

        QString error;
        const QList<Quicklinks::Link> links = Transfer::fromRaycastQuicklinks(Support::read(fixture("raycast-quicklinks.json")), &error);
        QCOMPARE(error, QString());
        QCOMPARE(links.size(), 3);
        // A Mac app to open it with means the default browser here.
        QCOMPARE(links[0].openWith, QString());
        QCOMPARE(links[0].id, QString("search-docs"));
        QCOMPARE(links[1].openWith, QString("private"));
        const QJsonArray back = QJsonDocument::fromJson(Transfer::toRaycastQuicklinks(links)).array();
        QCOMPARE(back[0].toObject(), (QJsonObject{{"name", "Search Docs"},
                                                  {"link", "https://docs.example.org/search?q={argument name=\"Query\"}"}}));
        Transfer::fromRaycastQuicklinks("nope", &error);
        QVERIFY(error.startsWith("it is no list"));
    }

    void importingAddsBesideWhatIsThere() {
        QTemporaryDir dir;
        const QString folder = dir.path() + "/config/snippets";
        QDir().mkpath(folder);
        SnippetSource source(folder);
        QString error;
        QVERIFY(!source.create("Signature", "Best regards,\nAda   # not a comment inside a block\n", &error, ":sig").isEmpty());
        source.rescan();

        // espanso's match folder: every file but those starting with _.
        const Transfer::Report report = Transfer::importSnippets(fixture("espanso"), &source);
        QVERIFY(report.read);
        QCOMPARE(report.added, 10);
        QCOMPARE(report.existing, 1);
        QVERIFY(!report.problems.filter("packages/greetings/package.yml: \u201c:empty\u201d has no text").isEmpty());
        source.rescan();
        QCOMPARE(source.snippets().size(), 11);
        QVERIFY(byKeyword(source.snippets(), ":hello"));
        QVERIFY(!byKeyword(source.snippets(), ":hidden"));
        for (const Snippets::Snippet &snippet : source.snippets())
            QCOMPARE(mode(snippet.path), 0600);
        const QString summary = Transfer::summary(report, "snippets", "~/espanso");
        QVERIFY(summary.startsWith("Imported 10 snippets from ~/espanso (1 were here already)\nNote: "));

        // Once more: all of it is here already.
        const Transfer::Report again = Transfer::importSnippets(fixture("espanso"), &source);
        QCOMPARE(again.added, 0);
        QCOMPARE(again.existing, 11);
        // A Raycast file by its name; one that isn't there.
        QCOMPARE(Transfer::importSnippets(fixture("raycast-snippets.json"), &source).added, 2);
        const Transfer::Report missing = Transfer::importSnippets(dir.path() + "/missing.json", &source);
        QVERIFY(!missing.read);
        QCOMPARE(Transfer::summary(missing, "snippets", "missing.json"), dir.path() + "/missing.json isn't there");

        QuicklinkStore store(dir.path() + "/config");
        const Transfer::Report links = Transfer::importQuicklinks(fixture("raycast-quicklinks.json"), &store);
        // GitHub is one of the defaults already.
        QCOMPARE(links.added, 2);
        QCOMPARE(links.existing, 1);
        QVERIFY(store.link("search-docs"));
        QCOMPARE(mode(store.path()), 0600);
    }
};

QTEST_GUILESS_MAIN(TransferTests)
#include "transfer_tests.moc"
