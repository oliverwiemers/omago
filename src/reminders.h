#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>

// Reminders and timers as Omarchy keeps them: a systemd user timer named
// omarchy-reminder-<minutes>m-<seconds since 1970>, and its message in
// $XDG_RUNTIME_DIR/omarchy-reminders/<unit>.message, so the bar's indicator
// and `omarchy reminder show` count Omago's too. Omago's unit runs
// `omago reminder <unit>`, which only names the unit: the message never
// goes into a program's arguments.
namespace Reminders {

struct Request {
    int minutes = 0;
    QString message = {};
};

// "timer 10 tea", "timer 1h30m", "remind me in 20 minutes to call Ada",
// "reminder 45": English words, as the calculator's are. A bare number is
// minutes. Nothing for anything else, or for less than a minute or more
// than a week.
std::optional<Request> parse(const QString &query);
constexpr int MaxMinutes = 7 * 24 * 60;

inline const QString UnitPrefix = QStringLiteral("omarchy-reminder-");
// omarchy-reminder-10m-1766580000
QString unitName(int minutes, qint64 secondsSinceEpoch);
// Only names made as unitName makes them.
bool validUnit(const QString &unit);
// The minutes in the unit's name; 0 when it has none.
int minutesOf(const QString &unit);
// Where Omarchy keeps the messages, under the runtime folder.
QString directory(const QString &runtime);
QString messageFile(const QString &runtime, const QString &unit);

struct Pending {
    QString unit;       // without .timer
    qint64 at = 0;      // when it goes off, in seconds since 1970
    int minutes = 0;
};
// `systemctl --user list-timers --all --output=json omarchy-reminder-*.timer`,
// soonest first, leaving out what has gone off.
QList<Pending> read(const QByteArray &json, qint64 nowSeconds);

} // namespace Reminders
