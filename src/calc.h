#pragma once

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QString>
#include <optional>

// What typed text works out to, when it works out to something: arithmetic,
// a percentage, a unit or number-base conversion, the days to or from a date,
// the time in another city. Plain text and bare numbers are left alone, so
// typing "42" or "hello" never shows an answer nobody asked for.
namespace Calc {

struct Result {
    QString display; // as the user's language writes it: "1,234.5 km"
    QString plain;   // for pasting and passing on: "1234.5"
    QString label;   // what was worked out: "5 ft in cm"
    QString color = {}; // "#ff8800" when the answer is a colour, to show it
};

// `now` is passed in so dates and times can be tested.
std::optional<Result> evaluate(const QString &text, const QDateTime &now = QDateTime::currentDateTime());

// Exchange rates: what one euro buys in each currency ("USD": 1.05), as the
// European Central Bank publishes them each working day, and that day.
// Without them a currency conversion is left unanswered.
void setRates(const QHash<QString, double> &perEuro, const QDate &day);
bool hasRates();
// Whether the text asks to convert between currencies, answered or not.
bool wantsRates(const QString &text);
// The rates in the ECB's daily file, or none when it isn't one.
QHash<QString, double> readRates(const QByteArray &xml, QDate *day);

} // namespace Calc
