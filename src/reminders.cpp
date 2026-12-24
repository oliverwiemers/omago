#include "reminders.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace Reminders {

namespace {

// One part of a duration: "90", "1.5h", "30 minutes".
// A unit may be followed by the next part ("1h30m"), a bare number not.
const QRegularExpression part(QStringLiteral("^(\\d{1,5}(?:[.,]\\d{1,2})?)\\s*(?:(h|hrs?|hours?|m|mins?|minutes?)(?!\\p{L})|(?![\\p{L}\\d.,]))"),
                              QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
const QRegularExpression keyword(QStringLiteral("^(?:timer|reminder|remind(?:\\s+me)?)(?:\\s+in)?\\s+"),
                                 QRegularExpression::CaseInsensitiveOption);
// What may stand between the duration and the message.
const QRegularExpression separator(QStringLiteral("^(?:(?:to|for|about|that)\\s+|[:\\x{2013}\\x{2014}-]\\s*)"),
                                   QRegularExpression::CaseInsensitiveOption);
const QRegularExpression joiner(QStringLiteral("^(?:and\\s+)?"), QRegularExpression::CaseInsensitiveOption);

} // namespace

std::optional<Request> parse(const QString &query) {
    QString rest = query.trimmed();
    const QRegularExpressionMatch start = keyword.match(rest);
    if (!start.hasMatch())
        return std::nullopt;
    rest = rest.mid(start.capturedLength());

    double minutes = 0;
    bool hours = false;
    for (int parts = 0; parts < 2; ++parts) {
        const QRegularExpressionMatch m = part.match(rest);
        if (!m.hasMatch())
            break;
        const QString unit = m.captured(2).toLower();
        // A second part is the minutes after the hours: "1h 30", "1 hour and 30 minutes".
        if (parts == 1 && (!hours || unit.startsWith('h')))
            break;
        const double amount = m.captured(1).replace(',', '.').toDouble();
        hours = unit.startsWith('h');
        minutes += hours ? amount * 60 : amount;
        rest = rest.mid(m.capturedLength()).trimmed();
        if (parts == 0 && hours)
            rest = rest.mid(joiner.match(rest).capturedLength());
        if (!hours)
            break;
    }
    const int whole = int(std::lround(minutes));
    if (whole < 1 || whole > MaxMinutes)
        return std::nullopt;
    rest = rest.mid(separator.match(rest).capturedLength()).trimmed();
    return Request{whole, rest};
}

QString unitName(int minutes, qint64 secondsSinceEpoch) {
    return UnitPrefix + QString::number(minutes) + "m-" + QString::number(secondsSinceEpoch);
}

bool validUnit(const QString &unit) {
    static const QRegularExpression name(QStringLiteral("^omarchy-reminder-\\d{1,6}m-\\d{1,12}$"));
    return name.match(unit).hasMatch();
}

int minutesOf(const QString &unit) {
    if (!unit.startsWith(UnitPrefix))
        return 0;
    const QString rest = unit.mid(UnitPrefix.size());
    const int m = int(rest.indexOf('m'));
    return m > 0 ? rest.left(m).toInt() : 0;
}

QString directory(const QString &runtime) { return runtime + "/omarchy-reminders"; }

QString messageFile(const QString &runtime, const QString &unit) { return directory(runtime) + "/" + unit + ".message"; }

QList<Pending> read(const QByteArray &json, qint64 nowSeconds) {
    QList<Pending> pending;
    const QJsonArray timers = QJsonDocument::fromJson(json).array();
    for (const QJsonValue &value : timers) {
        const QJsonObject timer = value.toObject();
        QString unit = timer.value("unit").toString();
        if (!unit.endsWith(".timer"))
            continue;
        unit.chop(6);
        if (!unit.startsWith(UnitPrefix))
            continue;
        // In microseconds; a timer that has gone off has none, or one past.
        const qint64 at = qint64(timer.value("next").toDouble()) / 1000000;
        if (at <= nowSeconds)
            continue;
        pending << Pending{unit, at, minutesOf(unit)};
    }
    std::stable_sort(pending.begin(), pending.end(), [](const Pending &a, const Pending &b) { return a.at < b.at; });
    return pending;
}

} // namespace Reminders
