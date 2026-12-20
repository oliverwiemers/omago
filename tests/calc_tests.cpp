#include <QDateTime>
#include <QLocale>
#include <QScopeGuard>
#include <QTimeZone>
#include <QtTest>

#include "calc.h"

namespace {

// The moment every test without one of its own works from: a Monday noon in
// a year that isn't the current one, so an answer taken from the real clock
// would show as a wrong number.
QDateTime monday() { return QDateTime(QDate(2025, 3, 10), QTime(12, 0), QTimeZone::UTC); }

QDateTime utc(int year, int month, int day, int hour) {
    return QDateTime(QDate(year, month, day), QTime(hour, 0), QTimeZone::UTC);
}

// The answer for pasting, or a null string when the text is left alone.
QString plain(const QString &text, const QDateTime &now = monday()) {
    const auto result = Calc::evaluate(text, now);
    return result ? result->plain : QString();
}

// The answer as it is shown, or a null string when the text is left alone.
QString display(const QString &text, const QDateTime &now = monday()) {
    const auto result = Calc::evaluate(text, now);
    return result ? result->display : QString();
}

bool leftAlone(const QString &text) { return !Calc::evaluate(text, monday()).has_value(); }

// Qt's time and date formats follow the CLDR release it ships with (the
// space before "PM" has changed before), so the tests ask the locale for
// the text rather than spell it out.
QString shortTime(int hour, int minute) { return QLocale().toString(QTime(hour, minute), QLocale::ShortFormat); }

QString longDate(int year, int month, int day) { return QLocale().toString(QDate(year, month, day), QLocale::LongFormat); }

} // namespace

class CalcTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates)); }

    void sumsProductsRemaindersAndFactorialsAreWorkedOut() {
        const auto sum = Calc::evaluate("1 + 2", monday());
        QVERIFY(sum.has_value());
        QCOMPARE(sum->display, QString("3"));
        QCOMPARE(sum->plain, QString("3"));
        QCOMPARE(sum->label, QString("1 + 2"));

        QCOMPARE(plain("7 - 10"), QString("-3"));
        QCOMPARE(plain("6 * 7"), QString("42"));
        QCOMPARE(plain("10 / 4"), QString("2.5"));
        QCOMPARE(plain("10 mod 3"), QString("1"));
        QCOMPARE(plain("5!"), QString("120"));
        QCOMPARE(plain("2 * -3"), QString("-6"));
        QCOMPARE(plain("5 - -3"), QString("8"));
        QCOMPARE(plain("  1+2  "), QString("3"));
        // Only whole numbers from zero up have a factorial.
        QVERIFY(leftAlone("3.5!"));
    }

    void multiplicationBindsTighterThanAddition() {
        QCOMPARE(plain("2 + 3 * 4"), QString("14"));
        QCOMPARE(plain("(2 + 3) * 4"), QString("20"));
        QCOMPARE(plain("10 - 4 - 3"), QString("3"));
        QCOMPARE(plain("100 / 10 / 2"), QString("5"));
        QCOMPARE(plain("2 * (3 + (4 - 1))"), QString("12"));
    }

    void powersBindTighterThanASignAndGroupFromTheRight() {
        QCOMPARE(plain("2 ^ 10"), QString("1024"));
        QCOMPARE(plain("2**10"), QString("1024"));
        QCOMPARE(plain("-2^2"), QString("-4"));
        QCOMPARE(plain("(-2)^2"), QString("4"));
        // 2^(3^2), not (2^3)^2, which would be 64.
        QCOMPARE(plain("2^3^2"), QString("512"));
        QCOMPARE(plain("2^-1"), QString("0.5"));
        QCOMPARE(plain("2 * 3^2"), QString("18"));
    }

    void percentagesReadAsOnAPriceTag() {
        QCOMPARE(plain("50 + 20%"), QString("60"));
        QCOMPARE(plain("50 - 20%"), QString("40"));
        QCOMPARE(plain("20% of 50"), QString("10"));
        QCOMPARE(plain("20% off 50"), QString("40"));
        QCOMPARE(plain("200 * 10%"), QString("20"));
        QCOMPARE(plain("20% of 50 + 5"), QString("15"));
        // "of" belongs to a percentage; after a plain number it means nothing.
        QVERIFY(leftAlone("5 of 10"));
    }

    void functionsTakeTheirArgumentsInBrackets() {
        QCOMPARE(plain("sqrt(16)"), QString("4"));
        QCOMPARE(plain("cbrt(27)"), QString("3"));
        QCOMPARE(plain("abs(-3)"), QString("3"));
        QCOMPARE(plain("round(2.5)"), QString("3"));
        QCOMPARE(plain("floor(2.7)"), QString("2"));
        QCOMPARE(plain("ceil(2.1)"), QString("3"));
        QCOMPARE(plain("log(100)"), QString("2"));
        QCOMPARE(plain("log2(8)"), QString("3"));
        QCOMPARE(plain("ln(e)"), QString("1"));
        QCOMPARE(plain("exp(0)"), QString("1"));
        QCOMPARE(plain("max(1, 5, 3)"), QString("5"));
        QCOMPARE(plain("min(4, 2)"), QString("2"));
        QCOMPARE(plain("SQRT(16) + 1"), QString("5"));
        QCOMPARE(plain("sqrt(3^2 + 4^2)"), QString("5"));

        // Angles are in radians, and the sine of pi is zero rather than the
        // 1.2e-16 floating point makes of it.
        QCOMPARE(plain("cos(0)"), QString("1"));
        QCOMPARE(plain("sin(pi / 2)"), QString("1"));
        QCOMPARE(plain("sin(pi)"), QString("0"));

        QVERIFY(leftAlone("sqrt 16"));
        QVERIFY(leftAlone("sqrt()"));
        QVERIFY(leftAlone("sqrt(1, 2)"));
        QVERIFY(leftAlone("launch(2)"));
    }

    void constantsHaveTheirValues() {
        QCOMPARE(plain("pi"), QString("3.14159265359"));
        QCOMPARE(plain("tau"), QString("6.28318530718"));
        QCOMPARE(plain("e + 0"), QString("2.71828182846"));
        QCOMPARE(plain("PI"), QString("3.14159265359"));
    }

    void aNumberBesideANameOrABracketMultiplies() {
        QCOMPARE(plain("2 pi"), QString("6.28318530718"));
        QCOMPARE(plain("2pi"), QString("6.28318530718"));
        QCOMPARE(plain("2(3 + 4)"), QString("14"));
        QCOMPARE(plain("(1 + 2)(3 + 4)"), QString("21"));
        QCOMPARE(plain("2 sqrt(16)"), QString("8"));
        // Two numbers side by side are not a product, just two numbers.
        QVERIFY(leftAlone("3 4"));
    }

    void pastedSignsAndATrailingEqualsAreUnderstood() {
        QCOMPARE(plain("6 × 7"), QString("42"));
        QCOMPARE(plain("2 · 3"), QString("6"));
        QCOMPARE(plain("8 ÷ 2"), QString("4"));
        QCOMPARE(plain("5 − 3"), QString("2"));
        QCOMPARE(plain("1 + 2 ="), QString("3"));
    }

    void hexBinaryAndOctalNumbersAreRead() {
        QCOMPARE(plain("0xff"), QString("255"));
        QCOMPARE(plain("0XFF"), QString("255"));
        QCOMPARE(plain("0b1010"), QString("10"));
        QCOMPARE(plain("0o17"), QString("15"));
        QCOMPARE(plain("0xff + 1"), QString("256"));
        QCOMPARE(plain("0b11 * 0x10"), QString("48"));

        QVERIFY(leftAlone("0xzz"));
        QVERIFY(leftAlone("0b102"));
        QVERIFY(leftAlone("0x"));
    }

    void numbersConvertToOtherBases() {
        const auto hex = Calc::evaluate("255 in hex", monday());
        QVERIFY(hex.has_value());
        QCOMPARE(hex->display, QString("0xFF"));
        QCOMPARE(hex->plain, QString("0xFF"));
        QCOMPARE(hex->label, QString("255 in hex"));

        QCOMPARE(plain("255 to binary"), QString("0b11111111"));
        QCOMPARE(plain("8 as oct"), QString("0o10"));
        QCOMPARE(plain("0xff in decimal"), QString("255"));
        QCOMPARE(plain("0b1010 to hex"), QString("0xA"));
        QCOMPARE(plain("10 + 5 in hex"), QString("0xF"));
        QCOMPARE(plain("-255 in hex"), QString("-0xFF"));
        QCOMPARE(plain("255 IN HEX"), QString("0xFF"));
        // Only whole numbers have digits in another base.
        QVERIFY(leftAlone("2.5 in hex"));
    }

    void unitsConvert_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("shown");
        QTest::addColumn<QString>("pasted");

        QTest::newRow("length, imperial to metric") << "5 ft to cm" << "152.4 cm" << "152.4";
        QTest::newRow("length, metric to imperial") << "10 km in mi" << "6.21371192237 mi" << "6.21371192237";
        QTest::newRow("length, within metric") << "1500 m to km" << "1.5 km" << "1.5";
        QTest::newRow("length, spelled out") << "5 feet in inches" << "60 in" << "60";
        QTest::newRow("mass, metric to imperial") << "1 kg to lb" << "2.20462262185 lb" << "2.20462262185";
        QTest::newRow("mass, imperial to metric") << "1 lb to g" << "453.59237 g" << "453.59237";
        QTest::newRow("time, minutes to hours") << "90 min to h" << "1.5 h" << "1.5";
        QTest::newRow("time, spelled out") << "1 day in hours" << "24 h" << "24";
        QTest::newRow("volume, within metric") << "1 l to ml" << "1,000 ml" << "1000";
        QTest::newRow("volume, kitchen to metric") << "1 cup to ml" << "236.5882365 ml" << "236.5882365";
        QTest::newRow("speed, metric to imperial") << "100 km/h to mph" << "62.1371192237 mph" << "62.1371192237";
        QTest::newRow("speed, imperial to metric") << "60 mph to km/h" << "96.56064 km/h" << "96.56064";
        QTest::newRow("area") << "1 ha to m2" << "10,000 m2" << "10000";
        QTest::newRow("angle, degrees to radians") << "180 deg to rad" << "3.14159265359 rad" << "3.14159265359";
        QTest::newRow("angle, radians to degrees") << "pi rad to deg" << "180 deg" << "180";
        QTest::newRow("data, decimal") << "1 gb to mb" << "1,000 MB" << "1000";
        QTest::newRow("data, binary") << "1 gib to mib" << "1,024 MiB" << "1024";
        QTest::newRow("data, binary to decimal") << "1 gib to mb" << "1,073.741824 MB" << "1073.741824";
        QTest::newRow("data, bytes to bits") << "1 byte to bits" << "8 bit" << "8";
    }

    void unitsConvert() {
        QFETCH(QString, text);
        QFETCH(QString, shown);
        QFETCH(QString, pasted);

        const auto result = Calc::evaluate(text, monday());
        QVERIFY(result.has_value());
        QCOMPARE(result->display, shown);
        QCOMPARE(result->plain, pasted);
        QCOMPARE(result->label, text);
    }

    void inchesConvertThoughInAlsoJoinsTheTwoSides() {
        QCOMPARE(display("5 in to cm"), QString("12.7 cm"));
        QCOMPARE(plain("12 in to ft"), QString("1"));
        QCOMPARE(plain("1 in in cm"), QString("2.54"));
        QCOMPARE(plain("5 cm to in"), QString("1.96850393701"));
        QCOMPARE(plain("5 cm in in"), QString("1.96850393701"));
        QCOMPARE(display("254 cm as in"), QString("100 in"));
    }

    void temperaturesConvertWithTheirOffsets() {
        QCOMPARE(display("100 c to f"), QString("212 °F"));
        QCOMPARE(display("32 f to c"), QString("0 °C"));
        QCOMPARE(display("0 c to k"), QString("273.15 K"));
        QCOMPARE(plain("-40 c to f"), QString("-40"));
        QCOMPARE(plain("98.6 f to c"), QString("37"));
        QCOMPARE(plain("0 k to c"), QString("-273.15"));
        QCOMPARE(plain("100 °c to °f"), QString("212"));
        QCOMPARE(plain("20 celsius in fahrenheit"), QString("68"));
    }

    void theAmountToConvertCanBeWorkedOutFirst() {
        QCOMPARE(plain("2 * 3 ft to in"), QString("72"));
        QCOMPARE(plain("1/2 mi to m"), QString("804.672"));
        QCOMPARE(plain("(1 + 2) km to m"), QString("3000"));
        QCOMPARE(plain("5ft to cm"), QString("152.4"));
        QCOMPARE(plain("5 FT TO CM"), QString("152.4"));
    }

    void stylesheetSizesConvertAtSixteenPixelsARem() {
        QCOMPARE(plain("24 px to rem"), QString("1.5"));
        QCOMPARE(display("2 rem in px"), QString("32 px"));
        QCOMPARE(plain("1.5em to px"), QString("24"));
    }

    void severalOfOneKindAreAddedUp() {
        QCOMPARE(plain("5 ft 3 in to cm"), QString("160.02"));
        QCOMPARE(plain("1h 30min to min"), QString("90"));
        QCOMPARE(plain("2 kg 500 g in lb"), QString("5.51155655462"));
        // Only quantities, all of one kind.
        QVERIFY(leftAlone("5 ft and 3 in to cm"));
        QVERIFY(leftAlone("5 ft 3 kg to cm"));
        QVERIFY(leftAlone("5 c 3 f to k"));
    }

    void unitsOfDifferentKindsDoNotConvert() {
        QVERIFY(leftAlone("5 kg to cm"));
        QVERIFY(leftAlone("5 c to km"));
        QVERIFY(leftAlone("5 apples to cm"));
        QVERIFY(leftAlone("5 ft to bananas"));
        QVERIFY(leftAlone("ft to cm"));
        QVERIFY(leftAlone("5 ft to"));
    }

    void displayFollowsTheLanguageAndPlainDoesNot() {
        QCOMPARE(display("1234.5 + 1"), QString("1,235.5"));
        QCOMPARE(plain("1234.5 + 1"), QString("1235.5"));
        QCOMPARE(display("-1234.5 - 1"), QString("-1,235.5"));
        QCOMPARE(display("1000000 * 3"), QString("3,000,000"));

        // The other tests rely on the locale set for the whole run, so it is
        // put back even when a line here fails.
        const auto restore = qScopeGuard([] { QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates)); });
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        QCOMPARE(display("1234.5 + 1"), QString("1.235,5"));
        QCOMPARE(plain("1234.5 + 1"), QString("1235.5"));
        QCOMPARE(display("1 gb to mb"), QString("1.000 MB"));
        QCOMPARE(plain("1 gb to mb"), QString("1000"));
    }

    void roundingNoiseIsNotShown() {
        QCOMPARE(plain("0.1 + 0.2"), QString("0.3"));
        QCOMPARE(plain("1 / 3"), QString("0.333333333333"));
        QCOMPARE(plain("1.10 * 3"), QString("3.3"));
        QCOMPARE(plain("5 - 5"), QString("0"));
        QCOMPARE(plain("0 * -1"), QString("0"));
    }

    void whatHasNoAnswerGivesNoResult() {
        QVERIFY(leftAlone("1 / 0"));
        QVERIFY(leftAlone("sqrt(-1)"));
        QVERIFY(leftAlone("ln(0)"));
        QVERIFY(leftAlone("1 +"));
        QVERIFY(leftAlone("* 2"));
        QVERIFY(leftAlone("(1 + 2"));
        QVERIFY(leftAlone("1 + 2)"));
        QVERIFY(leftAlone("2 * * 3"));
        QVERIFY(leftAlone("1 + 2 = 3"));
    }

    void bareNumbersAreLeftAlone() {
        QVERIFY(leftAlone("42"));
        QVERIFY(leftAlone("3.14"));
        QVERIFY(leftAlone("-5"));
        QVERIFY(leftAlone("+5"));
        QVERIFY(leftAlone("(42)"));
        QVERIFY(leftAlone("1e3"));
        QVERIFY(leftAlone("42 ="));
        QVERIFY(leftAlone("50%"));
        QVERIFY(leftAlone("1.2.3"));
    }

    void plainTextIsLeftAlone() {
        QVERIFY(leftAlone(""));
        QVERIFY(leftAlone("   "));
        QVERIFY(leftAlone("hello"));
        QVERIFY(leftAlone("hello world"));
        QVERIFY(leftAlone("firefox"));
        QVERIFY(leftAlone("foo-bar"));
        QVERIFY(leftAlone("e-mail"));
        // The first letter of a word, not yet Euler's number.
        QVERIFY(leftAlone("e"));
        QVERIFY(leftAlone("E"));
        QVERIFY(leftAlone("c++"));
        QVERIFY(leftAlone("/usr/bin"));
        QVERIFY(leftAlone("~/notes.txt"));
        QVERIFY(leftAlone("https://example.com"));
        QVERIFY(leftAlone("notes to self"));
        QVERIFY(leftAlone("log in"));
        QVERIFY(leftAlone("time"));
        QVERIFY(leftAlone("days"));

        // A pasted wall of text is not a sum, however it reads.
        const QString sum = QString("1 + ").repeated(60) + "1";
        QVERIFY(sum.size() > 200);
        QVERIFY(leftAlone(sum));
        QCOMPARE(plain(QString("1 + ").repeated(40) + "1"), QString("41"));
    }

    void daysUntilCountToTheNextSuchDay() {
        const auto result = Calc::evaluate("days until march 15", monday());
        QVERIFY(result.has_value());
        QCOMPARE(result->plain, QString("5"));
        QVERIFY2(result->display.startsWith("5 "), qPrintable(result->display));
        QCOMPARE(result->label, longDate(2025, 3, 10) + " – " + longDate(2025, 3, 15));

        QCOMPARE(plain("days until tomorrow"), QString("1"));
        QCOMPARE(plain("days until today"), QString("0"));
        QCOMPARE(plain("days till march 15"), QString("5"));
        QCOMPARE(plain("days to march 15"), QString("5"));
        // March 1 has passed this year, so the next one is meant.
        QCOMPARE(plain("days until march 1"), QString("356"));
        QCOMPARE(plain("days until march 10"), QString("0"));
    }

    void daysSinceCountFromTheLastSuchDay() {
        QCOMPARE(plain("days since march 1"), QString("9"));
        QCOMPARE(plain("days since yesterday"), QString("1"));
        QCOMPARE(plain("days since january 1"), QString("68"));
        // March 15 is still to come this year, so last year's is meant.
        QCOMPARE(plain("days since march 15"), QString("360"));

        const auto result = Calc::evaluate("days since march 1", monday());
        QVERIFY(result.has_value());
        QCOMPARE(result->label, longDate(2025, 3, 1) + " – " + longDate(2025, 3, 10));
    }

    void daysBetweenCountFromOneDateToTheOther() {
        QCOMPARE(plain("days between 2025-01-01 and 2025-12-31"), QString("364"));
        QCOMPARE(plain("days from 2024-02-01 to 2024-03-01"), QString("29"));
        QCOMPARE(plain("days between april 1 and april 15"), QString("14"));
        // The second date follows the first, into the next year if need be.
        QCOMPARE(plain("days between december 25 and january 5"), QString("11"));
    }

    void datesCanBeWrittenSeveralWays() {
        QCOMPARE(plain("days until 2025-12-25"), QString("290"));
        QCOMPARE(plain("days until december 25"), QString("290"));
        QCOMPARE(plain("days until dec 25"), QString("290"));
        QCOMPARE(plain("days until 25 dec"), QString("290"));
        QCOMPARE(plain("days until dec 25th"), QString("290"));
        QCOMPARE(plain("Days Until December 25"), QString("290"));

        QCOMPARE(plain("days until dec 25, 2027"), QString("1020"));
        // The count is shown the way the language groups its digits.
        QVERIFY2(display("days until dec 25, 2027").startsWith("1,020 "), qPrintable(display("days until dec 25, 2027")));
    }

    void whatIsNotADateGivesNoResult() {
        QVERIFY(leftAlone("days until february 30"));
        QVERIFY(leftAlone("days until 2025-13-01"));
        QVERIFY(leftAlone("days until someday"));
        QVERIFY(leftAlone("days to christmas"));
        QVERIFY(leftAlone("days until"));
        QVERIFY(leftAlone("days between march 1"));
    }

    void aDateOnTheFarSideOfTodayCountsBelowZero() {
        // A date written out in full is taken as it stands, even when
        // "until" looks back at it or "since" looks ahead.
        const auto past = Calc::evaluate("days until 2025-03-01", monday());
        QVERIFY(past.has_value());
        QCOMPARE(past->plain, QString("-9"));
        QVERIFY2(past->display.startsWith("-9 "), qPrintable(past->display));
        QVERIFY2(!past->display.contains('%'), qPrintable(past->display));

        QCOMPARE(plain("days since 2025-03-15"), QString("-5"));
        QVERIFY2(display("days since tomorrow").startsWith("-1 "), qPrintable(display("days since tomorrow")));
    }

    void aDateIsCountedForwardOrBack() {
        // From Monday, 10 March 2025.
        QCOMPARE(plain("3 days from now"), QString("2025-03-13"));
        QCOMPARE(plain("in 3 days"), QString("2025-03-13"));
        QCOMPARE(plain("2 weeks ago"), QString("2025-02-24"));
        QCOMPARE(plain("1 month from today"), QString("2025-04-10"));
        QCOMPARE(plain("1 year ago"), QString("2024-03-10"));
        QCOMPARE(plain("10 days after march 1"), QString("2025-03-11"));
        QCOMPARE(plain("2 weeks before 2025-12-25"), QString("2025-12-11"));
        QCOMPARE(display("in 3 days"), longDate(2025, 3, 13));
        QVERIFY(leftAlone("3 days"));
        QVERIFY(leftAlone("3 days after"));
        QVERIFY(leftAlone("3 days from now on"));
        // Days in another unit are still a conversion.
        QCOMPARE(plain("3 days in hours"), QString("72"));
    }

    void unixTimeIsReadAndWritten() {
        QCOMPARE(plain("now in unix"), QString::number(monday().toSecsSinceEpoch()));
        QCOMPARE(plain("unix 1700000000"), QString("2023-11-14T22:13:20Z"));
        QCOMPARE(plain("2025-03-10 to unix", utc(2025, 3, 10, 12)), QString("1741564800"));
        QVERIFY(leftAlone("unix banana"));
    }

    void timeInACityIsWorkedOutFromNow() {
        const QDateTime winterNoon = utc(2025, 1, 15, 12);

        const auto tokyo = Calc::evaluate("time in tokyo", winterNoon);
        QVERIFY(tokyo.has_value());
        QCOMPARE(tokyo->display, shortTime(21, 0));
        QCOMPARE(tokyo->plain, shortTime(21, 0));
        QCOMPARE(tokyo->label, "Asia/Tokyo · " + longDate(2025, 1, 15));

        QCOMPARE(display("time in berlin", winterNoon), shortTime(13, 0));
        QCOMPARE(display("time in utc", winterNoon), shortTime(12, 0));
        QCOMPARE(display("time in gmt", winterNoon), shortTime(12, 0));
        QCOMPARE(display("time in kolkata", winterNoon.addSecs(15 * 60)), shortTime(17, 45));

        // A zone is named America/New_York; the user writes it as a place.
        const auto newYork = Calc::evaluate("Time in New York", winterNoon);
        QVERIFY(newYork.has_value());
        QCOMPARE(newYork->display, shortTime(7, 0));
        QCOMPARE(newYork->label, "America/New York · " + longDate(2025, 1, 15));
        QCOMPARE(display("time  in   tokyo ", winterNoon), shortTime(21, 0));
    }

    void aTimeOfDayIsTakenFromOneZoneToAnother() {
        const QDateTime winterNoon = utc(2025, 1, 15, 12);
        // Into the local zone, which the tests keep at UTC: 9 pm on the US
        // west coast tomorrow is early the day after here.
        const auto pacific = Calc::evaluate("9 pm PST tomorrow", winterNoon);
        QVERIFY(pacific.has_value());
        QCOMPARE(pacific->display, shortTime(5, 0));
        QCOMPARE(pacific->label, longDate(2025, 1, 17));
        QCOMPARE(display("9pm pst", winterNoon), shortTime(5, 0));
        QCOMPARE(display("21:00 PST", winterNoon), shortTime(5, 0));

        // From the local zone to a city, and between two named ones.
        const auto tokyo = Calc::evaluate("15:00 in tokyo", winterNoon);
        QVERIFY(tokyo.has_value());
        QCOMPARE(tokyo->display, shortTime(0, 0));
        QCOMPARE(tokyo->label, "Asia/Tokyo · " + longDate(2025, 1, 16));
        QCOMPARE(display("12 am CET to UTC", winterNoon), shortTime(23, 0));

        // PT follows the zone into summer time; PST says it is winter time.
        const QDateTime summerNoon = utc(2025, 7, 15, 12);
        const auto berlin = Calc::evaluate("9:30pm PT in Berlin", summerNoon);
        QVERIFY(berlin.has_value());
        QCOMPARE(berlin->display, shortTime(6, 30));
        QCOMPARE(berlin->label, "Europe/Berlin · " + longDate(2025, 7, 16));
        QCOMPARE(display("9:30pm PST in Berlin", summerNoon), shortTime(7, 30));

        // A bare hour is a number, and a time with nowhere to go, or to a
        // unit rather than a place, is left alone.
        QVERIFY(leftAlone("9 pst"));
        QVERIFY(leftAlone("10 am"));
        QVERIFY(leftAlone("13 pm in tokyo"));
        QVERIFY(leftAlone("9 pm in narnia"));
        QVERIFY(leftAlone("5 pm to cm"));
    }

    void currenciesAreConvertedAtTheCentralBanksRate() {
        const auto clear = qScopeGuard([] { Calc::setRates({}, QDate()); });
        // Without rates, nothing is guessed, but the wish is noticed.
        QVERIFY(!Calc::hasRates());
        QVERIFY(leftAlone("10 dkk in usd"));
        QVERIFY(Calc::wantsRates("10 dkk in usd"));
        QVERIFY(Calc::wantsRates("€25 to SEK"));
        QVERIFY(!Calc::wantsRates("10 km in mi"));
        QVERIFY(!Calc::wantsRates("10 abc in usd"));
        QVERIFY(!Calc::wantsRates("€25 eur in usd"));

        QDate day;
        const QHash<QString, double> rates = Calc::readRates(
            "<gesmes:Envelope xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\">"
            "<Cube><Cube time=\"2025-03-07\"><Cube currency=\"USD\" rate=\"1.05\"/><Cube currency=\"DKK\" rate=\"7.46\"/>"
            "<Cube currency=\"XXX\" rate=\"2\"/></Cube></Cube></gesmes:Envelope>",
            &day);
        QCOMPARE(rates, (QHash<QString, double>{{"USD", 1.05}, {"DKK", 7.46}}));
        QCOMPARE(day, QDate(2025, 3, 7));
        QVERIFY(Calc::readRates("not the file", &day).isEmpty());

        Calc::setRates(rates, day);
        const auto dollars = Calc::evaluate("10 DKK in USD");
        QVERIFY(dollars.has_value());
        QCOMPARE(dollars->plain, QString("1.41"));
        QCOMPARE(dollars->display, QLocale().toString(1.41, 'f', 2) + " USD");
        QVERIFY(dollars->label.contains("ECB"));
        QCOMPARE(plain("€25 to usd"), QString("26.25"));
        QCOMPARE(plain("1,000 usd in eur"), QString("952.38"));
        QCOMPARE(plain("2,5 eur in dkk"), QString("18.65"));
        QCOMPARE(plain("$10 as €"), QString("9.52"));
        // A currency the bank doesn't list stays unanswered.
        QVERIFY(leftAlone("10 gbp in usd"));
    }

    void colorsAreWrittenInAnotherForm() {
        QCOMPARE(display("#ff8800 to rgb"), QString("rgb(255, 136, 0)"));
        QCOMPARE(display("#F80 in hsl"), QString("hsl(32, 100%, 50%)"));
        QCOMPARE(display("rgb(255 136 0) as hex"), QString("#ff8800"));
        QCOMPARE(display("hsl(32, 100%, 50%) to hex"), QString("#ff8800"));
        // Grey has no hue of its own.
        QCOMPARE(display("rgb(128,128,128) to hsl"), QString("hsl(0, 0%, 50%)"));

        // The answer says which colour it is, so it can be shown.
        const auto converted = Calc::evaluate("#ff8800 to rgb");
        QVERIFY(converted.has_value());
        QCOMPARE(converted->plain, QString("rgb(255, 136, 0)"));
        QCOMPARE(converted->color, QString("#ff8800"));
        QVERIFY(Calc::evaluate("6*7")->color.isEmpty());

        // A colour on its own is shown in the other forms.
        const auto bare = Calc::evaluate("#FF8800");
        QVERIFY(bare.has_value());
        QCOMPARE(bare->display, QString("#ff8800"));
        QCOMPARE(bare->label, QString("rgb(255, 136, 0) · hsl(32, 100%, 50%)"));

        QVERIFY(leftAlone("rgb(300, 0, 0) to hex"));
        QVERIFY(leftAlone("hsl(400, 50%, 50%) to rgb"));
        QVERIFY(leftAlone("#ff88 to rgb"));
        QVERIFY(leftAlone("#123"));
        QCOMPARE(display("255 as hex"), QString("0xFF"));
    }

    void timeInACityFollowsItsSummerTime() {
        QCOMPARE(display("time in new york", utc(2025, 1, 15, 12)), shortTime(7, 0));
        QCOMPARE(display("time in new york", utc(2025, 7, 15, 12)), shortTime(8, 0));
        QCOMPARE(display("time in berlin", utc(2025, 7, 15, 12)), shortTime(14, 0));
    }

    void theDateShownIsTheOneOverThere() {
        const QDateTime evening = utc(2025, 1, 15, 20);

        const auto tokyo = Calc::evaluate("time in tokyo", evening);
        QVERIFY(tokyo.has_value());
        QCOMPARE(tokyo->display, shortTime(5, 0));
        QCOMPARE(tokyo->label, "Asia/Tokyo · " + longDate(2025, 1, 16));

        const auto honolulu = Calc::evaluate("time in honolulu", utc(2025, 1, 15, 4));
        QVERIFY(honolulu.has_value());
        QCOMPARE(honolulu->display, shortTime(18, 0));
        QCOMPARE(honolulu->label, "Pacific/Honolulu · " + longDate(2025, 1, 14));
    }

    void aPlaceThatIsNoTimeZoneGivesNoResult() {
        QVERIFY(leftAlone("time in atlantis"));
        QVERIFY(leftAlone("time in"));
        QVERIFY(leftAlone("time in 5 minutes"));
    }
};

QTEST_GUILESS_MAIN(CalcTests)
#include "calc_tests.moc"
