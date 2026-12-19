#pragma once

#include <QDateTime>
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
};

// `now` is passed in so dates and times can be tested.
std::optional<Result> evaluate(const QString &text, const QDateTime &now = QDateTime::currentDateTime());

} // namespace Calc
