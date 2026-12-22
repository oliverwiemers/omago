#include <QCoreApplication>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include "calculator.h"
#include "support.h"
#include "translator.h"

// omacast's tests/calculator.test.js as tables, plus the Tuna-style Omago's
// colours. Monday 19 October 2026, 16:06 in New York (UTC-4).
namespace {

qint64 utc(int y, int mo, int d, int h, int m) {
    return QDateTime(QDate(y, mo, d), QTime(h, m), QTimeZone::utc()).toMSecsSinceEpoch();
}

const qint64 Now = utc(2026, 10, 19, 20, 6);

Calculator::Env env() {
    Calculator::Env e;
    e.nowMs = Now;
    e.zone = QTimeZone("America/New_York");
    e.hour12 = true;
    Calculator::Rates rates;
    rates.base = "EUR";
    rates.date = QDate(2026, 10, 19);
    rates.perBase = {{"USD", 1.1225}, {"GBP", 0.84205}, {"JPY", 177.63}};
    e.rates = rates;
    return e;
}

std::optional<Calculator::Result> calc(const QString &query, const Calculator::Env &e = env()) {
    return Calculator::evaluate(query, e);
}

QString result(const QString &query, const Calculator::Env &e = env()) {
    const auto r = calc(query, e);
    return r ? r->result : QStringLiteral("(none)");
}

} // namespace

class CalculatorTests : public QObject {
    Q_OBJECT

    QTemporaryDir dir;
    std::unique_ptr<Translator> translator;

private slots:
    void initTestCase() {
        // English, from the catalogs compiled in, whatever the desktop speaks.
        QVERIFY(Support::write(dir.path() + "/language", "en\n"));
        translator = std::make_unique<Translator>(dir.path() + "/language");
        QCoreApplication::installTranslator(translator.get());
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    }

    void cleanupTestCase() { QCoreApplication::removeTranslator(translator.get()); }

    void arithmetic_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("answer");
        QTest::newRow("sum") << "2+2" << "4";
        QTest::newRow("precedence") << "2 + 3 * 4" << "14";
        QTest::newRow("implicit product") << "3(4+5)" << "27";
        QTest::newRow("sign after power") << "-2^2" << "-4";
        QTest::newRow("power") << "2^10" << "1,024";
        QTest::newRow("integers stay exact") << "2^40" << "1,099,511,627,776";
        QTest::newRow("factorial") << "5!" << "120";
        QTest::newRow("mod") << "10 mod 3" << "1";
        QTest::newRow("% before an operand is modulo") << "10 % 3" << "1";
        QTest::newRow("sqrt") << "sqrt 16" << "4";
        QTest::newRow("sine in degrees") << "sin(30°)" << "0.5";
        QTest::newRow("no rounding noise") << "0.1+0.2" << "0.3";
        QTest::newRow("twelve digits") << "1/3" << "0.333333333333";
        QTest::newRow("commas inside calls separate arguments") << "max(100,200)" << "200";
        QTest::newRow("grouped digits") << "1,000,000 * 3" << "3,000,000";
        QTest::newRow("typographic signs") << "2 × 3 ÷ 4" << "1.5";
        QTest::newRow("pi") << "pi" << "3.14159265359";
        QTest::newRow("2pi") << "2pi" << "6.28318530718";
        QTest::newRow("power with stars") << "2**3" << "8";
        QTest::newRow("trailing equals") << "6*7=" << "42";
        QTest::newRow("large") << "10^20" << "1e20";
    }

    void arithmetic() {
        QFETCH(QString, query);
        QFETCH(QString, answer);
        QCOMPARE(result(query), answer);
    }

    void notACalculation_data() {
        QTest::addColumn<QString>("query");
        for (const char *q : {"", "firefox", "42", "-5", "5 kg", "e", "1password", "7zip", "now", "time", "may", "20%",
                              "to do", "kg", "x", "#123", "#ff88 to rgb", "rgb(300, 0, 0) to hex", "unix", "epoch",
                              "timestamp", "date", "3pm", "time in atlantis"})
            QTest::newRow(*q ? q : "(empty)") << QString::fromUtf8(q);
        QTest::newRow("over 200 characters") << QString("1+").repeated(100) + "1";
    }

    void notACalculation() {
        QFETCH(QString, query);
        QVERIFY2(!calc(query), qPrintable(query));
    }

    void percentages_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("answer");
        QTest::newRow("of") << "20% of 50" << "10";
        QTest::newRow("off") << "20% off 50" << "40";
        QTest::newRow("on") << "20% on 50" << "60";
        QTest::newRow("price plus") << "$30 + 20%" << "$36.00";
        QTest::newRow("minus") << "100 - 15%" << "85";
        QTest::newRow("as a % of") << "50 as a % of 200" << "25%";
        QTest::newRow("thousands") << "$5k + 10%" << "$5,500.00";
    }

    void percentages() {
        QFETCH(QString, query);
        QFETCH(QString, answer);
        QCOMPARE(result(query), answer);
    }

    void unitConversions_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("answer");
        QTest::newRow("feet") << "5 ft to cm" << "152.4 cm";
        QTest::newRow("in after a unit is the conversion word") << "5 ft in cm" << "152.4 cm";
        QTest::newRow("in after a number is inches") << "12 in to cm" << "30.48 cm";
        QTest::newRow("temperature") << "100 °F to °C" << "37.7778 °C";
        QTest::newRow("temperature letters") << "100f to c" << "37.7778 °C";
        QTest::newRow("binary and decimal bytes") << "1 GiB to MB" << "1,073.7418 MB";
        QTest::newRow("rem") << "16px to rem" << "1 rem";
        QTest::newRow("long units") << "90 min to hours" << "1.5 hours";
        QTest::newRow("powers") << "5 m^2 to ft^2" << "53.8196 ft²";
        QTest::newRow("square words") << "1 sq mi to acres" << "640 ac";
        QTest::newRow("a unit alone is one") << "kg to lb" << "2.2046 lb";
        QTest::newRow("arrow") << "1 mi → km" << "1.6093 km";
        QTest::newRow("cubic words keep their size") << "1 cubic yd to l" << "764.5549 L";
    }

    void unitConversions() {
        QFETCH(QString, query);
        QFETCH(QString, answer);
        QCOMPARE(result(query), answer);
    }

    void incompatibleUnitsGiveNothing() { QVERIFY(!calc("5 kg to cm")); }

    void unitsCombineThroughArithmetic_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("answer");
        QTest::newRow("area") << "3 m * 4 m" << "12 m²";
        QTest::newRow("speed") << "10 km / 2 h" << "5 km/h";
        QTest::newRow("distance") << "60 mph * 2 h" << "120 mi";
        QTest::newRow("energy") << "5 kW * 3 h" << "15 kWh";
        QTest::newRow("sum") << "5 ft + 6 in" << "5.5 ft";
        QTest::newRow("rate") << "$30/h * 8 h" << "$240.00";
    }

    void unitsCombineThroughArithmetic() {
        QFETCH(QString, query);
        QFETCH(QString, answer);
        QCOMPARE(result(query), answer);
    }

    void currenciesUseTheRatesAndNeedThemOnlyToConvert() {
        QCOMPARE(result("10 usd to eur"), QString("€8.91"));
        QCOMPARE(result("€30 in £"), QString("£25.26"));
        QCOMPARE(result("1000 yen to usd"), QString("$6.32"));

        Calculator::Env without = env();
        without.rates.reset();
        bool wants = false;
        QVERIFY(!Calculator::evaluate("10 usd to eur", without, &wants));
        QVERIFY2(wants, "a conversion asks for the rates");
        QCOMPARE(result("$30 + 20%", without), QString("$36.00"));
        Calculator::evaluate("$30 + 20%", without, &wants);
        QVERIFY2(!wants, "one currency needs no rates");

        // Answered, a conversion still says it used them, so old ones are renewed.
        Calculator::evaluate("10 usd to eur", env(), &wants);
        QVERIFY(wants);
        // A currency the rates lack.
        QVERIFY(!calc("10 chf to eur"));
    }

    void datesAndDurations() {
        QCOMPARE(result("3 days from now"), QString("Thursday, 22 October 2026 at 4:06 PM"));
        QCOMPARE(result("2 weeks ago"), QString("Monday, 5 October 2026 at 4:06 PM"));
        QCOMPARE(result("days until christmas"), QString("67 days")); // whole days across the clock change
        QCOMPARE(result("christmas - today"), QString("67 days"));
        QCOMPARE(result("2026-12-25 + 1 week"), QString("Friday, 1 January 2027"));
        QCOMPARE(result("next friday + 1 day"), QString("Saturday, 24 October 2026"));
        QCOMPARE(calc("christmas - today")->kind, QString("date"));
        QCOMPARE(calc("tomorrow + 1 day")->resultCaption, QString("In 2 days"));
        QCOMPARE(result("dec 25, 2026 - 2026-12-01"), QString("24 days"));
        QCOMPARE(result("3pm + 2 hours"), QString("Monday, 19 October 2026 at 5:00 PM"));
    }

    void timeZones() {
        QCOMPARE(result("time in tokyo"), QString("5:06 AM (+1 day)"));
        QCOMPARE(result("tokyo time"), QString("5:06 AM (+1 day)"));
        QCOMPARE(result("3pm london to new york"), QString("10:00 AM"));
        QCOMPARE(result("3pm in tokyo"), QString("4:00 AM (+1 day)"));
        Calculator::Env clock24 = env();
        clock24.hour12 = false;
        QCOMPARE(result("15:00 utc in nyc", clock24), QString("11:00"));

        const auto tokyo = calc("time in tokyo");
        QCOMPARE(tokyo->kind, QString("time"));
        QCOMPARE(tokyo->copy, QString("5:06 AM"));
        QCOMPARE(tokyo->inputCaption, QString("Current Time"));
        QCOMPARE(tokyo->resultCaption, QString("Tuesday, 20 October · Tokyo (UTC+9)"));
        QCOMPARE(calc("3pm london to new york")->inputCaption, QString("Monday, 19 October · London (UTC+1)"));
        QCOMPARE(calc("time in kathmandu")->resultCaption.section('(', 1), QString("UTC+5:45)"));
    }

    void bases() {
        QCOMPARE(result("255 to hex"), QString("0xFF"));
        QCOMPARE(result("10 in binary"), QString("0b1010"));
        QCOMPARE(result("0xff + 1"), QString("256"));
        QCOMPARE(result("0xff"), QString("255"));
        QCOMPARE(result("1234 to sci"), QString("1.234e3"));
        QCOMPARE(calc("255 to hex")->resultCaption, QString("Hexadecimal"));
        QCOMPARE(calc("255 to hex")->inputCaption, QString("Number"));
    }

    void captionsAndCopyText() {
        const auto feet = calc("5 ft to cm");
        QCOMPARE(feet->inputCaption, QString("Feet"));
        QCOMPARE(feet->resultCaption, QString("Centimeters"));
        QCOMPARE(feet->copy, QString("152.4 cm"));
        QCOMPARE(feet->kind, QString("conversion"));
        QCOMPARE(calc("1000 + 234")->resultCaption, QString("One Thousand Two Hundred Thirty-four"));
        QCOMPARE(calc("1000 + 234")->copy, QString("1234")); // copy has no grouping
        QCOMPARE(calc("1000 + 234")->inputCaption, QString("Expression"));
        QCOMPARE(Calculator::numberWords(-21), QString("Minus Twenty-one"));
        QCOMPARE(calc("16px to rem")->resultCaption, QString("Rem"));
        QCOMPARE(calc("10 usd to eur")->inputCaption, QString("US Dollar (USD)"));
        QCOMPARE(calc("10 usd to eur")->resultCaption, QString("Euro (EUR)"));
        QCOMPARE(calc("10 usd to eur")->copy, QString("€8.91"));
        QCOMPARE(calc("$5k + 10%")->copy, QString("$5500.00"));
        QCOMPARE(calc("90 min to hours")->copy, QString("1.5 hours"));
        QCOMPARE(calc("20% of 50")->inputCaption, QString("Percentage"));
        QCOMPARE(calc("50 as a % of 200")->resultCaption, QString("Percent"));
        QCOMPARE(calc("3 days from now")->resultCaption, QString("In 3 days"));
    }

    void everyUnitHasACaption() { QCOMPARE(Calculator::uncaptionedUnits(), QStringList()); }

    void mixedUnitsAddUp() {
        QCOMPARE(result("5 ft 3 in"), QString("5.25 ft"));
        QCOMPARE(result("5 ft 3 in to cm"), QString("160.02 cm"));
        QCOMPARE(result("1 m 50 cm"), QString("1.5 m"));
        QCOMPARE(result("1 h 30 min + 45 min"), QString("2.25 hours"));
        QCOMPARE(result("3 days 4 hours from now"), QString("Thursday, 22 October 2026 at 8:06 PM"));
        for (const char *q : {"2 kg 3", "10 usd 5 usd", "100 °F 3 °C"})
            QVERIFY2(!calc(QString::fromUtf8(q)), q);
    }

    void workTimeAndRemsFollowTheSettings() {
        QCOMPARE(result("40 hours in work days"), QString("5 work days"));
        QCOMPARE(result("2 work weeks to hours"), QString("80 hours"));
        Calculator::Env shorter = env();
        shorter.workHoursPerDay = 7.5;
        QCOMPARE(result("15 hours in workdays", shorter), QString("2 work days"));
        Calculator::Env rem = env();
        rem.remToPx = 10;
        QCOMPARE(result("16px to rem", rem), QString("1.6 rem"));
        QVERIFY2(!calc("3 workdays from now"), "work days are not calendar days");
    }

    void unixTimestamps() {
        const auto stamp = calc("unix 1700000000");
        QVERIFY(stamp);
        QCOMPARE(stamp->result, QString("Tuesday, 14 November 2023 at 5:13 PM"));
        QCOMPARE(stamp->inputCaption, QString("Unix Timestamp"));
        QCOMPARE(result("1700000000 to date"), stamp->result);
        QCOMPARE(result("1700000000000 to date"), stamp->result); // 13 digits are milliseconds
        QCOMPARE(result("timestamp 1700000000"), stamp->result);
        const auto now = calc("now to unix");
        const QString seconds = QString::number(Now / 1000);
        QCOMPARE(now->result, seconds);
        QCOMPARE(now->copy, seconds);
        QCOMPARE(now->resultCaption, QString("Unix Timestamp"));
        QCOMPARE(result("unix time"), seconds);
        QCOMPARE(result("unix now"), seconds);
        QCOMPARE(result("2023-11-14 to unix"), QString("1699938000"));
    }

    void colorsAreWrittenInAnotherForm() {
        QCOMPARE(result("#ff8800 to rgb"), QString("rgb(255, 136, 0)"));
        QCOMPARE(result("#F80 in hsl"), QString("hsl(32, 100%, 50%)"));
        QCOMPARE(result("rgb(255 136 0) as hex"), QString("#ff8800"));
        QCOMPARE(result("hsl(32, 100%, 50%) to hex"), QString("#ff8800"));
        // Grey has no hue of its own.
        QCOMPARE(result("rgb(128,128,128) to hsl"), QString("hsl(0, 0%, 50%)"));

        // The answer says which colour it is, so it can be shown.
        const auto converted = calc("#ff8800 to rgb");
        QCOMPARE(converted->copy, QString("rgb(255, 136, 0)"));
        QCOMPARE(converted->color, QString("#ff8800"));
        QCOMPARE(converted->kind, QString("color"));
        QCOMPARE(converted->resultCaption, QString("RGB"));
        QVERIFY(calc("6*7")->color.isEmpty());

        // A colour on its own is shown in the other forms.
        const auto bare = calc("#FF8800");
        QVERIFY(bare);
        QCOMPARE(bare->result, QString("rgb(255, 136, 0)"));
        QCOMPARE(bare->resultCaption, QString("hsl(32, 100%, 50%)"));
        QCOMPARE(bare->color, QString("#ff8800"));
        QVERIFY(!calc("hsl(400, 50%, 50%) to rgb"));
    }

    void theLanguageShowsNumbersAndDatesItsWay() {
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        QCOMPARE(result("1000 * 1234.5"), QString("1.234.500"));
        QCOMPARE(result("1/4"), QString("0,25"));
        QCOMPARE(calc("1/4")->copy, QString("0.25"));
        QCOMPARE(Calculator::numberWords(1234), QString("Eintausendzweihundertvierunddreißig"));
        QCOMPARE(Calculator::numberWords(1001), QString("Eintausendeins"));
        QCOMPARE(Calculator::numberWords(2000021), QString("Zwei Millionen einundzwanzig"));
        QLocale::setDefault(QLocale(QLocale::Danish, QLocale::Denmark));
        QCOMPARE(Calculator::numberWords(1234), QString("Et tusind to hundrede og fireogtredive"));
        QCOMPARE(Calculator::numberWords(1003), QString("Et tusind og tre"));
        QCOMPARE(Calculator::numberWords(75), QString("Femoghalvfjerds"));
        QLocale::setDefault(QLocale(QLocale::French, QLocale::France));
        QCOMPARE(Calculator::numberWords(12), QString());
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    }

    void historyIsNewestFirstUniquePrunedAndCapped() {
        using Calculator::HistoryEntry;
        QList<HistoryEntry> h;
        h = Calculator::pushHistory(h, {"1", "2+2", "4", "4", "math"}, Now - 100LL * 86400000);
        h = Calculator::pushHistory(h, {"2", "5 ft to cm", "152.4 cm", "152.4 cm", "conversion"}, Now);
        QCOMPARE(h.size(), 1); // the 100-day-old entry is gone
        QCOMPARE(h[0].id, QString("2"));
        h = Calculator::pushHistory(h, {"3", "3*3", "9", "9", "math"}, Now);
        h = Calculator::pushHistory(h, {"4", "5 ft to cm", "152.4 cm", "152.4 cm", "conversion"}, Now);
        QCOMPARE(h.size(), 2);
        QCOMPARE(h[0].id, QString("4"));
        QCOMPARE(h[1].id, QString("3"));
        QCOMPARE(h[0].createdAt, Now);
        const auto found = Calculator::filterHistory(h, "cm");
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0].id, QString("4"));
        QList<HistoryEntry> big;
        for (int i = 0; i < Calculator::HistoryLimit + 5; ++i)
            big = Calculator::pushHistory(big, {QString::number(i), "q" + QString::number(i), "", "", "math"}, Now);
        QCOMPARE(big.size(), Calculator::HistoryLimit);
    }

    void theBanksRatesAreRead() {
        const QByteArray xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><gesmes:Envelope xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
            "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\"><gesmes:subject>Reference rates</gesmes:subject>"
            "<Cube><Cube time=\"2026-10-19\"><Cube currency=\"USD\" rate=\"1.1225\"/><Cube currency=\"JPY\" rate=\"177.63\"/>"
            "<Cube currency=\"bad\" rate=\"1\"/><Cube currency=\"GBP\" rate=\"-1\"/></Cube></Cube></gesmes:Envelope>";
        const auto rates = Calculator::readEcbRates(xml);
        QVERIFY(rates);
        QCOMPARE(rates->base, QString("EUR"));
        QCOMPARE(rates->date, QDate(2026, 10, 19));
        QCOMPARE(rates->perBase.size(), 2);
        QCOMPARE(rates->perBase.value("JPY"), 177.63);
        QVERIFY(!Calculator::readEcbRates("<html>not the bank</html>"));
        QVERIFY(!Calculator::readEcbRates(""));
    }
};

QTEST_MAIN(CalculatorTests)
#include "calculator_tests.moc"
