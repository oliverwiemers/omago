#include "placeholders.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QUuid>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Placeholders)
};

const QSet<QString> Names{"clipboard", "selection", "cursor", "uuid", "date",  "time",
                          "datetime",  "day",       "argument", "query", "snippet"};
const QSet<QString> Modifiers{"uppercase", "lowercase", "trim", "percent-encode", "json-stringify", "raw"};

bool isNameChar(QChar c) { return c.isLetterOrNumber() || c == '-' || c == '_'; }

void skipSpaces(const QString &text, qsizetype *at) {
    while (*at < text.size() && text[*at].isSpace())
        ++*at;
}

QString readName(const QString &text, qsizetype *at) {
    const qsizetype start = *at;
    while (*at < text.size() && isNameChar(text[*at]))
        ++*at;
    return text.mid(start, *at - start);
}

// A value after `=`: "quoted", with \" and \\ inside, or a bare word.
std::optional<QString> readValue(const QString &text, qsizetype *at) {
    if (*at < text.size() && text[*at] == '"') {
        QString value;
        for (++*at; *at < text.size(); ++*at) {
            const QChar c = text[*at];
            if (c == '\\' && *at + 1 < text.size()) {
                value += text[++*at];
            } else if (c == '"') {
                ++*at;
                return value;
            } else {
                value += c;
            }
        }
        return std::nullopt;
    }
    const qsizetype start = *at;
    while (*at < text.size() && !text[*at].isSpace() && text[*at] != '}' && text[*at] != '|')
        ++*at;
    if (*at == start)
        return std::nullopt;
    return text.mid(start, *at - start);
}

// The placeholder that starts at `start` (a "{"), and where it ends.
std::optional<Placeholders::Token> readPlaceholder(const QString &text, qsizetype start, qsizetype *end) {
    qsizetype at = start + 1;
    skipSpaces(text, &at);
    Placeholders::Token token;
    token.name = readName(text, &at).toLower();
    if (!Names.contains(token.name))
        return std::nullopt;
    bool modifiers = false;
    while (true) {
        skipSpaces(text, &at);
        if (at >= text.size())
            return std::nullopt;
        if (text[at] == '}') {
            *end = at + 1;
            token.text = text.mid(start, *end - start);
            return token;
        }
        if (text[at] == '|') {
            ++at;
            skipSpaces(text, &at);
            const QString modifier = readName(text, &at).toLower();
            if (!Modifiers.contains(modifier))
                return std::nullopt;
            token.modifiers << modifier;
            modifiers = true;
            continue;
        }
        if (modifiers)
            return std::nullopt;
        const QString key = readName(text, &at).toLower();
        if (key.isEmpty() || at >= text.size() || text[at] != '=')
            return std::nullopt;
        ++at;
        const auto value = readValue(text, &at);
        if (!value)
            return std::nullopt;
        token.options.insert(key, *value);
    }
}

// Walks a template's arguments in order, into the snippets it includes, so
// listing and filling them name them alike.
struct Walk {
    QList<RootSearch::Argument> arguments;
    int unnamed = 0;
};

// The name an argument is filled by: its own, "query", or "argument",
// "argument 2"… for the unnamed ones in turn.
QString argumentKey(const Placeholders::Token &token, Walk *walk) {
    if (token.name == "query")
        return QStringLiteral("query");
    const QString name = token.options.value("name").trimmed();
    if (!name.isEmpty())
        return name;
    ++walk->unnamed;
    return walk->unnamed == 1 ? QStringLiteral("argument") : QStringLiteral("argument %1").arg(walk->unnamed);
}

RootSearch::Argument argumentFor(const Placeholders::Token &token, const QString &key, int place) {
    RootSearch::Argument argument;
    argument.name = key;
    if (token.name == "query")
        argument.placeholder = Text::tr("Query");
    else if (!token.options.value("name").trimmed().isEmpty())
        argument.placeholder = token.options.value("name").trimmed();
    else
        argument.placeholder = Text::tr("Argument %1").arg(place);
    argument.defaultValue = token.options.value("default");
    const QString options = token.options.value("options");
    if (!options.trimmed().isEmpty()) {
        argument.type = QStringLiteral("dropdown");
        for (const QString &option : options.split(',')) {
            const QString value = option.trimmed();
            if (!value.isEmpty())
                argument.options << RootSearch::Argument::Option{value, value};
        }
        if (argument.defaultValue.isEmpty() && !argument.options.isEmpty())
            argument.defaultValue = argument.options.first().value;
    }
    argument.required = argument.defaultValue.isEmpty();
    return argument;
}

void collect(const QString &text, const Placeholders::SnippetLookup &snippet, int depth, Walk *walk) {
    for (const Placeholders::Token &token : Placeholders::parse(text)) {
        if (token.name == "argument" || token.name == "query") {
            const QString key = argumentKey(token, walk);
            bool known = false;
            for (const RootSearch::Argument &argument : std::as_const(walk->arguments))
                known = known || argument.name == key;
            if (!known && walk->arguments.size() < Placeholders::MaxArguments)
                walk->arguments << argumentFor(token, key, int(walk->arguments.size()) + 1);
        } else if (token.name == "snippet" && snippet && depth < Placeholders::MaxDepth) {
            if (const auto included = snippet(token.options.value("name")))
                collect(*included, snippet, depth + 1, walk);
        }
    }
}

bool usesName(const QString &text, const QString &name, const Placeholders::SnippetLookup &snippet, int depth) {
    for (const Placeholders::Token &token : Placeholders::parse(text)) {
        if (token.name == name)
            return true;
        if (token.name == "snippet" && snippet && depth < Placeholders::MaxDepth)
            if (const auto included = snippet(token.options.value("name")); included && usesName(*included, name, snippet, depth + 1))
                return true;
    }
    return false;
}

QString jsonString(const QString &value) {
    const QByteArray array = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

QString applyModifiers(QString value, const QStringList &modifiers) {
    for (const QString &modifier : modifiers) {
        if (modifier == "uppercase")
            value = value.toUpper();
        else if (modifier == "lowercase")
            value = value.toLower();
        else if (modifier == "trim")
            value = value.trimmed();
        else if (modifier == "percent-encode")
            value = RootSearch::encodeComponent(value);
        else if (modifier == "json-stringify")
            value = jsonString(value);
    }
    return value;
}

QString defaultDate(const QDate &date, const QLocale &locale) {
    // The locale's short date with the full year: 22.12.2026, 12/22/2026.
    QString format = locale.dateFormat(QLocale::ShortFormat);
    static const QRegularExpression twoDigitYear(QStringLiteral("(?<!y)yy(?!y)"));
    format.replace(twoDigitYear, QStringLiteral("yyyy"));
    return locale.toString(date, format);
}

struct Expanding {
    const QHash<QString, QString> &values;
    const Placeholders::Env &env;
    Placeholders::Use use;
    Walk walk;
    Placeholders::Expansion result;
};

void expandInto(const QString &text, int depth, Expanding *state) {
    Placeholders::Expansion &result = state->result;
    for (const Placeholders::Token &token : Placeholders::parse(text)) {
        if (!result.error.isEmpty())
            return;
        if (token.name.isEmpty()) {
            result.text += token.text;
            continue;
        }
        if (token.name == "cursor") {
            if (state->use == Placeholders::Use::Snippet && result.cursor < 0)
                result.cursor = int(result.text.size());
            continue;
        }
        if (token.name == "snippet") {
            const auto included = state->env.snippet && depth < Placeholders::MaxDepth
                                      ? state->env.snippet(token.options.value("name"))
                                      : std::nullopt;
            if (included)
                expandInto(*included, depth + 1, state);
            continue;
        }

        QString value;
        bool fromUser = false;
        if (token.name == "clipboard") {
            const int offset = qMax(0, token.options.value("offset").toInt());
            value = state->env.clipboard ? state->env.clipboard(offset) : QString();
            fromUser = true;
        } else if (token.name == "selection") {
            value = state->env.selection;
            fromUser = true;
        } else if (token.name == "uuid") {
            value = state->env.uuid ? state->env.uuid() : QUuid::createUuid().toString(QUuid::WithoutBraces);
        } else if (token.name == "argument" || token.name == "query") {
            const QString key = argumentKey(token, &state->walk);
            int place = -1;
            for (int i = 0; i < state->walk.arguments.size(); ++i)
                if (state->walk.arguments[i].name == key)
                    place = i;
            if (place < 0 && state->walk.arguments.size() < Placeholders::MaxArguments) {
                state->walk.arguments << argumentFor(token, key, int(state->walk.arguments.size()) + 1);
                place = int(state->walk.arguments.size()) - 1;
            }
            const RootSearch::Argument argument = place >= 0 ? state->walk.arguments[place] : argumentFor(token, key, 0);
            value = place >= 0 ? state->values.value(key) : QString();
            if (argument.type != "password")
                value = value.trimmed();
            fromUser = !value.isEmpty();
            if (value.isEmpty())
                value = argument.defaultValue;
            if (value.isEmpty() && place >= 0 && argument.required) {
                result.error = Text::tr("Fill in “%1” first").arg(argument.placeholder);
                result.missing = place;
                return;
            }
        } else {
            QDateTime when = state->env.now.isValid() ? state->env.now : QDateTime::currentDateTime();
            if (token.options.contains("offset")) {
                if (const auto moved = Placeholders::shift(when, token.options.value("offset")))
                    when = *moved;
            }
            const QLocale locale = token.options.contains("locale") ? QLocale(token.options.value("locale")) : state->env.locale;
            const QString format = token.options.value("format");
            if (!format.isEmpty())
                value = Placeholders::formatDate(when, format, locale);
            else if (token.name == "date")
                value = defaultDate(when.date(), locale);
            else if (token.name == "time")
                value = locale.toString(when.time(), QLocale::ShortFormat);
            else if (token.name == "datetime")
                value = Text::tr("%1 at %2").arg(defaultDate(when.date(), locale), locale.toString(when.time(), QLocale::ShortFormat));
            else
                value = locale.dayName(when.date().dayOfWeek(), QLocale::LongFormat);
        }
        value = applyModifiers(value, token.modifiers);
        if (state->use == Placeholders::Use::Link && !token.modifiers.contains("raw")
            && !token.modifiers.contains("percent-encode"))
            value = RootSearch::encodeComponent(value);
        result.userText = result.userText || (fromUser && !value.isEmpty());
        result.text += value;
    }
}

QString number(const QLocale &locale, qint64 value, int width) {
    QString digits = locale.toString(value);
    const QString zero = locale.zeroDigit();
    while (digits.size() < width)
        digits.prepend(zero);
    return digits;
}

QString offsetText(int seconds, bool colon, bool withMinutes) {
    const QChar sign = seconds < 0 ? '-' : '+';
    seconds = qAbs(seconds);
    QString text = sign + QStringLiteral("%1").arg(seconds / 3600, 2, 10, QChar('0'));
    if (withMinutes || seconds % 3600)
        text += (colon ? QStringLiteral(":") : QString()) + QStringLiteral("%1").arg(seconds % 3600 / 60, 2, 10, QChar('0'));
    return text;
}

} // namespace

QList<Placeholders::Token> Placeholders::parse(const QString &text) {
    QList<Token> tokens;
    QString plain;
    auto flush = [&] {
        if (!plain.isEmpty())
            tokens << Token{plain};
        plain.clear();
    };
    qsizetype at = 0;
    while (at < text.size()) {
        if (text[at] == '{') {
            qsizetype end = 0;
            if (const auto token = readPlaceholder(text, at, &end)) {
                flush();
                tokens << *token;
                at = end;
                continue;
            }
        }
        plain += text[at++];
    }
    flush();
    return tokens;
}

QList<RootSearch::Argument> Placeholders::arguments(const QString &text, const SnippetLookup &snippet) {
    Walk walk;
    collect(text, snippet, 0, &walk);
    return walk.arguments;
}

bool Placeholders::uses(const QString &text, const QString &name, const SnippetLookup &snippet) {
    return usesName(text, name, snippet, 0);
}

Placeholders::Expansion Placeholders::expand(const QString &text, const QHash<QString, QString> &values, const Env &env,
                                             Use use) {
    // The arguments are named first, so a missing one is reported by its
    // place among all of them, as the pills show them.
    Expanding state{values, env, use, {}, {}};
    collect(text, env.snippet, 0, &state.walk);
    state.walk.unnamed = 0;
    expandInto(text, 0, &state);
    if (!state.result.error.isEmpty()) {
        state.result.text.clear();
        state.result.cursor = -1;
    }
    return state.result;
}

QString Placeholders::formatDate(const QDateTime &when, const QString &pattern, const QLocale &plainLocale) {
    QLocale locale = plainLocale;
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    const QDate date = when.date();
    const QTime time = when.time();
    QString out;
    qsizetype at = 0;
    while (at < pattern.size()) {
        const QChar c = pattern[at];
        if (c == '\'') {
            // 'literal text', and '' for a quote.
            if (at + 1 < pattern.size() && pattern[at + 1] == '\'') {
                out += '\'';
                at += 2;
                continue;
            }
            ++at;
            while (at < pattern.size()) {
                if (pattern[at] == '\'') {
                    if (at + 1 < pattern.size() && pattern[at + 1] == '\'') {
                        out += '\'';
                        at += 2;
                        continue;
                    }
                    ++at;
                    break;
                }
                out += pattern[at++];
            }
            continue;
        }
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z')) {
            out += c;
            ++at;
            continue;
        }
        int n = 0;
        while (at < pattern.size() && pattern[at] == c) {
            ++n;
            ++at;
        }
        const int hour = time.hour();
        switch (c.unicode()) {
        case 'G':
            out += date.year() > 0 ? QStringLiteral("AD") : QStringLiteral("BC");
            break;
        case 'y':
        case 'Y':
        case 'u':
            out += n == 2 ? number(locale, date.year() % 100, 2) : number(locale, date.year(), n);
            break;
        case 'Q':
        case 'q': {
            const int quarter = (date.month() - 1) / 3 + 1;
            out += n <= 2 ? number(locale, quarter, n) : QStringLiteral("Q%1").arg(quarter);
            break;
        }
        case 'M':
        case 'L':
            if (n <= 2)
                out += number(locale, date.month(), n);
            else if (c == 'L')
                out += locale.standaloneMonthName(date.month(), n == 3 ? QLocale::ShortFormat
                                                                       : n == 4 ? QLocale::LongFormat : QLocale::NarrowFormat);
            else
                out += locale.monthName(date.month(), n == 3 ? QLocale::ShortFormat : n == 4 ? QLocale::LongFormat : QLocale::NarrowFormat);
            break;
        case 'w':
            out += number(locale, date.weekNumber(), n);
            break;
        case 'W':
        case 'F':
            out += number(locale, (date.day() - 1) / 7 + 1, n);
            break;
        case 'd':
            out += number(locale, date.day(), n);
            break;
        case 'D':
            out += number(locale, date.dayOfYear(), n);
            break;
        case 'e':
        case 'c':
            if (n <= 2) {
                // The day's place in the locale's week, from its first day.
                const int first = int(locale.firstDayOfWeek());
                out += number(locale, (date.dayOfWeek() - first + 7) % 7 + 1, n);
                break;
            }
            [[fallthrough]];
        case 'E':
            out += n == 4 ? locale.dayName(date.dayOfWeek(), QLocale::LongFormat)
                   : n == 5 ? locale.dayName(date.dayOfWeek(), QLocale::NarrowFormat)
                            : locale.dayName(date.dayOfWeek(), QLocale::ShortFormat);
            break;
        case 'a':
        case 'b':
        case 'B':
            out += hour < 12 ? locale.amText() : locale.pmText();
            break;
        case 'h':
            out += number(locale, hour % 12 == 0 ? 12 : hour % 12, n);
            break;
        case 'H':
            out += number(locale, hour, n);
            break;
        case 'K':
            out += number(locale, hour % 12, n);
            break;
        case 'k':
            out += number(locale, hour == 0 ? 24 : hour, n);
            break;
        case 'm':
            out += number(locale, time.minute(), n);
            break;
        case 's':
            out += number(locale, time.second(), n);
            break;
        case 'S': {
            QString fraction = QStringLiteral("%1").arg(time.msec(), 3, 10, QChar('0'));
            fraction = n <= 3 ? fraction.left(n) : fraction.leftJustified(n, '0');
            out += fraction;
            break;
        }
        case 'A':
            out += number(locale, time.msecsSinceStartOfDay(), n);
            break;
        case 'z':
        case 'v':
        case 'V':
            out += n >= 4 ? when.timeZone().displayName(when, QTimeZone::LongName, locale) : when.timeZoneAbbreviation();
            break;
        case 'Z':
            out += n == 4 ? QStringLiteral("GMT") + offsetText(when.offsetFromUtc(), true, true)
                   : n == 5 ? (when.offsetFromUtc() == 0 ? QStringLiteral("Z") : offsetText(when.offsetFromUtc(), true, true))
                            : offsetText(when.offsetFromUtc(), false, true);
            break;
        case 'O':
            out += QStringLiteral("GMT") + (when.offsetFromUtc() == 0 ? QString() : offsetText(when.offsetFromUtc(), true, n == 4));
            break;
        case 'X':
        case 'x':
            if (c == 'X' && when.offsetFromUtc() == 0)
                out += 'Z';
            else
                out += offsetText(when.offsetFromUtc(), n >= 3, n >= 2);
            break;
        default:
            out += QString(n, c);
        }
    }
    return out;
}

std::optional<QDateTime> Placeholders::shift(const QDateTime &when, const QString &offset) {
    static const QRegularExpression part(QStringLiteral("\\s*([+-]?)\\s*(\\d+)\\s*([yMwdhms])\\s*"));
    QDateTime moved = when;
    qsizetype at = 0;
    bool any = false;
    while (at < offset.size()) {
        const QRegularExpressionMatch match = part.match(offset, at, QRegularExpression::NormalMatch,
                                                         QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch())
            return std::nullopt;
        const int amount = match.captured(2).toInt() * (match.captured(1) == "-" ? -1 : 1);
        const QChar unit = match.captured(3).at(0);
        if (unit == 'y')
            moved = moved.addYears(amount);
        else if (unit == 'M')
            moved = moved.addMonths(amount);
        else if (unit == 'w')
            moved = moved.addDays(7 * qint64(amount));
        else if (unit == 'd')
            moved = moved.addDays(amount);
        else if (unit == 'h')
            moved = moved.addSecs(3600 * qint64(amount));
        else if (unit == 'm')
            moved = moved.addSecs(60 * qint64(amount));
        else
            moved = moved.addSecs(amount);
        at = match.capturedEnd();
        any = true;
    }
    return any ? std::optional(moved) : std::nullopt;
}
