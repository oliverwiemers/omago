#include "calc.h"

#include <QColor>
#include <QHash>
#include <QLocale>
#include <QObject>
#include <QRegularExpression>
#include <QStringList>
#include <QTimeZone>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

constexpr double Pi = 3.14159265358979323846;

// ---- Numbers as text --------------------------------------------------

QString plainNumber(double value) {
    if (value == 0)
        return "0"; // also for -0
    QString text = QString::number(value, 'g', 12);
    if (!text.contains('e') && text.contains('.')) {
        while (text.endsWith('0'))
            text.chop(1);
        if (text.endsWith('.'))
            text.chop(1);
    }
    return text;
}

// The plain number the way the current language writes it: grouped, and with
// its own decimal mark.
QString shownNumber(double value) {
    const QString plain = plainNumber(value);
    if (plain.contains('e') || plain == "inf" || plain == "nan")
        return plain;
    const QLocale locale;
    const bool negative = plain.startsWith('-');
    const QString digits = negative ? plain.mid(1) : plain;
    const QString whole = digits.section('.', 0, 0), fraction = digits.section('.', 1, 1);
    QString shown = locale.toString(whole.toLongLong());
    if (!fraction.isEmpty())
        shown += locale.decimalPoint() + fraction;
    return negative ? locale.negativeSign() + shown : shown;
}

// ---- Arithmetic -------------------------------------------------------

struct Token {
    enum Type { Number, Name, Symbol, End } type = End;
    double number = 0;
    QString text;
};

struct Value {
    double number = 0;
    bool percent = false; // written with a % sign: 20% is 20, to be read by what uses it
};

class Parser {
public:
    explicit Parser(const QString &text) { tokenize(text); }

    // The value of the whole text, or nothing when it isn't an expression.
    std::optional<double> parse() {
        if (m_failed)
            return std::nullopt;
        const Value value = expression();
        if (m_failed || peek().type != Token::End)
            return std::nullopt;
        const double number = value.percent ? value.number / 100 : value.number;
        return std::isfinite(number) ? std::optional<double>(number) : std::nullopt;
    }
    // Whether anything was worked out: an operator, a function, a constant.
    bool calculated() const { return m_calculated; }

private:
    void tokenize(const QString &text) {
        qsizetype i = 0;
        while (i < text.size()) {
            const QChar c = text[i];
            if (c.isSpace()) {
                ++i;
            } else if (c.isDigit() || (c == '.' && i + 1 < text.size() && text[i + 1].isDigit())) {
                i = number(text, i);
                if (i < 0)
                    return fail();
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < text.size() && (text[i].isLetterOrNumber() || text[i] == '_'))
                    ++i;
                m_tokens << Token{Token::Name, 0, text.mid(start, i - start).toLower()};
            } else {
                // The signs a keyboard or a pasted sum may use for the same thing.
                QString symbol = c;
                if (c == QChar(0x00D7) || c == QChar(0x00B7))
                    symbol = "*";
                else if (c == QChar(0x00F7))
                    symbol = "/";
                else if (c == QChar(0x2212))
                    symbol = "-";
                else if (text.mid(i, 2) == "**") {
                    symbol = "^";
                    ++i;
                }
                if (!QString("+-*/^%(),!").contains(symbol))
                    return fail();
                m_tokens << Token{Token::Symbol, 0, symbol};
                ++i;
            }
        }
    }

    // A number starting at `i`: 12, 1.5, 2e3, 0xff, 0b1010, 0o17.
    qsizetype number(const QString &text, qsizetype i) {
        const QString prefix = text.mid(i, 2).toLower();
        const int base = prefix == "0x" ? 16 : prefix == "0b" ? 2 : prefix == "0o" ? 8 : 10;
        if (base != 10) {
            qsizetype end = i + 2;
            while (end < text.size() && text[end].isLetterOrNumber())
                ++end;
            bool ok = false;
            const qlonglong value = text.mid(i + 2, end - i - 2).toLongLong(&ok, base);
            if (!ok)
                return -1;
            m_tokens << Token{Token::Number, double(value), QString()};
            m_calculated = true; // reading another base is already a conversion
            return end;
        }
        qsizetype end = i;
        while (end < text.size() && (text[end].isDigit() || text[end] == '.'))
            ++end;
        if (end + 1 < text.size() && text[end].toLower() == 'e'
            && (text[end + 1].isDigit() || ((text[end + 1] == '-' || text[end + 1] == '+') && end + 2 < text.size() && text[end + 2].isDigit()))) {
            end += 2;
            while (end < text.size() && text[end].isDigit())
                ++end;
        }
        bool ok = false;
        const double value = text.mid(i, end - i).toDouble(&ok);
        if (!ok)
            return -1;
        m_tokens << Token{Token::Number, value, QString()};
        return end;
    }

    const Token &peek() const {
        static const Token end;
        return m_position < m_tokens.size() ? m_tokens[m_position] : end;
    }
    bool isSymbol(const QString &symbol) const { return peek().type == Token::Symbol && peek().text == symbol; }
    bool isName(const QString &name) const { return peek().type == Token::Name && peek().text == name; }
    bool take(const QString &symbol) {
        if (!isSymbol(symbol))
            return false;
        ++m_position;
        return true;
    }
    void fail() { m_failed = true; }
    static double plain(const Value &value) { return value.percent ? value.number / 100 : value.number; }

    Value expression() {
        Value left = term();
        while (!m_failed && (isSymbol("+") || isSymbol("-"))) {
            const bool add = peek().text == "+";
            ++m_position;
            const Value right = term();
            m_calculated = true;
            // "50 + 20%" adds a fifth of the fifty, as a price tag means it.
            const double amount = right.percent ? plain(left) * right.number / 100 : right.number;
            left = Value{add ? plain(left) + amount : plain(left) - amount, false};
        }
        return left;
    }

    Value term() {
        Value left = factor();
        while (!m_failed) {
            if (take("*")) {
                left = Value{plain(left) * plain(factor()), false};
            } else if (take("/")) {
                left = Value{plain(left) / plain(factor()), false};
            } else if (isName("mod")) {
                ++m_position;
                left = Value{std::fmod(plain(left), plain(factor())), false};
            } else if (left.percent && (isName("of") || isName("off"))) {
                // "20% of 50" is a fifth of it; "20% off 50" is what's left.
                const bool off = peek().text == "off";
                ++m_position;
                const double whole = plain(factor());
                left = Value{off ? whole * (1 - left.number / 100) : whole * left.number / 100, false};
            } else if (peek().type == Token::Name || isSymbol("(")) {
                // "2 pi" and "2(3 + 4)" multiply without a sign.
                left = Value{plain(left) * plain(factor()), false};
            } else {
                break;
            }
            m_calculated = true;
        }
        return left;
    }

    Value factor() {
        const Value base = unary();
        if (take("^")) {
            m_calculated = true;
            return Value{std::pow(plain(base), plain(factor())), false};
        }
        return base;
    }

    Value unary() {
        // The sign applies to the whole power: -2^2 is -4.
        if (take("-"))
            return Value{-plain(factor()), false};
        if (take("+"))
            return factor();
        Value value = primary();
        while (!m_failed) {
            if (take("%")) {
                value = Value{plain(value), true};
            } else if (take("!")) {
                const double n = plain(value);
                if (n < 0 || n > 170 || n != std::floor(n))
                    fail();
                value = Value{std::tgamma(n + 1), false};
                m_calculated = true;
            } else {
                break;
            }
        }
        return value;
    }

    Value primary() {
        const Token token = peek();
        ++m_position;
        if (token.type == Token::Number)
            return Value{token.number, false};
        if (token.type == Token::Symbol && token.text == "(") {
            const Value inner = expression();
            if (!take(")"))
                fail();
            return Value{plain(inner), false};
        }
        if (token.type != Token::Name) {
            fail();
            return {};
        }
        m_calculated = true;
        if (token.text == "pi")
            return Value{Pi, false};
        if (token.text == "tau")
            return Value{2 * Pi, false};
        if (token.text == "e")
            return Value{std::exp(1.0), false};
        if (!take("(")) {
            fail();
            return {};
        }
        QList<double> arguments;
        if (!isSymbol(")")) {
            do
                arguments << plain(expression());
            while (take(","));
        }
        if (!take(")") || arguments.isEmpty()) {
            fail();
            return {};
        }
        return Value{function(token.text, arguments), false};
    }

    double function(const QString &name, const QList<double> &arguments) {
        const double x = arguments[0];
        if (name == "min" || name == "max") {
            double result = x;
            for (double argument : arguments)
                result = name == "min" ? std::min(result, argument) : std::max(result, argument);
            return result;
        }
        if (arguments.size() != 1) {
            fail();
            return 0;
        }
        if (name == "abs") return std::fabs(x);
        if (name == "sqrt") return std::sqrt(x);
        if (name == "cbrt") return std::cbrt(x);
        if (name == "ln") return std::log(x);
        if (name == "log" || name == "log10") return std::log10(x);
        if (name == "log2") return std::log2(x);
        if (name == "exp") return std::exp(x);
        if (name == "sin") return std::sin(x);
        if (name == "cos") return std::cos(x);
        if (name == "tan") return std::tan(x);
        if (name == "asin") return std::asin(x);
        if (name == "acos") return std::acos(x);
        if (name == "atan") return std::atan(x);
        if (name == "round") return std::round(x);
        if (name == "floor") return std::floor(x);
        if (name == "ceil") return std::ceil(x);
        fail();
        return 0;
    }

    QList<Token> m_tokens;
    qsizetype m_position = 0;
    bool m_failed = false;
    bool m_calculated = false;
};

// A sine of pi comes out as 1.2e-16; the user means zero.
double tidy(double value) { return std::fabs(value) < 1e-12 ? 0 : value; }

// ---- Units ------------------------------------------------------------

struct Unit {
    const char *names; // every way to write it, the symbol first
    int dimension;
    double factor; // to the dimension's base unit
    double offset; // added after scaling; only temperatures have one
};

enum { Length, Mass, Time, Data, Temperature, Volume, Speed, Area, Angle, Css };

const Unit units[] = {
    {"mm millimeter millimeters millimetre millimetres", Length, 0.001, 0},
    {"cm centimeter centimeters centimetre centimetres", Length, 0.01, 0},
    {"m meter meters metre metres", Length, 1, 0},
    {"km kilometer kilometers kilometre kilometres", Length, 1000, 0},
    {"in inch inches", Length, 0.0254, 0},
    {"ft foot feet", Length, 0.3048, 0},
    {"yd yard yards", Length, 0.9144, 0},
    {"mi mile miles", Length, 1609.344, 0},
    {"nmi", Length, 1852, 0},
    {"mg milligram milligrams", Mass, 0.000001, 0},
    {"g gram grams", Mass, 0.001, 0},
    {"kg kilogram kilograms kilo kilos", Mass, 1, 0},
    {"t tonne tonnes", Mass, 1000, 0},
    {"oz ounce ounces", Mass, 0.028349523125, 0},
    {"lb lbs pound pounds", Mass, 0.45359237, 0},
    {"st stone", Mass, 6.35029318, 0},
    {"ms millisecond milliseconds", Time, 0.001, 0},
    {"s sec secs second seconds", Time, 1, 0},
    {"min mins minute minutes", Time, 60, 0},
    {"h hr hrs hour hours", Time, 3600, 0},
    {"d day days", Time, 86400, 0},
    {"wk week weeks", Time, 604800, 0},
    {"bit bits", Data, 0.125, 0},
    {"b byte bytes", Data, 1, 0},
    {"kb kilobyte kilobytes", Data, 1e3, 0},
    {"mb megabyte megabytes", Data, 1e6, 0},
    {"gb gigabyte gigabytes", Data, 1e9, 0},
    {"tb terabyte terabytes", Data, 1e12, 0},
    {"kib kibibyte kibibytes", Data, 1024.0, 0},
    {"mib mebibyte mebibytes", Data, 1048576.0, 0},
    {"gib gibibyte gibibytes", Data, 1073741824.0, 0},
    {"tib tebibyte tebibytes", Data, 1099511627776.0, 0},
    {"k kelvin", Temperature, 1, 0},
    {"c °c celsius", Temperature, 1, 273.15},
    {"f °f fahrenheit", Temperature, 5.0 / 9.0, 459.67 * 5.0 / 9.0},
    {"ml milliliter milliliters millilitre millilitres", Volume, 0.001, 0},
    {"cl", Volume, 0.01, 0},
    {"dl", Volume, 0.1, 0},
    {"l liter liters litre litres", Volume, 1, 0},
    {"tsp teaspoon teaspoons", Volume, 0.00492892159375, 0},
    {"tbsp tablespoon tablespoons", Volume, 0.01478676478125, 0},
    {"floz", Volume, 0.0295735295625, 0},
    {"cup cups", Volume, 0.2365882365, 0},
    {"pt pint pints", Volume, 0.473176473, 0},
    {"qt quart quarts", Volume, 0.946352946, 0},
    {"gal gallon gallons", Volume, 3.785411784, 0},
    {"m/s", Speed, 1, 0},
    {"km/h kph kmh", Speed, 1000.0 / 3600.0, 0},
    {"mph", Speed, 1609.344 / 3600.0, 0},
    {"kn knot knots", Speed, 1852.0 / 3600.0, 0},
    {"m2 m² sqm", Area, 1, 0},
    {"km2 km²", Area, 1e6, 0},
    {"ha hectare hectares", Area, 1e4, 0},
    {"ft2 ft² sqft", Area, 0.09290304, 0},
    {"acre acres", Area, 4046.8564224, 0},
    {"deg ° degree degrees", Angle, 1, 0},
    {"rad radian radians", Angle, 180.0 / Pi, 0},
    // A stylesheet's sizes, with the root font at the browsers' 16 pixels.
    {"px pixel pixels", Css, 1, 0},
    {"rem", Css, 16, 0},
    {"em", Css, 16, 0},
};

const Unit *findUnit(const QString &name) {
    const QString wanted = name.toLower();
    for (const Unit &unit : units)
        if (QString::fromUtf8(unit.names).split(' ').contains(wanted))
            return &unit;
    return nullptr;
}

QString symbol(const Unit &unit) {
    const QString first = QString::fromUtf8(unit.names).section(' ', 0, 0);
    // Temperatures read as °C, and megabytes as MB rather than mb.
    if (unit.dimension == Temperature)
        return first == "k" ? "K" : "°" + first.toUpper();
    if (unit.dimension == Data && first.endsWith('b') && first != "b")
        return first.endsWith("ib") ? first.left(1).toUpper() + "iB" : first.toUpper();
    if (unit.dimension == Data && first == "b")
        return "B";
    return first;
}

// "5 ft" as its number and its unit; the number may itself be a sum.
bool splitQuantity(const QString &text, double *number, const Unit **unit) {
    // The unit is the last word, and may hold a digit after its first letter (m2).
    static const QRegularExpression pattern("^(.*?)\\s*([^\\s\\d()+*^.][^\\s()+*^]*)$",
                                            QRegularExpression::UseUnicodePropertiesOption);
    const auto match = pattern.match(text.trimmed());
    if (!match.hasMatch())
        return false;
    *unit = findUnit(match.captured(2));
    if (!*unit)
        return false;
    Parser parser(match.captured(1));
    const auto value = parser.parse();
    if (!value)
        return false;
    *number = *value;
    return true;
}

std::optional<Calc::Result> conversion(const QString &left, const QString &right, const QString &label) {
    // Number bases first: "255 in hex".
    static const QHash<QString, int> bases{{"hex", 16}, {"hexadecimal", 16}, {"bin", 2},     {"binary", 2},
                                           {"oct", 8},  {"octal", 8},        {"dec", 10},    {"decimal", 10}};
    if (const int base = bases.value(right.toLower()); base != 0) {
        Parser parser(left);
        const auto value = parser.parse();
        if (!value || *value != std::floor(*value) || std::fabs(*value) > 9e15)
            return std::nullopt;
        const qlonglong whole = qlonglong(*value);
        const QString prefix = base == 16 ? "0x" : base == 2 ? "0b" : base == 8 ? "0o" : "";
        const QString digits = (whole < 0 ? "-" : "") + prefix + QString::number(std::llabs(whole), base).toUpper();
        return Calc::Result{digits, digits, label};
    }

    double number = 0;
    const Unit *from = nullptr;
    const Unit *to = findUnit(right);
    if (!to)
        return std::nullopt;
    if (!splitQuantity(left, &number, &from)) {
        // "5 ft 3 in", "1 h 30 min": several of one kind, added up.
        static const QRegularExpression part("(\\d+(?:\\.\\d+)?)\\s*([a-z°]+)", QRegularExpression::CaseInsensitiveOption);
        double total = 0;
        qsizetype covered = 0;
        int count = 0;
        for (auto it = part.globalMatch(left); it.hasNext();) {
            const auto match = it.next();
            const Unit *unit = findUnit(match.captured(2));
            if (!unit || unit->offset != 0 || (from && unit->dimension != from->dimension))
                return std::nullopt;
            from = unit;
            total += match.captured(1).toDouble() * unit->factor;
            covered += match.capturedLength() + (left.mid(match.capturedEnd()).startsWith(' ') ? 1 : 0);
            ++count;
        }
        if (count < 2 || covered < left.trimmed().size())
            return std::nullopt;
        number = total / from->factor;
    }
    if (from->dimension != to->dimension)
        return std::nullopt;
    const double converted = tidy((number * from->factor + from->offset - to->offset) / to->factor);
    return Calc::Result{shownNumber(converted) + " " + symbol(*to), plainNumber(converted), label};
}

// ---- Dates and times --------------------------------------------------

std::optional<QDate> parseDate(const QString &text, const QDate &today, int direction) {
    const QString wanted = text.trimmed().toLower();
    if (wanted == "today")
        return today;
    if (wanted == "tomorrow")
        return today.addDays(1);
    if (wanted == "yesterday")
        return today.addDays(-1);
    if (const QDate iso = QDate::fromString(wanted, Qt::ISODate); iso.isValid())
        return iso;

    // "December 10", "10 Dec", "Dec 10, 2027".
    static const QStringList months{"january", "february", "march",     "april",   "may",      "june",
                                    "july",    "august",   "september", "october", "november", "december"};
    static const QRegularExpression pattern("^(?:([a-z]+)\\.?\\s+(\\d{1,2})|(\\d{1,2})\\.?\\s+([a-z]+)\\.?)(?:st|nd|rd|th)?(?:,?\\s+(\\d{4}))?$");
    const auto match = pattern.match(wanted);
    if (!match.hasMatch())
        return std::nullopt;
    const QString name = match.captured(1).isEmpty() ? match.captured(4) : match.captured(1);
    const int day = (match.captured(2).isEmpty() ? match.captured(3) : match.captured(2)).toInt();
    int month = 0;
    for (int i = 0; i < months.size(); ++i)
        if (name.size() >= 3 && months[i].startsWith(name))
            month = i + 1;
    if (month == 0)
        return std::nullopt;
    if (!match.captured(5).isEmpty()) {
        const QDate date(match.captured(5).toInt(), month, day);
        return date.isValid() ? std::optional<QDate>(date) : std::nullopt;
    }
    // Without a year it is the next such day when counting towards it, and
    // the last one when counting from it.
    QDate date(today.year(), month, day);
    if (!date.isValid())
        return std::nullopt;
    if (direction > 0 && date < today)
        date = date.addYears(1);
    if (direction < 0 && date > today)
        date = date.addYears(-1);
    return date;
}

std::optional<Calc::Result> days(const QString &text, const QDate &today) {
    static const QRegularExpression until("^days\\s+(until|till|to)\\s+(.+)$"), since("^days\\s+since\\s+(.+)$"),
        between("^days\\s+(?:between|from)\\s+(.+?)\\s+(?:and|to)\\s+(.+)$");
    const QString wanted = text.trimmed().toLower();
    std::optional<QDate> from, to;
    if (const auto match = between.match(wanted); match.hasMatch()) {
        from = parseDate(match.captured(1), today, 1);
        to = from ? parseDate(match.captured(2), *from, 1) : std::nullopt;
    } else if (const auto match = until.match(wanted); match.hasMatch()) {
        from = today;
        to = parseDate(match.captured(2), today, 1);
    } else if (const auto match = since.match(wanted); match.hasMatch()) {
        from = parseDate(match.captured(1), today, -1);
        to = today;
    }
    if (!from || !to)
        return std::nullopt;
    const int count = int(from->daysTo(*to));
    const QLocale locale;
    // tr() only fills in a count of zero or more, so a date on the far side
    // of today is counted without its sign and gets it back in front.
    const QString shown = QObject::tr("%Ln days", "", std::abs(count));
    return Calc::Result{count < 0 ? locale.negativeSign() + shown : shown, QString::number(count),
                        locale.toString(*from, QLocale::LongFormat) + " – " + locale.toString(*to, QLocale::LongFormat)};
}

// "3 days from now", "2 weeks ago", "in 6 months", "10 days after march 1".
std::optional<Calc::Result> shifted(const QString &text, const QDate &today) {
    static const QRegularExpression pattern(
        "^(?:in\\s+)?(\\d{1,5})\\s+(day|days|week|weeks|month|months|year|years)"
        "(?:\\s+(from now|from today|ago|after|before)(?:\\s+(.+))?)?$");
    const QString wanted = text.trimmed().toLower();
    const auto match = pattern.match(wanted);
    if (!match.hasMatch())
        return std::nullopt;
    const QString relation = match.captured(3);
    // Only "in 3 days" goes without a word for which way.
    if (relation.isEmpty() && !wanted.startsWith("in "))
        return std::nullopt;
    const bool hasDate = !match.captured(4).isEmpty();
    if ((relation == "after" || relation == "before") != hasDate)
        return std::nullopt;
    std::optional<QDate> from = today;
    if (hasDate)
        from = parseDate(match.captured(4), today, 0);
    if (!from)
        return std::nullopt;
    const int amount = match.captured(1).toInt() * (relation == "ago" || relation == "before" ? -1 : 1);
    const QString unit = match.captured(2);
    QDate date = *from;
    if (unit.startsWith("day"))
        date = date.addDays(amount);
    else if (unit.startsWith("week"))
        date = date.addDays(qint64(amount) * 7);
    else if (unit.startsWith("month"))
        date = date.addMonths(amount);
    else
        date = date.addYears(amount);
    if (!date.isValid())
        return std::nullopt;
    const QLocale locale;
    return Calc::Result{locale.toString(date, QLocale::LongFormat), date.toString(Qt::ISODate), text.trimmed()};
}

// Seconds since 1970 and back: "unix 1700000000", "now in unix",
// "2027-03-01 to unix".
std::optional<Calc::Result> unixTime(const QString &text, const QDateTime &now) {
    static const QRegularExpression from("^(?:unix|timestamp|epoch)\\s+(-?\\d{1,12})$"),
        to("^(.+?)\\s+(?:in|to|as)\\s+(?:unix|timestamp|epoch)$");
    const QString wanted = text.trimmed().toLower();
    const QLocale locale;
    if (const auto match = from.match(wanted); match.hasMatch()) {
        const QDateTime moment = QDateTime::fromSecsSinceEpoch(match.captured(1).toLongLong(), now.timeZone());
        if (!moment.isValid())
            return std::nullopt;
        return Calc::Result{locale.toString(moment, QLocale::LongFormat), moment.toUTC().toString(Qt::ISODate), text.trimmed()};
    }
    if (wanted == "unix" || wanted == "unix time" || wanted == "now in unix" || wanted == "now to unix") {
        const QString seconds = QString::number(now.toSecsSinceEpoch());
        return Calc::Result{seconds, seconds, text.trimmed()};
    }
    if (const auto match = to.match(wanted); match.hasMatch()) {
        const auto date = parseDate(match.captured(1), now.date(), 0);
        if (!date)
            return std::nullopt;
        const QString seconds = QString::number(QDateTime(*date, QTime(0, 0), now.timeZone()).toSecsSinceEpoch());
        return Calc::Result{seconds, seconds, text.trimmed()};
    }
    return std::nullopt;
}

// A zone is named after its city: Asia/Tokyo, America/New_York. A place
// that isn't one of them stays unanswered rather than guessed.
QByteArray cityZone(const QString &name) {
    const QString place = name.trimmed().toLower().replace(' ', '_');
    if (place == "utc" || place == "gmt")
        return "UTC";
    for (const QByteArray &id : QTimeZone::availableTimeZoneIds())
        if (QString::fromLatin1(id).section('/', -1).toLower() == place)
            return id;
    return {};
}

// A zone by its abbreviation or its city. An abbreviation that says
// whether summer time is on (PST, PDT, CEST) is that offset exactly; one
// that doesn't (PT, ET) follows the zone through the year.
std::optional<std::pair<QTimeZone, QString>> zoneNamed(const QString &name) {
    static const QHash<QString, int> offsets{
        {"utc", 0},      {"gmt", 0},      {"z", 0},         {"pst", -8 * 60}, {"pdt", -7 * 60}, {"mst", -7 * 60},
        {"mdt", -6 * 60}, {"cst", -6 * 60}, {"cdt", -5 * 60}, {"est", -5 * 60}, {"edt", -4 * 60}, {"bst", 60},
        {"wet", 0},      {"west", 60},    {"cet", 60},      {"cest", 120},    {"eet", 120},     {"eest", 180},
        {"msk", 180},    {"ist", 330},    {"sgt", 480},     {"hkt", 480},     {"jst", 540},     {"kst", 540},
        {"aest", 600},   {"aedt", 660},   {"nzst", 720},    {"nzdt", 780}};
    static const QHash<QString, QByteArray> regions{{"pt", "America/Los_Angeles"}, {"mt", "America/Denver"},
                                                    {"ct", "America/Chicago"},     {"et", "America/New_York"}};
    const QString key = name.trimmed().toLower();
    if (const auto offset = offsets.constFind(key); offset != offsets.constEnd())
        return std::make_pair(QTimeZone(*offset * 60), key.toUpper());
    if (const auto region = regions.constFind(key); region != regions.constEnd())
        return std::make_pair(QTimeZone(*region), key.toUpper());
    if (const QByteArray id = cityZone(key); !id.isEmpty())
        return std::make_pair(QTimeZone(id), QString::fromLatin1(id).replace('_', ' '));
    return std::nullopt;
}

// "9 pm PST tomorrow", "9:30pm PT in Berlin", "15:00 in Tokyo": a time of
// day in one zone, in another, the local one unless named. A bare hour is
// a number, so a time has minutes or am/pm.
std::optional<Calc::Result> clockIn(const QString &text, const QDateTime &now) {
    static const QRegularExpression timePattern("^(\\d{1,2})(?::(\\d{2}))?\\s*(a\\.?m\\.?|p\\.?m\\.?)?(?=\\s|$)");
    const QString lower = text.trimmed().toLower();
    const auto time = timePattern.match(lower);
    if (!time.hasMatch() || (time.captured(2).isEmpty() && time.captured(3).isEmpty()))
        return std::nullopt;
    int hour = time.captured(1).toInt();
    const int minute = time.captured(2).isEmpty() ? 0 : time.captured(2).toInt();
    const QString meridiem = time.captured(3);
    if (!meridiem.isEmpty()) {
        if (hour < 1 || hour > 12)
            return std::nullopt;
        hour = meridiem.startsWith('p') ? hour % 12 + 12 : hour % 12;
    }
    if (hour > 23 || minute > 59)
        return std::nullopt;

    QString rest = lower.mid(time.capturedEnd()).trimmed();
    int day = 0;
    static const QRegularExpression dayWord("(^|\\s)(today|tomorrow|yesterday)(?=\\s|$)");
    if (const auto found = dayWord.match(rest); found.hasMatch()) {
        day = found.captured(2) == "tomorrow" ? 1 : found.captured(2) == "yesterday" ? -1 : 0;
        rest.remove(found.capturedStart(), found.capturedLength());
        rest = rest.simplified();
    }
    QString from = rest, to;
    static const QRegularExpression connective("(?:^|\\s)(?:in|to)\\s+");
    if (const auto split = connective.match(rest); split.hasMatch()) {
        from = rest.left(split.capturedStart()).trimmed();
        to = rest.mid(split.capturedEnd()).trimmed();
    }
    if (from.isEmpty() && to.isEmpty())
        return std::nullopt;
    const auto source = from.isEmpty() ? std::make_optional(std::make_pair(now.timeZone(), QString())) : zoneNamed(from);
    const auto target = to.isEmpty() ? std::make_optional(std::make_pair(now.timeZone(), QString())) : zoneNamed(to);
    if (!source || !target)
        return std::nullopt;

    const QDate date = now.toTimeZone(source->first).date().addDays(day);
    const QDateTime there = QDateTime(date, QTime(hour, minute), source->first).toTimeZone(target->first);
    const QLocale locale;
    const QString shown = locale.toString(there.time(), QLocale::ShortFormat);
    const QString where = target->second.isEmpty() ? QString() : target->second + " · ";
    return Calc::Result{shown, shown, where + locale.toString(there.date(), QLocale::LongFormat)};
}

std::optional<Calc::Result> timeIn(const QString &text, const QDateTime &now) {
    static const QRegularExpression pattern("^time\\s+in\\s+(.+)$");
    const auto match = pattern.match(text.trimmed().toLower());
    if (!match.hasMatch())
        return std::nullopt;
    const QByteArray zoneId = cityZone(match.captured(1));
    if (zoneId.isEmpty())
        return std::nullopt;
    const QDateTime there = now.toTimeZone(QTimeZone(zoneId));
    const QLocale locale;
    const QString time = locale.toString(there.time(), QLocale::ShortFormat);
    return Calc::Result{time, time,
                        QString::fromLatin1(zoneId).replace('_', ' ') + " · " + locale.toString(there.date(), QLocale::LongFormat)};
}

// ---- Currencies ------------------------------------------------------

// The ECB's reference currencies, with the euro they are given against.
const QStringList currencies{"EUR", "USD", "JPY", "BGN", "CZK", "DKK", "GBP", "HUF", "PLN", "RON", "SEK",
                             "CHF", "ISK", "NOK", "TRY", "AUD", "BRL", "CAD", "CNY", "HKD", "IDR", "ILS",
                             "INR", "KRW", "MXN", "MYR", "NZD", "PHP", "SGD", "THB", "ZAR"};

QHash<QString, double> &rates() {
    static QHash<QString, double> perEuro;
    return perEuro;
}

QDate &ratesDay() {
    static QDate day;
    return day;
}

// "10 DKK in USD", "€25 to sek", "1,250.50 usd as eur".
struct Exchange {
    double amount = 0;
    QString from;
    QString to;
};

QString currencyCode(const QString &word) {
    static const QHash<QString, QString> symbols{{"€", "EUR"}, {"$", "USD"}, {"£", "GBP"}, {"¥", "JPY"}};
    if (symbols.contains(word))
        return symbols.value(word);
    const QString code = word.toUpper();
    return currencies.contains(code) ? code : QString();
}

std::optional<Exchange> exchange(const QString &text) {
    static const QRegularExpression pattern("^([€$£¥])?\\s*(\\d[\\d,.]*)\\s*([a-z]{3}|[€$£¥])?\\s+(?:in|to|as)\\s+([a-z]{3}|[€$£¥])$",
                                            QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(text.trimmed());
    if (!match.hasMatch() || match.captured(1).isEmpty() == match.captured(3).isEmpty())
        return std::nullopt;
    Exchange wanted;
    wanted.from = currencyCode(match.captured(1).isEmpty() ? match.captured(3) : match.captured(1));
    wanted.to = currencyCode(match.captured(4));
    if (wanted.from.isEmpty() || wanted.to.isEmpty())
        return std::nullopt;
    // A comma with three digits after it groups thousands; otherwise it is
    // the decimal comma most of Europe writes.
    QString number = match.captured(2);
    static const QRegularExpression grouped(",\\d{3}(?!\\d)");
    if (number.contains('.') || grouped.match(number).hasMatch())
        number.remove(',');
    else
        number.replace(',', '.');
    bool ok = false;
    wanted.amount = number.toDouble(&ok);
    if (!ok)
        return std::nullopt;
    return wanted;
}

std::optional<Calc::Result> currency(const QString &text) {
    const auto wanted = exchange(text);
    if (!wanted)
        return std::nullopt;
    auto perEuro = [](const QString &code) { return code == "EUR" ? 1.0 : rates().value(code, 0); };
    const double from = perEuro(wanted->from), to = perEuro(wanted->to);
    if (from <= 0 || to <= 0)
        return std::nullopt;
    const double value = std::round(wanted->amount / from * to * 100) / 100;
    const QLocale locale;
    return Calc::Result{locale.toString(value, 'f', 2) + " " + wanted->to, QString::number(value, 'f', 2),
                        text.trimmed() + " · ECB " + locale.toString(ratesDay(), QLocale::ShortFormat)};
}

// A colour as CSS writes it: "#f80", "#ff8800", "rgb(255, 136, 0)",
// "hsl(32, 100%, 50%)", with commas or spaces between the numbers.
std::optional<QColor> colorNamed(const QString &text) {
    static const QRegularExpression hex("^#(?:[0-9a-f]{3}|[0-9a-f]{6})$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression functional(
        "^(rgb|hsl)\\(\\s*(\\d{1,3})(?:\\s*,\\s*|\\s+)(\\d{1,3})%?(?:\\s*,\\s*|\\s+)(\\d{1,3})%?\\s*\\)$",
        QRegularExpression::CaseInsensitiveOption);
    if (hex.match(text).hasMatch())
        return QColor(text);
    const QRegularExpressionMatch found = functional.match(text);
    if (!found.hasMatch())
        return std::nullopt;
    const int a = found.captured(2).toInt(), b = found.captured(3).toInt(), c = found.captured(4).toInt();
    if (found.captured(1).compare("rgb", Qt::CaseInsensitive) == 0) {
        if (a > 255 || b > 255 || c > 255)
            return std::nullopt;
        return QColor(a, b, c);
    }
    if (a > 360 || b > 100 || c > 100)
        return std::nullopt;
    return QColor::fromHslF((a % 360) / 360.0f, b / 100.0f, c / 100.0f);
}

QString colorAs(const QColor &color, const QString &form) {
    if (form == "rgb")
        return QString("rgb(%1, %2, %3)").arg(color.red()).arg(color.green()).arg(color.blue());
    if (form == "hsl") {
        // Grey has no hue, which Qt says with -1.
        const int hue = qRound(std::max(0.0f, color.hslHueF()) * 360) % 360;
        return QString("hsl(%1, %2%, %3%)")
            .arg(hue)
            .arg(qRound(color.hslSaturationF() * 100))
            .arg(qRound(color.lightnessF() * 100));
    }
    return color.name();
}

// "#ff8800 to rgb", "rgb(255 136 0) as hsl", "hsl(32, 100%, 50%) in hex",
// and a colour on its own, "#ff8800", shown in the other two forms.
std::optional<Calc::Result> colour(const QString &text) {
    static const QRegularExpression asked("^(.+?)\\s+(?:to|in|as)\\s+(hex|rgb|hsl)$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bare("^#[0-9a-f]{6}$", QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch found = asked.match(text);
    if (found.hasMatch()) {
        const auto color = colorNamed(found.captured(1).trimmed());
        if (!color)
            return std::nullopt;
        const QString answer = colorAs(*color, found.captured(2).toLower());
        return Calc::Result{answer, answer, text, color->name()};
    }
    if (!bare.match(text).hasMatch())
        return std::nullopt;
    const QColor color(text);
    return Calc::Result{color.name(), color.name(), colorAs(color, "rgb") + " · " + colorAs(color, "hsl"), color.name()};
}

} // namespace

void Calc::setRates(const QHash<QString, double> &perEuro, const QDate &day) {
    rates() = perEuro;
    ratesDay() = day;
}

bool Calc::hasRates() { return !rates().isEmpty(); }

bool Calc::wantsRates(const QString &text) { return exchange(text).has_value(); }

QHash<QString, double> Calc::readRates(const QByteArray &xml, QDate *day) {
    QHash<QString, double> perEuro;
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QLatin1String("Cube"))
            continue;
        const QXmlStreamAttributes attributes = reader.attributes();
        if (attributes.hasAttribute("time"))
            *day = QDate::fromString(attributes.value("time").toString(), Qt::ISODate);
        bool ok = false;
        const double rate = attributes.value("rate").toDouble(&ok);
        const QString code = attributes.value("currency").toString();
        if (ok && rate > 0 && currencies.contains(code))
            perEuro[code] = rate;
    }
    return perEuro;
}

std::optional<Calc::Result> Calc::evaluate(const QString &text, const QDateTime &now) {
    const QString input = text.trimmed();
    if (input.isEmpty() || input.size() > 200)
        return std::nullopt;
    // An "e" on its own is the first letter of a word far more often than
    // it is Euler's number, which "e^2" and "2e" still reach.
    if (input.compare("e", Qt::CaseInsensitive) == 0)
        return std::nullopt;

    if (auto result = timeIn(input, now))
        return result;
    if (auto result = clockIn(input, now))
        return result;
    if (auto result = currency(input))
        return result;
    if (auto result = colour(input))
        return result;
    if (auto result = days(input, now.date()))
        return result;
    if (auto result = shifted(input, now.date()))
        return result;
    if (auto result = unixTime(input, now))
        return result;

    // "5 ft to cm", "10 km in mi", "255 as hex": the last such word splits it.
    // The space after it is only looked at, so that the "to" of "5 in to cm"
    // still has one in front after the inches took theirs.
    static const QRegularExpression connective("\\s+(?:to|in|as)(?=\\s)", QRegularExpression::CaseInsensitiveOption);
    qsizetype split = -1, length = 0;
    for (auto match = connective.globalMatch(input); match.hasNext();) {
        const auto found = match.next();
        split = found.capturedStart();
        length = found.capturedLength();
    }
    if (split > 0) {
        if (auto result = conversion(input.left(split), input.mid(split + length).trimmed(), input))
            return result;
    }

    Parser parser(input.endsWith('=') ? input.chopped(1) : input);
    const auto value = parser.parse();
    if (!value || !parser.calculated())
        return std::nullopt;
    const double number = tidy(*value);
    return Result{shownNumber(number), plainNumber(number), input};
}
