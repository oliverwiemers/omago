#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

#include "quicklinks.h"
#include "support.h"

namespace {

QStringList names(const QList<Quicklinks::Link> &links) {
    QStringList out;
    for (const Quicklinks::Link &link : links)
        out << link.name;
    return out;
}

} // namespace

class QuicklinksTests : public QObject {
    Q_OBJECT

    mode_t m_umask = 0;

private slots:
    void init() { m_umask = ::umask(022); }
    void cleanup() { ::umask(m_umask); }

    void theTunaLinksAreTheDefaults() {
        const QList<Quicklinks::Link> links = Quicklinks::defaults();
        QCOMPARE(names(links), QStringList({"Google", "DuckDuckGo", "Wikipedia", "YouTube", "GitHub", "Stack Overflow",
                                            "Arch Wiki", "ChatGPT", "Claude"}));
        QCOMPARE(links[5].id, QString("stack-overflow"));
        QCOMPARE(links[8].link, QString("https://claude.ai/new?q={query}"));
        QVERIFY(links[0].fallback && links[1].fallback && !links[2].fallback);
    }

    void aLinkIsARowWithItsArguments() {
        Quicklinks::Link link;
        link.id = "notes";
        link.name = "Notes";
        link.link = "obsidian://open?vault=notes&file={argument name=\"Note\"}";
        link.openWith = "webapp";
        const RootSearch::Candidate c = Quicklinks::candidate(link);
        QCOMPARE(c.id, QString("quicklink:notes"));
        QCOMPARE(c.kind, QString("quicklink"));
        QCOMPARE(c.arguments.size(), 1);
        QCOMPARE(c.arguments[0].name, QString("Note"));
        QCOMPARE(c.provider, QString("webapp"));
        QCOMPARE(Quicklinks::candidate(Quicklinks::defaults()[0]).subtitle, QString("google.com/search?q={query}"));
        const RootSearch::Candidate fallback = Quicklinks::fallbackCandidate(Quicklinks::defaults()[1], "tide tables");
        QCOMPARE(fallback.id, QString("fallback:duckduckgo"));
        QCOMPARE(fallback.subtitle, QString("tide tables"));
        // Its own way of opening first: ↵ is "open", Ctrl+↵ the next.
        const QList<RootSearch::Action> actions = Quicklinks::openActions("webapp");
        QCOMPARE(actions[0].id, QString("open"));
        QCOMPARE(actions[0].title, QString("Open as Web App"));
        QCOMPARE(actions[1].id, QString("open-browser"));
        QCOMPARE(actions[1].shortcut, QString("Ctrl ↵"));
    }

    void typedUrlsAreToldFromWords_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("url");
        QTest::newRow("host") << "omarchy.org" << "https://omarchy.org";
        QTest::newRow("path") << "github.com/omacom/omarchy" << "https://github.com/omacom/omarchy";
        QTest::newRow("scheme") << " https://x.example/a?b=1 " << "https://x.example/a?b=1";
        QTest::newRow("app") << "obsidian://open?vault=notes" << "obsidian://open?vault=notes";
        QTest::newRow("localhost") << "localhost:8080/admin" << "http://localhost:8080/admin";
        QTest::newRow("address") << "192.168.1.1" << "http://192.168.1.1";
        QTest::newRow("www") << "www.example.md" << "https://www.example.md";
        QTest::newRow("file name") << "README.md" << "";
        QTest::newRow("unknown ending") << "notes.txt" << "";
        QTest::newRow("words") << "omarchy org" << "";
        QTest::newRow("number") << "1.5" << "";
        QTest::newRow("sum") << "2.5+3.1" << "";
        QTest::newRow("dotted word") << "e.g" << "";
        QTest::newRow("empty") << "" << "";
    }
    void typedUrlsAreToldFromWords() {
        QFETCH(QString, query);
        QFETCH(QString, url);
        QCOMPARE(Quicklinks::typedUrl(query).value_or(QString()), url);
    }

    void theFileIsWrittenOnlyWhenChangedAndKeepsWhatItDoesntKnow() {
        QTemporaryDir dir;
        const QString root = dir.path() + "/config";
        QuicklinkStore store(root);
        QCOMPARE(store.links().size(), 9);
        QVERIFY(!QFile::exists(root + "/quicklinks.json"));

        Quicklinks::Link hey;
        hey.name = "HEY";
        hey.link = "https://app.hey.com";
        hey.openWith = "webapp";
        QVERIFY(store.add(hey));
        QVERIFY(QFile::exists(root + "/quicklinks.json"));
        QCOMPARE(QFileInfo(root + "/quicklinks.json").permissions() & (QFile::ReadGroup | QFile::ReadOther), QFileDevice::Permissions());
        QCOMPARE(store.links().size(), 10);
        QCOMPARE(store.link("hey")->openWith, QString("webapp"));

        QVERIFY(store.setFallback("wikipedia", true));
        QVERIFY(store.link("wikipedia")->fallback);
        QVERIFY(store.remove("youtube"));
        QVERIFY(!store.link("youtube"));
        QVERIFY(!store.remove("youtube"));

        // Edited by hand: an unknown key and a link without a name.
        const QByteArray edited = "{\"schemaVersion\": 1, \"quicklinks\": ["
                                  "{\"name\": \"Docs\", \"link\": \"https://doc.qt.io/?q={query}\", \"tags\": [\"work\"]},"
                                  "{\"link\": \"https://nameless.example\"}]}\n";
        QSignalSpy changed(&store, &QuicklinkStore::changed);
        Support::write(root + "/quicklinks.json", edited);
        QTRY_COMPARE(names(store.links()), QStringList{"Docs"});
        QVERIFY(store.setFallback("docs", true));
        const QJsonObject written = QJsonDocument::fromJson(Support::read(root + "/quicklinks.json")).object();
        const QJsonObject docs = written.value("quicklinks").toArray().at(0).toObject();
        QCOMPARE(docs.value("tags").toArray().size(), 1);
        QCOMPARE(docs.value("fallback").toBool(), true);

        // [[links]] in config.toml come after, unless the file has the name.
        store.setConfigLinks({{"Docs", "https://other.example/{{input}}"}, {"Maps", "https://maps.example/?q={{input}}"}});
        QCOMPARE(names(store.links()), QStringList({"Docs", "Maps"}));
        QCOMPARE(store.link("maps")->link, QString("https://maps.example/?q={query}"));
        QVERIFY(store.link("maps")->fromConfig);
        QVERIFY(!store.setFallback("maps", true));

        // An import adds only new names.
        QCOMPARE(store.merge({hey, Quicklinks::Link{{}, "docs", "x"}}), 1);
        QCOMPARE(names(store.links()), QStringList({"Docs", "HEY", "Maps"}));
    }

    void anEditorFindsTheDefaultsWritten() {
        QTemporaryDir dir;
        QuicklinkStore store(dir.path());
        QVERIFY(store.materialize());
        const QJsonArray written = QJsonDocument::fromJson(Support::read(dir.path() + "/quicklinks.json")).object().value("quicklinks").toArray();
        QCOMPARE(written.size(), 9);
        QCOMPARE(written.at(0).toObject().value("fallback").toBool(), true);
        QVERIFY(!written.at(2).toObject().contains("fallback"));
    }
};

QTEST_GUILESS_MAIN(QuicklinksTests)
#include "quicklinks_tests.moc"
