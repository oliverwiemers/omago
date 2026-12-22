#include <QTimeZone>
#include <QtTest>

#include "placeholders.h"

using Placeholders::Use;

namespace {

// Tuesday 22 December 2026, 09:05:07.250 in Berlin.
QDateTime noon() { return QDateTime(QDate(2026, 12, 22), QTime(9, 5, 7, 250), QTimeZone("Europe/Berlin")); }

Placeholders::Env env() {
    Placeholders::Env e;
    e.now = noon();
    e.locale = QLocale(QLocale::English, QLocale::UnitedStates);
    e.clipboard = [](int offset) {
        const QStringList copies{"  newest copy ", "older copy", "oldest copy"};
        return offset < copies.size() ? copies[offset] : QString();
    };
    e.selection = QStringLiteral("selected words");
    e.uuid = [] { return QStringLiteral("2f1e9c40-0000-4000-8000-000000000001"); };
    e.snippet = [](const QString &name) -> std::optional<QString> {
        if (name == "Signature")
            return QStringLiteral("Regards, {argument name=\"Sender\" default=\"Ada\"}");
        if (name == "Loop")
            return QStringLiteral("again {snippet name=\"Loop\"}");
        return std::nullopt;
    };
    return e;
}

QString snippet(const QString &text, const QHash<QString, QString> &values = {}) {
    return Placeholders::expand(text, values, env(), Use::Snippet).text;
}

} // namespace

class PlaceholdersTests : public QObject {
    Q_OBJECT

private slots:
    void textThatIsNoPlaceholderStaysAsWritten() {
        QCOMPARE(snippet("{\"a\": 1} {unknown} { } {date nonsense} {clipboard | shout} {"),
                 QStringLiteral("{\"a\": 1} {unknown} { } {date nonsense} {clipboard | shout} {"));
        QCOMPARE(snippet("if (x) { return; }"), QStringLiteral("if (x) { return; }"));
        const QList<Placeholders::Token> tokens = Placeholders::parse("a {date format=\"d \\\"M\\\"\" | uppercase} b");
        QCOMPARE(tokens.size(), 3);
        QCOMPARE(tokens[1].name, QStringLiteral("date"));
        QCOMPARE(tokens[1].options.value("format"), QStringLiteral("d \"M\""));
        QCOMPARE(tokens[1].modifiers, QStringList{"uppercase"});
    }

    void clipboardTakesAnOffsetIntoTheHistory() {
        QCOMPARE(snippet("[{clipboard}]"), QStringLiteral("[  newest copy ]"));
        QCOMPARE(snippet("[{clipboard offset=1}]"), QStringLiteral("[older copy]"));
        QCOMPARE(snippet("[{clipboard offset=\"2\"}]"), QStringLiteral("[oldest copy]"));
        QCOMPARE(snippet("[{clipboard offset=9}]"), QStringLiteral("[]"));
        QVERIFY(Placeholders::expand("{clipboard}", {}, env(), Use::Snippet).userText);
        QVERIFY(Placeholders::uses("x {clipboard} y", "clipboard"));
        QVERIFY(!Placeholders::uses("x {date} y", "clipboard"));
    }

    void selectionIsWhatIsSelected() {
        QCOMPARE(snippet("> {selection}"), QStringLiteral("> selected words"));
        QVERIFY(Placeholders::uses("{snippet name=\"S\"}", "selection",
                                   [](const QString &) { return std::optional<QString>("{selection}"); }));
    }

    void cursorMarksWhereTheCaretGoes() {
        const Placeholders::Expansion e = Placeholders::expand("<b>{cursor}</b>{cursor}", {}, env(), Use::Snippet);
        QCOMPARE(e.text, QStringLiteral("<b></b>"));
        QCOMPARE(e.cursor, 3);
        QCOMPARE(Placeholders::expand("plain", {}, env(), Use::Snippet).cursor, -1);
        QCOMPARE(Placeholders::expand("a{cursor}b", {}, env(), Use::Link).cursor, -1);
    }

    void uuidIsNewEachTime() {
        QCOMPARE(snippet("id: {uuid}"), QStringLiteral("id: 2f1e9c40-0000-4000-8000-000000000001"));
        Placeholders::Env fresh = env();
        fresh.uuid = {};
        const QString a = Placeholders::expand("{uuid}", {}, fresh, Use::Snippet).text;
        QCOMPARE(a.size(), 36);
        QVERIFY(a != Placeholders::expand("{uuid}", {}, fresh, Use::Snippet).text);
    }

    void datesFollowTheLocaleOrAFormat() {
        QCOMPARE(snippet("{date}"), QStringLiteral("12/22/2026"));
        QCOMPARE(snippet("{time}"), QLocale(QLocale::English, QLocale::UnitedStates).toString(QTime(9, 5, 7), QLocale::ShortFormat));
        QCOMPARE(snippet("{day}"), QStringLiteral("Tuesday"));
        QVERIFY(snippet("{datetime}").startsWith("12/22/2026 at "));
        QCOMPARE(snippet("{date locale=\"de\"}"), QStringLiteral("22.12.2026"));
        QCOMPARE(snippet("{day locale=\"da\"}"), QStringLiteral("tirsdag"));
        QCOMPARE(snippet("{date format=\"yyyy-MM-dd\"}"), QStringLiteral("2026-12-22"));
        QCOMPARE(snippet("{date format=\"EEEE, d MMMM yy\" locale=\"de\"}"), QStringLiteral("Dienstag, 22 Dezember 26"));
        QCOMPARE(snippet("{time format=\"HH:mm:ss.SSS\"}"), QStringLiteral("09:05:07.250"));
        QCOMPARE(snippet("{time format=\"h:mm a\"}"), QStringLiteral("9:05 AM"));
        QCOMPARE(snippet("{date format=\"'Week' w, 'Q'Q, D 'o''clock'\"}"), QStringLiteral("Week 52, Q4, 356 o'clock"));
        QCOMPARE(snippet("{date format=\"MMM EEE\"}"), QStringLiteral("Dec Tue"));
        QCOMPARE(snippet("{time format=\"Z\"}"), QStringLiteral("+0100"));
        QCOMPARE(snippet("{time format=\"xxx\"}"), QStringLiteral("+01:00"));
    }

    void anOffsetMovesTheDate() {
        QCOMPARE(snippet("{date format=\"yyyy-MM-dd\" offset=\"+3d\"}"), QStringLiteral("2026-12-25"));
        QCOMPARE(snippet("{date format=\"yyyy-MM-dd\" offset=\"-1M\"}"), QStringLiteral("2026-11-22"));
        QCOMPARE(snippet("{date format=\"yyyy-MM-dd\" offset=\"+1y -2w\"}"), QStringLiteral("2027-12-08"));
        QCOMPARE(snippet("{time format=\"HH:mm\" offset=\"+2h 30m\"}"), QStringLiteral("11:35"));
        QVERIFY(!Placeholders::shift(noon(), "soon"));
        QVERIFY(!Placeholders::shift(noon(), ""));
        // An offset that isn't one leaves the date alone.
        QCOMPARE(snippet("{date format=\"d\" offset=\"later\"}"), QStringLiteral("22"));
    }

    void argumentsAreNamedListedAndFilled() {
        const QString text = "Hi {argument name=\"Name\"}, {argument name=\"Tone\" options=\"warm, short\"} "
                             "{argument} {argument name=\"Name\"} {argument default=\"x\"} {argument name=\"Fifth\" default=\"5\"}";
        const QList<RootSearch::Argument> list = Placeholders::arguments(text);
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].name, QStringLiteral("Name"));
        QCOMPARE(list[0].placeholder, QStringLiteral("Name"));
        QVERIFY(list[0].required);
        QCOMPARE(list[1].type, QStringLiteral("dropdown"));
        QCOMPARE(list[1].options.size(), 2);
        QCOMPARE(list[1].options[1].value, QStringLiteral("short"));
        QCOMPARE(list[1].defaultValue, QStringLiteral("warm"));
        QVERIFY(!list[1].required);
        QCOMPARE(list[2].name, QStringLiteral("argument"));
        QCOMPARE(list[2].placeholder, QStringLiteral("Argument 3"));

        const Placeholders::Expansion filled =
            Placeholders::expand(text, {{"Name", " Ada "}, {"argument", "there"}}, env(), Use::Snippet);
        QVERIFY(filled.error.isEmpty());
        // The fourth and fifth names are past the limit: their defaults.
        QCOMPARE(filled.text, QStringLiteral("Hi Ada, warm there Ada x 5"));
        QVERIFY(filled.userText);

        const Placeholders::Expansion missing = Placeholders::expand(text, {{"Name", "Ada"}}, env(), Use::Snippet);
        QCOMPARE(missing.missing, 2);
        QCOMPARE(missing.error, QStringLiteral("Fill in “Argument 3” first"));
        QVERIFY(missing.text.isEmpty());
    }

    void queryIsAnArgumentAndLinksAreEncoded() {
        const QString link = "https://example.org/search?q={query}&lang={argument name=\"Lang\" default=\"en\"}&raw={query | raw}";
        const QList<RootSearch::Argument> list = Placeholders::arguments(link);
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].name, QStringLiteral("query"));
        QCOMPARE(list[0].placeholder, QStringLiteral("Query"));
        const Placeholders::Expansion e = Placeholders::expand(link, {{"query", "a&b c/ü"}}, env(), Use::Link);
        QCOMPARE(e.text, QStringLiteral("https://example.org/search?q=a%26b%20c%2F%C3%BC&lang=en&raw=a&b c/ü"));
        QVERIFY(e.userText);
        QVERIFY(!Placeholders::expand("https://example.org/{date format=\"yyyy\"}", {}, env(), Use::Link).userText);
    }

    void snippetsIncludeOthersButNotForever() {
        QCOMPARE(snippet("Thanks!\n{snippet name=\"Signature\"}"), QStringLiteral("Thanks!\nRegards, Ada"));
        QCOMPARE(snippet("{snippet name=\"Signature\"}", {{"Sender", "Grace"}}), QStringLiteral("Regards, Grace"));
        const QList<RootSearch::Argument> list = Placeholders::arguments("{snippet name=\"Signature\"}", env().snippet);
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].name, QStringLiteral("Sender"));
        QCOMPARE(snippet("{snippet name=\"Loop\"}"), QStringLiteral("again again again again "));
        QCOMPARE(snippet("[{snippet name=\"Missing\"}]"), QStringLiteral("[]"));
    }

    void modifiersApplyInOrder() {
        QCOMPARE(snippet("{clipboard | trim | uppercase}"), QStringLiteral("NEWEST COPY"));
        QCOMPARE(snippet("{selection|lowercase|percent-encode}"), QStringLiteral("selected%20words"));
        QCOMPARE(snippet("{argument name=\"Q\" | json-stringify}", {{"Q", "say \"hi\"\n"}}), QStringLiteral("\"say \\\"hi\\\"\""));
        QCOMPARE(snippet("{date format=\"MMM\" | uppercase}"), QStringLiteral("DEC"));
        // A link encodes once, not twice.
        QCOMPARE(Placeholders::expand("?q={argument | percent-encode}", {{"argument", "a b"}}, env(), Use::Link).text,
                 QStringLiteral("?q=a%20b"));
    }
};

QTEST_GUILESS_MAIN(PlaceholdersTests)
#include "placeholders_tests.moc"
