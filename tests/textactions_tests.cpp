#include <QtTest>

#include "textactions.h"

class TextActionsTests : public QObject {
    Q_OBJECT

private slots:
    void casesChangeAsTheirNamesShow_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
        QTest::newRow("upper") << "upper" << "Hello, World" << "HELLO, WORLD";
        QTest::newRow("lower") << "lower" << "Hello, World" << "hello, world";
        QTest::newRow("title") << "title" << "the NASA report on mars" << "The NASA Report On Mars";
        QTest::newRow("title of capitals") << "title" << "HELLO WORLD" << "Hello World";
        QTest::newRow("title keeps apostrophes") << "title" << "don't stop" << "Don't Stop";
        QTest::newRow("sentence") << "sentence" << "HELLO THERE. how are you? fine" << "Hello there. How are you? Fine";
        QTest::newRow("camel") << "camel" << "Hello big World" << "helloBigWorld";
        QTest::newRow("camel from snake") << "camel" << "user_id_value" << "userIdValue";
        QTest::newRow("pascal") << "pascal" << "http server config" << "HttpServerConfig";
        QTest::newRow("snake from camel") << "snake" << "parseHTTPServerURL" << "parse_http_server_url";
        QTest::newRow("snake keeps lines") << "snake" << "First Name\nLast Name" << "first_name\nlast_name";
        QTest::newRow("kebab") << "kebab" << "Hello World 2026" << "hello-world-2026";
        QTest::newRow("constant") << "constant" << "maxRetryCount" << "MAX_RETRY_COUNT";
        QTest::newRow("alternating") << "alternating" << "hello world" << "hElLo WoRlD";
    }
    void casesChangeAsTheirNamesShow() {
        QFETCH(QString, id);
        QFETCH(QString, text);
        QFETCH(QString, expected);
        QCOMPARE(TextActions::apply(id, text), expected);
        QVERIFY(TextActions::applies(id, text));
    }

    void linesAreTidiedSortedAndJoined() {
        QCOMPARE(TextActions::apply("trim", "  one  \n two   \n"), QStringLiteral("one\n two"));
        QVERIFY(!TextActions::applies("trim", "nothing to trim"));
        QCOMPARE(TextActions::apply("join-lines", "one\n  two\n\nthree"), QStringLiteral("one two three"));
        QCOMPARE(TextActions::apply("remove-blank-lines", "a\n\n  \nb"), QStringLiteral("a\nb"));
        QCOMPARE(TextActions::apply("sort-lines", "pear\nApple\nbanana"), QStringLiteral("Apple\nbanana\npear"));
        QVERIFY(!TextActions::applies("sort-lines", "one line"));
        QVERIFY(!TextActions::applies("sort-lines", "a\nb"));
        QCOMPARE(TextActions::apply("reverse-lines", "1\n2\n3"), QStringLiteral("3\n2\n1"));
        QCOMPARE(TextActions::apply("unique-lines", "a\nb\na\n\n\nb"), QStringLiteral("a\nb\n\n"));
        QVERIFY(!TextActions::applies("unique-lines", "a\nb"));
    }

    void codingsGoBothWaysAndOnlyWhereTheyMeanSomething() {
        QCOMPARE(TextActions::apply("url-encode", "a b&c/ä"), QStringLiteral("a%20b%26c%2F%C3%A4"));
        QCOMPARE(TextActions::apply("url-decode", "a%20b+c%C3%A4"), QStringLiteral("a b cä"));
        QVERIFY(!TextActions::applies("url-decode", "plain text"));
        QCOMPARE(TextActions::apply("base64-encode", "Grüße"), QStringLiteral("R3LDvMOfZQ=="));
        QCOMPARE(TextActions::apply("base64-decode", "R3LDvMOfZQ=="), QStringLiteral("Grüße"));
        QVERIFY(TextActions::applies("base64-decode", "aGVsbG8gd29ybGQ="));
        // Words that happen to be Base64 decode to no text.
        QVERIFY(!TextActions::applies("base64-decode", "test"));
        QVERIFY(!TextActions::applies("base64-decode", "hello world"));
        QCOMPARE(TextActions::apply("sha256", "abc"),
                 QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QCOMPARE(TextActions::apply("slug", "Crème Brûlée & Straße!"), QStringLiteral("creme-brulee-strasse"));
    }

    void jsonIsFormattedOrMadeCompact() {
        const QString json = "{\"b\": [1, 2], \"a\": \"x\"}";
        QVERIFY(TextActions::applies("json", json));
        QCOMPARE(TextActions::apply("json-minify", json), QStringLiteral("{\"a\":\"x\",\"b\":[1,2]}"));
        QVERIFY(TextActions::apply("json", json).contains("\n    \"a\": \"x\""));
        QVERIFY(!TextActions::applies("json", "not json"));
        QVERIFY(!TextActions::applies("json-minify", "{\"a\":1}"));
    }

    void countingCountsWhatTheEyeSees() {
        const TextActions::Counts c = TextActions::count(QStringLiteral("Café 👍🏽\nsecond line"));
        QCOMPARE(c.characters, 18);
        QCOMPARE(c.words, 4);
        QCOMPARE(c.lines, 2);
        QCOMPARE(TextActions::countSummary("one two"), QStringLiteral("2 words · 7 characters · 1 lines"));
        QVERIFY(TextActions::applies("count", "anything"));
        QVERIFY(!TextActions::applies("count", ""));
    }

    void aSelectionIsALinkFilesOrText() {
        QCOMPARE(TextActions::kindOf("https://omarchy.org/manual"), QStringLiteral("link"));
        QCOMPARE(TextActions::kindOf("  omarchy.org  "), QStringLiteral("link"));
        QCOMPARE(TextActions::kindOf("file:///home/ada/notes.md\nfile:///home/ada/a%20b.txt", "text/uri-list"),
                 QStringLiteral("files"));
        QCOMPARE(TextActions::paths("file:///home/ada/a%20b.txt"), QStringList{"/home/ada/a b.txt"});
        QCOMPARE(TextActions::kindOf("see omarchy.org for more"), QStringLiteral("text"));
        QCOMPARE(TextActions::kindOf("hello"), QStringLiteral("text"));
    }

    void aPreviewIsTheFirstLineShortened() {
        QCOMPARE(TextActions::preview("  first   line\nsecond"), QStringLiteral("first line second"));
        QCOMPARE(TextActions::preview(QString(100, 'a'), 10), QString(9, 'a') + QChar(0x2026));
    }

    void everyTransformHasATitleAndAGlyph() {
        QStringList ids;
        for (const TextActions::Transform &t : TextActions::transforms()) {
            QVERIFY(!t.title.isEmpty());
            QVERIFY(!t.glyph.isEmpty());
            QVERIFY(!ids.contains(t.id));
            ids << t.id;
            QVERIFY(TextActions::transform(t.id).has_value());
        }
        QVERIFY(!TextActions::transform("nothing").has_value());
    }
};

QTEST_GUILESS_MAIN(TextActionsTests)
#include "textactions_tests.moc"
