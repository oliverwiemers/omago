#pragma once

#include <QDate>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <optional>

// The root search's calculator: a port of omacast's core/Calculator.js (MIT,
// (c) 2026 typecraft and omacast contributors), a Soulver-flavoured
// evaluator, with the Tuna-style Omago's colours.
//
//   arithmetic      2+2, 3(4+5), 2^10, 5!, 10 mod 3, sqrt 16, sin(30°), 2pi
//   percentages     20% of 50, 20% off 50, 20% on 50, $30 + 20%, 50 as a % of 200
//   units           5 ft to cm, 60 mph in km/h, 1 GiB to MB, 100 °F to °C, 16px to rem
//   currencies      10 usd to eur, €30 in £, $5k + 10%   (the ECB's rates)
//   dates           3 days from now, christmas - today, days until dec 25, 2 weeks ago
//   time zones      time in tokyo, tokyo time, 3pm london to new york
//   bases           255 to hex, 0xff + 1, 10 in binary
//   mixed units     5 ft 3 in to cm, 1 h 30 min + 45 min
//   work time       40 hours in work days, 2 work weeks to hours
//   unix time       unix 1700000000, 1700000000 to date, now to unix
//   colours         #ff8800 to rgb, rgb(255 136 0) as hsl, hsl(32, 100%, 50%) in hex
//
// The grammar is English, as omacast's and Raycast's are. What is shown
// follows the language (digits grouped its way, dates in its words); what
// is copied stays plain ("1234.5", "152.4 cm"), so it can be typed again.
namespace Calculator {

// What one unit of `base` buys: the European Central Bank's reference rates.
struct Rates {
    QString base = QStringLiteral("EUR");
    QDate date;
    QHash<QString, double> perBase;
};

struct Env {
    qint64 nowMs = 0;  // 0: the clock's
    QTimeZone zone;    // where "today" and "3pm" are; invalid: the system's
    bool hour12 = true;
    std::optional<Rates> rates = {}; // none: no conversion between currencies
    double remToPx = 16;
    double workHoursPerDay = 8;
};

struct Result {
    QString kind; // math, percentage, conversion, currency, date, base, unix, time, color
    QString input;
    QString result;  // as shown
    QString copy;    // as copied: plain, in the grammar's own words
    double value = 0;
    QString inputCaption;
    QString resultCaption;
    QString color = {}; // "#ff8800" when the answer is a colour, for a swatch
};

// The answer, or nothing unless the query clearly is a calculation: the
// Calculator section sits above the results and takes ↵, so a bare number,
// a word or "5 kg" never makes a row. `wantsRates` is set when the query
// converts between currencies, answered or not, so the rates can be fetched.
std::optional<Result> evaluate(const QString &query, const Env &env, bool *wantsRates = nullptr);

// An integer in words, as the caption under a plain answer: English,
// German or Danish by the default locale; empty in other languages.
QString numberWords(double n);

// The currencies the ECB publishes that the calculator knows.
QStringList currencyCodes();
// The rates in the ECB's daily file (eurofxref-daily.xml); none when it
// isn't one.
std::optional<Rates> readEcbRates(const QByteArray &xml);

// Units whose caption has no translatable text, for the tests.
QStringList uncaptionedUnits();

// Calculator History: newest first, unique by query, at most 4096 entries
// and none older than 90 days (Raycast's limits).
struct HistoryEntry {
    QString id;
    QString query;
    QString result;
    QString copy;
    QString kind;
    qint64 createdAt = 0;
};

constexpr int HistoryLimit = 4096;
constexpr qint64 HistoryMaxAgeMs = 90LL * 86400 * 1000;

QList<HistoryEntry> pushHistory(const QList<HistoryEntry> &history, const HistoryEntry &entry, qint64 nowMs);
QList<HistoryEntry> filterHistory(const QList<HistoryEntry> &history, const QString &query);

} // namespace Calculator
