#include <QtTest>

#include "deeplink.h"

namespace {

Deeplink::Link parsed(const QString &url) {
    QString error;
    const auto link = Deeplink::parse(url, &error);
    if (!link)
        qWarning("%s: %s", qPrintable(url), qPrintable(error));
    return link.value_or(Deeplink::Link{Deeplink::Link::Kind::Search, "-", "-", {}});
}

QString errorOf(const QString &url) {
    QString error;
    return Deeplink::parse(url, &error) ? QString() : error;
}

} // namespace

class DeeplinkTests : public QObject {
    Q_OBJECT

private slots:
    void aSearchLinkTypesItsText() {
        const Deeplink::Link link = parsed("omago://search?query=Hello%20World");
        QCOMPARE(int(link.kind), int(Deeplink::Link::Kind::Search));
        QCOMPARE(link.query, QString("Hello World"));
        // As a browser's form writes it, and as a path.
        QCOMPARE(parsed("omago://search?query=2+%2B+3").query, QString("2 + 3"));
        QCOMPARE(parsed("omago://search/caf%C3%A9").query, QString("café"));
        QCOMPARE(parsed("OMAGO://Search?query=x").query, QString("x"));
        QCOMPARE(parsed("omago://search").query, QString());
    }

    void aRunLinkNamesACommandAndItsArguments() {
        Deeplink::Link link = parsed("omago://run/builtin:window-management.leftHalf");
        QCOMPARE(int(link.kind), int(Deeplink::Link::Kind::Run));
        QCOMPARE(link.id, QString("builtin:window-management.leftHalf"));
        QVERIFY(link.arguments.isEmpty());
        link = parsed("omago://run/script%3A%2Fhome%2Fann%2Fmy%20scripts%2Fnote.sh?arguments=%7B%22argument1%22%3A%22buy%20milk%22%2C%22n%22%3A3%7D");
        QCOMPARE(link.id, QString("script:/home/ann/my scripts/note.sh"));
        QCOMPARE(link.arguments.value("argument1"), QString("buy milk"));
        QCOMPARE(link.arguments.value("n"), QString("3"));
        // Written by hand, unencoded.
        QCOMPARE(parsed("omago://run/script:/home/ann/note.sh").id, QString("script:/home/ann/note.sh"));
    }

    void copyDeeplinkMakesLinksThatComeBackTheSame() {
        const QString id = "script:/home/ann/my scripts/nöte & more?.sh";
        const QHash<QString, QString> arguments{{"argument1", "a \"quoted\" & spaced\nline"}, {"argument2", "ü+%"}};
        const QString url = Deeplink::forCommand(id, arguments);
        QVERIFY(url.startsWith("omago://run/script%3A%2Fhome%2Fann%2F"));
        QVERIFY(!url.contains(' '));
        const Deeplink::Link link = parsed(url);
        QCOMPARE(link.id, id);
        QCOMPARE(link.arguments, arguments);
        QCOMPARE(Deeplink::forCommand("app:omacalc"), QString("omago://run/app%3Aomacalc"));
        QCOMPARE(parsed(Deeplink::forSearch("2 + 3 = ?&x")).query, QString("2 + 3 = ?&x"));
    }

    void aLinkThatIsntOneSaysWhy() {
        QVERIFY(errorOf("https://example.com").contains("no omago:// link"));
        QVERIFY(errorOf("omago://launch/x").contains("omago://search and omago://run"));
        QVERIFY(errorOf("omago://run").contains("names no command"));
        QVERIFY(errorOf("omago://run/").contains("names no command"));
        QVERIFY(errorOf("omago://run/x?arguments=nope").contains("JSON object"));
        QVERIFY(errorOf("omago://run/x?arguments=%5B1%5D").contains("JSON object"));
        QVERIFY(errorOf("omago://run/x?arguments=%7B%22a%22%3A%7B%7D%7D").contains("argument a"));
        QVERIFY(errorOf("omago://search?query=" + QString(Deeplink::MaxLength, 'a')).contains("too long"));
    }
};

QTEST_GUILESS_MAIN(DeeplinkTests)
#include "deeplink_tests.moc"
