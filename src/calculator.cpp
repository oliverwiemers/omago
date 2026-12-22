// Translated from omacast's core/Calculator.js (MIT, (c) 2026 typecraft and
// omacast contributors); the colours come from the Tuna-style Omago.
#include "calculator.h"

#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamReader>
#include <array>
#include <cmath>
#include <functional>
#include <memory>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Calculator)
};

// A text from one of the tables below, in the language shown.
QString translated(const char *text, int n = -1) { return QCoreApplication::translate("Calculator", text, nullptr, n); }

// Thrown when the query is not a calculation after all.
struct Fail {};

constexpr double Pi = 3.14159265358979323846;

double jsRound(double x) { return std::floor(x + 0.5); }
bool isInteger(double x) { return std::isfinite(x) && std::floor(x) == x; }

// ------------------------------------------------------------------ units

// Dimensions: length, mass, time, temperature, current, data (bits), angle,
// money, CSS pixels.
enum Dim { L, M, T, K, I, D, A, C, P, DimCount };
using Dims = std::array<int, DimCount>;

Dims dims(std::initializer_list<std::pair<Dim, int>> spec) {
    Dims out{};
    for (const auto &[dim, power] : spec)
        out[dim] = power;
    return out;
}

Dims combine(const Dims &a, const Dims &b, int sign) {
    Dims out{};
    for (int k = 0; k < DimCount; ++k)
        out[k] = a[k] + sign * b[k];
    return out;
}

Dims scaled(const Dims &a, int n) {
    Dims out{};
    for (int k = 0; k < DimCount; ++k)
        out[k] = a[k] * n;
    return out;
}

bool isEmpty(const Dims &d) {
    for (int k = 0; k < DimCount; ++k)
        if (d[k])
            return false;
    return true;
}

// The units whose size comes from the settings rather than the table.
enum class Special { None, Rem, WorkDay, WorkWeek };

struct Unit {
    QString sym;
    QString name;
    QString plural;
    Dims dims{};
    double factor = 1; // to the SI base
    double offset = 0; // affine: base = (x + offset) * factor
    bool longForm = false; // "1.5 hours", not "1.5 h"
    QString currency;
    QString hint; // the family a product simplifies to: "60 mph × 2 h" is miles
    QList<const Unit *> atoms; // the named units a compound is made of
    const char *caption = nullptr; // counted, its title: "Centimeters"
    const char *words = nullptr;   // counted, a long unit's word: "hours"
    Special special = Special::None;
};
using UnitRef = std::shared_ptr<const Unit>;

// Every unit's caption, by its English plural, so the catalogs carry them.
const char *const unitCaptions[] = {
    QT_TR_N_NOOP("Meters"), QT_TR_N_NOOP("Kilometers"), QT_TR_N_NOOP("Decimeters"), QT_TR_N_NOOP("Centimeters"),
    QT_TR_N_NOOP("Millimeters"), QT_TR_N_NOOP("Micrometers"), QT_TR_N_NOOP("Nanometers"), QT_TR_N_NOOP("Inches"),
    QT_TR_N_NOOP("Feet"), QT_TR_N_NOOP("Yards"), QT_TR_N_NOOP("Miles"), QT_TR_N_NOOP("Nautical Miles"),
    QT_TR_N_NOOP("Light Years"), QT_TR_N_NOOP("Astronomical Units"), QT_TR_N_NOOP("Grams"), QT_TR_N_NOOP("Kilograms"),
    QT_TR_N_NOOP("Milligrams"), QT_TR_N_NOOP("Micrograms"), QT_TR_N_NOOP("Tonnes"), QT_TR_N_NOOP("Pounds"),
    QT_TR_N_NOOP("Ounces"), QT_TR_N_NOOP("Stones"), QT_TR_N_NOOP("Tons"), QT_TR_N_NOOP("Carats"),
    QT_TR_N_NOOP("Seconds"), QT_TR_N_NOOP("Milliseconds"), QT_TR_N_NOOP("Microseconds"), QT_TR_N_NOOP("Nanoseconds"),
    QT_TR_N_NOOP("Minutes"), QT_TR_N_NOOP("Hours"), QT_TR_N_NOOP("Days"), QT_TR_N_NOOP("Weeks"), QT_TR_N_NOOP("Months"),
    QT_TR_N_NOOP("Years"), QT_TR_N_NOOP("Decades"), QT_TR_N_NOOP("Centuries"), QT_TR_N_NOOP("Work Days"),
    QT_TR_N_NOOP("Work Weeks"), QT_TR_N_NOOP("Kelvins"), QT_TR_N_NOOP("Celsius"), QT_TR_N_NOOP("Fahrenheit"),
    QT_TR_N_NOOP("Square Meters"), QT_TR_N_NOOP("Square Kilometers"), QT_TR_N_NOOP("Square Centimeters"),
    QT_TR_N_NOOP("Square Millimeters"), QT_TR_N_NOOP("Square Feet"), QT_TR_N_NOOP("Square Inches"),
    QT_TR_N_NOOP("Square Yards"), QT_TR_N_NOOP("Square Miles"), QT_TR_N_NOOP("Hectares"), QT_TR_N_NOOP("Acres"),
    QT_TR_N_NOOP("Liters"), QT_TR_N_NOOP("Deciliters"), QT_TR_N_NOOP("Centiliters"), QT_TR_N_NOOP("Milliliters"),
    QT_TR_N_NOOP("Cubic Meters"), QT_TR_N_NOOP("Cubic Centimeters"), QT_TR_N_NOOP("Cubic Feet"),
    QT_TR_N_NOOP("Cubic Inches"), QT_TR_N_NOOP("Gallons"), QT_TR_N_NOOP("Imperial Gallons"), QT_TR_N_NOOP("Quarts"),
    QT_TR_N_NOOP("Pints"), QT_TR_N_NOOP("Cups"), QT_TR_N_NOOP("Fluid Ounces"), QT_TR_N_NOOP("Tablespoons"),
    QT_TR_N_NOOP("Teaspoons"), QT_TR_N_NOOP("Kilometers Per Hour"), QT_TR_N_NOOP("Meters Per Second"),
    QT_TR_N_NOOP("Miles Per Hour"), QT_TR_N_NOOP("Knots"), QT_TR_N_NOOP("Feet Per Second"), QT_TR_N_NOOP("Bits"),
    QT_TR_N_NOOP("Bytes"), QT_TR_N_NOOP("Kilobytes"), QT_TR_N_NOOP("Kibibytes"), QT_TR_N_NOOP("Kilobits"),
    QT_TR_N_NOOP("Kilobits Per Second"), QT_TR_N_NOOP("Megabytes"), QT_TR_N_NOOP("Mebibytes"),
    QT_TR_N_NOOP("Megabits"), QT_TR_N_NOOP("Megabits Per Second"), QT_TR_N_NOOP("Gigabytes"),
    QT_TR_N_NOOP("Gibibytes"), QT_TR_N_NOOP("Gigabits"), QT_TR_N_NOOP("Gigabits Per Second"),
    QT_TR_N_NOOP("Terabytes"), QT_TR_N_NOOP("Tebibytes"), QT_TR_N_NOOP("Terabits"),
    QT_TR_N_NOOP("Terabits Per Second"), QT_TR_N_NOOP("Petabytes"), QT_TR_N_NOOP("Pebibytes"),
    QT_TR_N_NOOP("Petabits"), QT_TR_N_NOOP("Petabits Per Second"), QT_TR_N_NOOP("Radians"), QT_TR_N_NOOP("Degrees"),
    QT_TR_N_NOOP("Gradians"), QT_TR_N_NOOP("Arcminutes"), QT_TR_N_NOOP("Arcseconds"), QT_TR_N_NOOP("Turns"),
    QT_TR_N_NOOP("Joules"), QT_TR_N_NOOP("Kilojoules"), QT_TR_N_NOOP("Megajoules"), QT_TR_N_NOOP("Calories"),
    QT_TR_N_NOOP("Kilocalories"), QT_TR_N_NOOP("Watt Hours"), QT_TR_N_NOOP("Kilowatt Hours"),
    QT_TR_N_NOOP("Megawatt Hours"), QT_TR_N_NOOP("Gigawatt Hours"), QT_TR_N_NOOP("Electronvolts"),
    QT_TR_N_NOOP("British Thermal Units"), QT_TR_N_NOOP("Watts"), QT_TR_N_NOOP("Milliwatts"),
    QT_TR_N_NOOP("Kilowatts"), QT_TR_N_NOOP("Megawatts"), QT_TR_N_NOOP("Gigawatts"), QT_TR_N_NOOP("Horsepower"),
    QT_TR_N_NOOP("Pascals"), QT_TR_N_NOOP("Hectopascals"), QT_TR_N_NOOP("Kilopascals"), QT_TR_N_NOOP("Megapascals"),
    QT_TR_N_NOOP("Bars"), QT_TR_N_NOOP("Millibars"), QT_TR_N_NOOP("Atmospheres"), QT_TR_N_NOOP("Psi"),
    QT_TR_N_NOOP("Millimeters Of Mercury"), QT_TR_N_NOOP("Torr"), QT_TR_N_NOOP("Newtons"),
    QT_TR_N_NOOP("Kilonewtons"), QT_TR_N_NOOP("Pounds Force"), QT_TR_N_NOOP("Hertz"), QT_TR_N_NOOP("Kilohertz"),
    QT_TR_N_NOOP("Megahertz"), QT_TR_N_NOOP("Gigahertz"), QT_TR_N_NOOP("Volts"), QT_TR_N_NOOP("Millivolts"),
    QT_TR_N_NOOP("Kilovolts"), QT_TR_N_NOOP("Amperes"), QT_TR_N_NOOP("Milliamperes"), QT_TR_N_NOOP("Pixels"),
    QT_TR_N_NOOP("Points"), QT_TR_N_NOOP("Rems"), QT_TR_N_NOOP("Ems"),
};

// What a long unit says after its number.
const char *const unitWords[] = {
    QT_TR_N_NOOP("seconds"), QT_TR_N_NOOP("minutes"), QT_TR_N_NOOP("hours"), QT_TR_N_NOOP("days"),
    QT_TR_N_NOOP("weeks"), QT_TR_N_NOOP("months"), QT_TR_N_NOOP("years"), QT_TR_N_NOOP("decades"),
    QT_TR_N_NOOP("centuries"), QT_TR_N_NOOP("work days"), QT_TR_N_NOOP("work weeks"), QT_TR_N_NOOP("tons"),
    QT_TR_N_NOOP("pints"), QT_TR_N_NOOP("cups"),
};

QString titleCase(QString s) {
    for (qsizetype i = 0; i < s.size(); ++i)
        if ((i == 0 || s[i - 1].isSpace()) && s[i].isLower())
            s[i] = s[i].toUpper();
    return s;
}

struct Currency {
    const char *code;
    const char16_t *symbol;
    QStringList names;
    const char *caption;
    int decimals = 2;
};

// ECB reference rates. The factor is resolved per call from the rates.
const QList<Currency> &currencies() {
    static const QList<Currency> list{
        {"USD", u"$", {"dollar", "dollars", "us dollar", "us dollars", "buck", "bucks", "usd"}, QT_TR_NOOP("US Dollar")},
        {"EUR", u"\u20ac", {"euro", "euros", "eur"}, QT_TR_NOOP("Euro")},
        {"GBP", u"\u00a3", {"british pound", "british pounds", "pound sterling", "pounds sterling", "quid", "gbp"},
         QT_TR_NOOP("British Pound")},
        {"JPY", u"\u00a5", {"yen", "japanese yen", "jpy"}, QT_TR_NOOP("Japanese Yen"), 0},
        {"CNY", u"", {"yuan", "renminbi", "rmb", "cny"}, QT_TR_NOOP("Yuan")},
        {"INR", u"\u20b9", {"rupee", "rupees", "indian rupee", "indian rupees", "inr"}, QT_TR_NOOP("Indian Rupee")},
        {"KRW", u"\u20a9", {"won", "korean won", "krw"}, QT_TR_NOOP("Korean Won"), 0},
        {"TRY", u"\u20ba", {"lira", "turkish lira", "try"}, QT_TR_NOOP("Turkish Lira")},
        {"CHF", u"", {"franc", "francs", "swiss franc", "swiss francs", "chf"}, QT_TR_NOOP("Swiss Franc")},
        {"CAD", u"", {"canadian dollar", "canadian dollars", "cad"}, QT_TR_NOOP("Canadian Dollar")},
        {"AUD", u"", {"australian dollar", "australian dollars", "aud"}, QT_TR_NOOP("Australian Dollar")},
        {"NZD", u"", {"new zealand dollar", "new zealand dollars", "nzd"}, QT_TR_NOOP("New Zealand Dollar")},
        {"HKD", u"", {"hong kong dollar", "hong kong dollars", "hkd"}, QT_TR_NOOP("Hong Kong Dollar")},
        {"SGD", u"", {"singapore dollar", "singapore dollars", "sgd"}, QT_TR_NOOP("Singapore Dollar")},
        {"MXN", u"", {"mexican peso", "mexican pesos", "mxn"}, QT_TR_NOOP("Mexican Peso")},
        {"BRL", u"", {"real", "reais", "brazilian real", "brl"}, QT_TR_NOOP("Brazilian Real")},
        {"SEK", u"", {"swedish krona", "swedish kronor", "sek"}, QT_TR_NOOP("Swedish Krona")},
        {"NOK", u"", {"norwegian krone", "norwegian kroner", "nok"}, QT_TR_NOOP("Norwegian Krone")},
        {"DKK", u"", {"danish krone", "danish kroner", "dkk"}, QT_TR_NOOP("Danish Krone")},
        {"PLN", u"", {"zloty", "zlotys", "polish zloty", "pln"}, QT_TR_NOOP("Polish Zloty")},
        {"CZK", u"", {"koruna", "czech koruna", "czk"}, QT_TR_NOOP("Czech Koruna")},
        {"HUF", u"", {"forint", "forints", "huf"}, QT_TR_NOOP("Forint"), 0},
        {"RON", u"", {"leu", "lei", "romanian leu", "ron"}, QT_TR_NOOP("Romanian Leu")},
        {"ISK", u"", {"icelandic krona", "isk"}, QT_TR_NOOP("Icelandic Krona"), 0},
        {"ILS", u"\u20aa", {"shekel", "shekels", "ils"}, QT_TR_NOOP("Shekel")},
        {"ZAR", u"", {"rand", "south african rand", "zar"}, QT_TR_NOOP("South African Rand")},
        {"THB", u"", {"baht", "thai baht", "thb"}, QT_TR_NOOP("Thai Baht")},
        {"MYR", u"", {"ringgit", "myr"}, QT_TR_NOOP("Ringgit")},
        {"PHP", u"", {"philippine peso", "philippine pesos", "php"}, QT_TR_NOOP("Philippine Peso")},
        {"IDR", u"", {"rupiah", "indonesian rupiah", "idr"}, QT_TR_NOOP("Indonesian Rupiah"), 0},
    };
    return list;
}

const Currency *currency(const QString &code) {
    for (const Currency &c : currencies())
        if (code == QLatin1String(c.code))
            return &c;
    return nullptr;
}

QString currencySymbolCode(QChar ch) {
    for (const Currency &c : currencies()) {
        const QString symbol = QString::fromUtf16(c.symbol);
        if (!symbol.isEmpty() && symbol[0] == ch)
            return QString::fromLatin1(c.code);
    }
    return {};
}

struct UnitOptions {
    QString display;
    double offset = 0;
    bool longForm = false;
    QString currency;
    QString hint;
    QStringList aliases;
    Special special = Special::None;

    UnitOptions shown(const QString &v) const { auto o = *this; o.display = v; return o; }
    UnitOptions offsetBy(double v) const { auto o = *this; o.offset = v; return o; }
    UnitOptions spelledOut() const { auto o = *this; o.longForm = true; return o; }
    UnitOptions money(const QString &v) const { auto o = *this; o.currency = v; return o; }
    UnitOptions family(const QString &v) const { auto o = *this; o.hint = v; return o; }
    UnitOptions also(const QStringList &v) const { auto o = *this; o.aliases = v; return o; }
    UnitOptions setting(Special v) const { auto o = *this; o.special = v; return o; }
};

// The unit table: symbols match case-sensitively, names (singular, plural)
// and aliases case-insensitively; the first unit to take a key keeps it.
struct Registry {
    QHash<QString, UnitRef> units;
    QHash<QString, UnitRef> names;
    QList<std::shared_ptr<Unit>> all;
    UnitRef second, minute, hour, day, week, month, year, radian;
    QSet<QString> numberOnly;

    std::shared_ptr<Unit> def(const QStringList &symbols, const QStringList &unitNames, const Dims &d, double factor,
                              const UnitOptions &opts = {}) {
        auto unit = std::make_shared<Unit>();
        unit->sym = !opts.display.isEmpty() ? opts.display : !symbols.isEmpty() ? symbols[0] : unitNames.value(0);
        unit->name = !unitNames.isEmpty() ? unitNames[0] : symbols.value(0);
        unit->plural = unitNames.size() > 1 ? unitNames[1] : !unitNames.isEmpty() ? unitNames[0] + "s" : symbols.value(0);
        unit->dims = d;
        unit->factor = factor;
        unit->offset = opts.offset;
        unit->longForm = opts.longForm;
        unit->currency = opts.currency;
        unit->hint = opts.hint;
        unit->special = opts.special;
        unit->atoms = {unit.get()};
        for (const QString &symbol : symbols)
            if (!units.contains(symbol))
                units.insert(symbol, unit);
        for (const QString &name : unitNames + opts.aliases)
            if (!names.contains(name.toLower()))
                names.insert(name.toLower(), unit);
        all << unit;
        return unit;
    }

    // SI prefixes for a base unit: def("m", …) plus km, cm, mm, ….
    QList<std::shared_ptr<Unit>> defPrefixed(const QString &sym, const QString &name, const Dims &d, double factor,
                                             const QString &which, const UnitOptions &opts = {}) {
        struct Prefix {
            const char16_t *symbol;
            const char *name;
            double factor;
        };
        static const Prefix prefixes[] = {{u"P", "peta", 1e15}, {u"T", "tera", 1e12},  {u"G", "giga", 1e9},
                                          {u"M", "mega", 1e6},  {u"k", "kilo", 1e3},   {u"h", "hecto", 1e2},
                                          {u"d", "deci", 1e-1}, {u"c", "centi", 1e-2}, {u"m", "milli", 1e-3},
                                          {u"\u00b5", "micro", 1e-6}, {u"n", "nano", 1e-9}};
        QList<std::shared_ptr<Unit>> made{def({sym}, {name, name + "s"}, d, factor, opts)};
        for (const Prefix &p : prefixes) {
            const QString symbol = QString::fromUtf16(p.symbol);
            if (!which.contains(symbol))
                continue;
            QStringList symbols{symbol + sym};
            if (symbol == QStringLiteral(u"\u00b5"))
                symbols << "u" + sym << QStringLiteral(u"\u03bc") + sym;
            const QString prefixed = QLatin1String(p.name) + name;
            made << def(symbols, {prefixed, prefixed + "s"}, d, factor * p.factor, opts);
        }
        return made;
    }

    Registry() {
        const Dims len = dims({{L, 1}}), mass = dims({{M, 1}}), time = dims({{T, 1}});
        const Dims area = dims({{L, 2}}), volume = dims({{L, 3}});
        const QString micro = QStringLiteral(u"\u00b5"), mu = QStringLiteral(u"\u03bc");
        const QString sq = QStringLiteral(u"\u00b2"), cu = QStringLiteral(u"\u00b3");

        // Length
        defPrefixed("m", "meter", len, 1, "kcm" + micro + "nd");
        for (const QString &p : {QStringLiteral("kilo"), QStringLiteral("centi"), QStringLiteral("milli"),
                                 QStringLiteral("micro"), QStringLiteral("nano"), QStringLiteral("deci")}) {
            const UnitRef unit = names.value(p + "meter");
            names.insert(p + "metre", unit);
            names.insert(p + "metres", unit);
        }
        names.insert("metre", units.value("m"));
        names.insert("metres", units.value("m"));
        def({"in", "\""}, {"inch", "inches"}, len, 0.0254);
        def({"ft", "'"}, {"foot", "feet"}, len, 0.3048);
        def({"yd"}, {"yard", "yards"}, len, 0.9144);
        def({"mi"}, {"mile", "miles"}, len, 1609.344);
        def({"nmi"}, {"nautical mile", "nautical miles"}, len, 1852);
        def({"ly"}, {"light year", "light years"}, len, 9.4607304725808e15, UnitOptions().also({"lightyear", "lightyears"}));
        def({"au", "AU"}, {"astronomical unit", "astronomical units"}, len, 1.495978707e11);

        // Mass
        def({"g"}, {"gram", "grams"}, mass, 1e-3, UnitOptions().also({"gramme", "grammes"}));
        def({"kg"}, {"kilogram", "kilograms"}, mass, 1, UnitOptions().also({"kilo", "kilos"}));
        def({"mg"}, {"milligram", "milligrams"}, mass, 1e-6);
        def({micro + "g", "ug", mu + "g", "mcg"}, {"microgram", "micrograms"}, mass, 1e-9);
        def({"t"}, {"tonne", "tonnes"}, mass, 1000, UnitOptions().also({"metric ton", "metric tons"}));
        def({"lb", "lbs"}, {"pound", "pounds"}, mass, 0.45359237);
        def({"oz"}, {"ounce", "ounces"}, mass, 0.028349523125);
        def({"st"}, {"stone", "stones"}, mass, 6.35029318);
        def({}, {"ton", "tons"}, mass, 907.18474, UnitOptions().shown("tons").spelledOut().also({"short ton", "short tons"}));
        def({"ct"}, {"carat", "carats"}, mass, 0.0002);

        // Time
        second = def({"s", "sec", "secs"}, {"second", "seconds"}, time, 1, UnitOptions().spelledOut());
        def({"ms"}, {"millisecond", "milliseconds"}, time, 1e-3);
        def({micro + "s", "us", mu + "s"}, {"microsecond", "microseconds"}, time, 1e-6);
        def({"ns"}, {"nanosecond", "nanoseconds"}, time, 1e-9);
        minute = def({"min", "mins"}, {"minute", "minutes"}, time, 60, UnitOptions().spelledOut());
        hour = def({"h", "hr", "hrs"}, {"hour", "hours"}, time, 3600, UnitOptions().spelledOut());
        day = def({"d"}, {"day", "days"}, time, 86400, UnitOptions().spelledOut());
        week = def({"wk", "wks"}, {"week", "weeks"}, time, 604800, UnitOptions().spelledOut());
        month = def({"mo"}, {"month", "months"}, time, 2629746, UnitOptions().spelledOut());
        year = def({"yr", "yrs", "y"}, {"year", "years"}, time, 31556952, UnitOptions().spelledOut());
        def({}, {"decade", "decades"}, time, 315569520, UnitOptions().spelledOut());
        def({}, {"century", "centuries"}, time, 3155695200, UnitOptions().spelledOut());
        // Work time follows the hours of a work day (8 unless set); a work
        // week is five work days.
        def({}, {"work day", "work days"}, time, 8 * 3600,
            UnitOptions().spelledOut().also({"workday", "workdays"}).setting(Special::WorkDay));
        def({}, {"work week", "work weeks"}, time, 40 * 3600,
            UnitOptions().spelledOut().also({"workweek", "workweeks"}).setting(Special::WorkWeek));

        // Temperature
        const Dims kelvin = dims({{K, 1}});
        def({"K"}, {"kelvin", "kelvins"}, kelvin, 1);
        def({QStringLiteral(u"\u00b0C"), "C", "degC"}, {"celsius", "celsius"}, kelvin, 1,
            UnitOptions().offsetBy(273.15).also({"degrees celsius", "centigrade"}));
        def({QStringLiteral(u"\u00b0F"), "F", "degF"}, {"fahrenheit", "fahrenheit"}, kelvin, 5.0 / 9,
            UnitOptions().offsetBy(459.67).also({"degrees fahrenheit"}));

        // Area
        def({"m" + sq, "m2", "sqm"}, {"square meter", "square meters"}, area, 1,
            UnitOptions().also({"square metre", "square metres", "sq m"}));
        def({"km" + sq, "km2"}, {"square kilometer", "square kilometers"}, area, 1e6,
            UnitOptions().also({"square kilometre", "square kilometres", "sq km"}));
        def({"cm" + sq, "cm2"}, {"square centimeter", "square centimeters"}, area, 1e-4, UnitOptions().also({"sq cm"}));
        def({"mm" + sq, "mm2"}, {"square millimeter", "square millimeters"}, area, 1e-6, UnitOptions().also({"sq mm"}));
        def({"ft" + sq, "ft2", "sqft"}, {"square foot", "square feet"}, area, 0.09290304, UnitOptions().also({"sq ft"}));
        def({"in" + sq, "in2"}, {"square inch", "square inches"}, area, 0.00064516, UnitOptions().also({"sq in"}));
        def({"yd" + sq, "yd2"}, {"square yard", "square yards"}, area, 0.83612736, UnitOptions().also({"sq yd"}));
        def({"mi" + sq, "mi2"}, {"square mile", "square miles"}, area, 2589988.110336, UnitOptions().also({"sq mi"}));
        def({"ha"}, {"hectare", "hectares"}, area, 1e4);
        def({"ac"}, {"acre", "acres"}, area, 4046.8564224);

        // Volume
        defPrefixed("L", "liter", volume, 1e-3, "mcd");
        units.insert("l", units.value("L"));
        units.insert("ml", units.value("mL"));
        units.insert("cl", units.value("cL"));
        units.insert("dl", units.value("dL"));
        names.insert("litre", units.value("L"));
        names.insert("litres", units.value("L"));
        names.insert("millilitre", units.value("mL"));
        names.insert("millilitres", units.value("mL"));
        def({"m" + cu, "m3"}, {"cubic meter", "cubic meters"}, volume, 1, UnitOptions().also({"cubic metre", "cubic metres"}));
        def({"cm" + cu, "cm3", "cc"}, {"cubic centimeter", "cubic centimeters"}, volume, 1e-6);
        def({"ft" + cu, "ft3"}, {"cubic foot", "cubic feet"}, volume, 0.028316846592);
        def({"in" + cu, "in3"}, {"cubic inch", "cubic inches"}, volume, 1.6387064e-5);
        def({"gal"}, {"gallon", "gallons"}, volume, 3.785411784e-3, UnitOptions().also({"us gallon", "us gallons"}));
        def({}, {"imperial gallon", "imperial gallons"}, volume, 4.54609e-3, UnitOptions().shown("imp gal"));
        def({"qt"}, {"quart", "quarts"}, volume, 9.46352946e-4);
        def({}, {"pint", "pints"}, volume, 4.73176473e-4, UnitOptions().shown("pints").spelledOut());
        def({"cup"}, {"cup", "cups"}, volume, 2.365882365e-4, UnitOptions().spelledOut());
        def({"floz", "fl oz"}, {"fluid ounce", "fluid ounces"}, volume, 2.95735295625e-5, UnitOptions().shown("fl oz"));
        def({"tbsp"}, {"tablespoon", "tablespoons"}, volume, 1.478676478125e-5);
        def({"tsp"}, {"teaspoon", "teaspoons"}, volume, 4.92892159375e-6);

        // Speed
        const Dims speed = dims({{L, 1}, {T, -1}});
        def({"km/h", "kph", "kmh"}, {"kilometer per hour", "kilometers per hour"}, speed, 1000.0 / 3600,
            UnitOptions().family("km").also({"kilometres per hour"}));
        def({"m/s"}, {"meter per second", "meters per second"}, speed, 1, UnitOptions().family("m").also({"metres per second"}));
        def({"mph"}, {"mile per hour", "miles per hour"}, speed, 0.44704, UnitOptions().family("mi"));
        def({"kn", "kt"}, {"knot", "knots"}, speed, 1852.0 / 3600, UnitOptions().family("nmi"));
        def({"ft/s", "fps"}, {"foot per second", "feet per second"}, speed, 0.3048, UnitOptions().family("ft"));

        // Data, in bits
        const Dims data = dims({{D, 1}}), rate = dims({{D, 1}, {T, -1}});
        def({"b", "bit"}, {"bit", "bits"}, data, 1);
        def({"B"}, {"byte", "bytes"}, data, 8);
        struct DataPrefix {
            const char *si;
            const char *name;
            const char *binary;
            const char *binaryName;
            int power;
        };
        const DataPrefix dataPrefixes[] = {{"k", "kilo", "Ki", "kibi", 1}, {"M", "mega", "Mi", "mebi", 2},
                                           {"G", "giga", "Gi", "gibi", 3}, {"T", "tera", "Ti", "tebi", 4},
                                           {"P", "peta", "Pi", "pebi", 5}};
        for (const DataPrefix &x : dataPrefixes) {
            const double dec = std::pow(1000, x.power), bin = std::pow(1024, x.power);
            const QString si = QLatin1String(x.si), name = QLatin1String(x.name);
            const QStringList upper = si == "k" ? QStringList{"K"} : QStringList{};
            QStringList bytes{si + "B"}, bits{si + "b", si + "bit"}, perSecond{si + "bps"};
            for (const QString &k : upper) {
                bytes << k + "B";
                bits << k + "b";
                perSecond << k + "bps";
            }
            def(bytes, {name + "byte", name + "bytes"}, data, 8 * dec);
            def({QLatin1String(x.binary) + "B"}, {QLatin1String(x.binaryName) + "byte", QLatin1String(x.binaryName) + "bytes"},
                data, 8 * bin);
            def(bits, {name + "bit", name + "bits"}, data, dec);
            def(perSecond, {name + "bit per second", name + "bits per second"}, rate, dec);
        }

        // Angles
        const Dims angle = dims({{A, 1}});
        radian = def({"rad"}, {"radian", "radians"}, angle, 1);
        def({QStringLiteral(u"\u00b0"), "deg"}, {"degree", "degrees"}, angle, Pi / 180);
        def({"grad"}, {"gradian", "gradians"}, angle, Pi / 200);
        def({"arcmin"}, {"arcminute", "arcminutes"}, angle, Pi / 10800);
        def({"arcsec"}, {"arcsecond", "arcseconds"}, angle, Pi / 648000);
        def({"rev"}, {"turn", "turns"}, angle, 2 * Pi, UnitOptions().also({"revolution", "revolutions"}));

        // Energy, power, pressure, force, frequency, electricity
        const Dims energy = dims({{M, 1}, {L, 2}, {T, -2}}), power = dims({{M, 1}, {L, 2}, {T, -3}});
        const Dims pressure = dims({{M, 1}, {L, -1}, {T, -2}}), force = dims({{M, 1}, {L, 1}, {T, -2}});
        defPrefixed("J", "joule", energy, 1, "kM");
        def({"cal"}, {"calorie", "calories"}, energy, 4.184);
        def({"kcal", "Cal"}, {"kilocalorie", "kilocalories"}, energy, 4184);
        defPrefixed("Wh", "watt hour", energy, 3600, "kMG");
        def({"eV"}, {"electronvolt", "electronvolts"}, energy, 1.602176634e-19);
        def({"BTU", "btu"}, {"british thermal unit", "british thermal units"}, energy, 1055.05585262);
        defPrefixed("W", "watt", power, 1, "mkMG");
        def({"hp"}, {"horsepower", "horsepower"}, power, 745.69987158227022);
        defPrefixed("Pa", "pascal", pressure, 1, "hkM");
        def({"bar"}, {"bar", "bars"}, pressure, 1e5);
        def({"mbar"}, {"millibar", "millibars"}, pressure, 100);
        def({"atm"}, {"atmosphere", "atmospheres"}, pressure, 101325);
        def({"psi"}, {"psi", "psi"}, pressure, 6894.757293168);
        // omacast's plural here was "millimeter of mercurys".
        def({"mmHg"}, {"millimeter of mercury", "millimeters of mercury"}, pressure, 133.322387415);
        def({"torr", "Torr"}, {"torr", "torr"}, pressure, 133.322368);
        defPrefixed("N", "newton", force, 1, "k");
        def({"lbf"}, {"pound force", "pounds force"}, force, 4.4482216152605);
        // Hertz has no plural (omacast's was "hertzs").
        for (const auto &unit : defPrefixed("Hz", "hertz", dims({{T, -1}}), 1, "kMG"))
            unit->plural = unit->name;
        names.insert("hertz", units.value("Hz"));
        defPrefixed("V", "volt", dims({{M, 1}, {L, 2}, {T, -3}, {I, -1}}), 1, "mk");
        defPrefixed("A", "ampere", dims({{I, 1}}), 1, "m");
        names.insert("amp", units.value("A"));
        names.insert("amps", units.value("A"));

        // CSS lengths; rem and em follow the pixels a rem is set to (16).
        const Dims pixels = dims({{P, 1}});
        def({"px"}, {"pixel", "pixels"}, pixels, 1);
        def({"pt"}, {"point", "points"}, pixels, 4.0 / 3);
        def({"rem"}, {"rem", "rems"}, pixels, 16, UnitOptions().setting(Special::Rem));
        def({"em"}, {"em", "ems"}, pixels, 16, UnitOptions().setting(Special::Rem));

        // Currencies
        for (const Currency &c : currencies()) {
            const QString code = QString::fromLatin1(c.code);
            const auto unit = def({code}, {}, dims({{C, 1}}), 0, UnitOptions().money(code));
            unit->name = code;
            unit->plural = code;
            for (const QString &name : c.names)
                names.insert(name, unit);
        }

        // Words that read as units only right after a number ("5 in", "3 d").
        numberOnly = {"in", "d", "t", "y", "s", "h", "m", "g", "b", "B", "C", "F", "K", "A", "V", "N", "J", "W", "L",
                      "l", "cup", "st", "ct", "pt", "em", "mo", "kn", "kt", "ac", "ha", "bar"};

        // Captions and long words from the tables, by their English.
        QHash<QString, const char *> captions, words;
        for (const char *caption : unitCaptions)
            captions.insert(QString::fromUtf8(caption), caption);
        for (const char *word : unitWords)
            words.insert(QString::fromUtf8(word), word);
        for (const auto &unit : all) {
            if (!unit->currency.isEmpty())
                continue;
            unit->caption = captions.value(titleCase(unit->plural));
            if (unit->longForm)
                unit->words = words.value(unit->plural);
        }
    }
};

const Registry &registry() {
    static const Registry table;
    return table;
}

// ------------------------------------------------------------- vocabulary

const QHash<QString, double> &constants() {
    static const QHash<QString, double> table{
        {"pi", Pi},
        {QStringLiteral(u"\u03c0"), Pi},
        {"tau", 2 * Pi},
        {QStringLiteral(u"\u03c4"), 2 * Pi},
        {"e", std::exp(1.0)},
        {"phi", (1 + std::sqrt(5.0)) / 2},
        {QStringLiteral(u"\u03c6"), (1 + std::sqrt(5.0)) / 2},
    };
    return table;
}

using Function = std::function<double(const QList<double> &)>;

double arg(const QList<double> &a, int i) { return i < a.size() ? a[i] : std::nan(""); }

const QHash<QString, Function> &functions() {
    static const QHash<QString, Function> table = [] {
        QHash<QString, Function> f;
        auto one = [](double (*fn)(double)) { return Function([fn](const QList<double> &a) { return fn(arg(a, 0)); }); };
        f.insert("sqrt", one(std::sqrt));
        f.insert("cbrt", one(std::cbrt));
        f.insert("abs", one(std::fabs));
        f.insert("exp", one(std::exp));
        f.insert("ln", one(std::log));
        f.insert("log", [](const QList<double> &a) {
            return a.size() < 2 ? std::log10(arg(a, 0)) : std::log(arg(a, 0)) / std::log(arg(a, 1));
        });
        f.insert("log10", one(std::log10));
        f.insert("log2", one(std::log2));
        f.insert("floor", one(std::floor));
        f.insert("ceil", one(std::ceil));
        f.insert("trunc", one(std::trunc));
        f.insert("sign", [](const QList<double> &a) {
            const double x = arg(a, 0);
            return std::isnan(x) ? x : x > 0 ? 1.0 : x < 0 ? -1.0 : x;
        });
        f.insert("round", [](const QList<double> &a) {
            const double factor = std::pow(10, a.size() > 1 ? arg(a, 1) : 0);
            return jsRound(arg(a, 0) * factor) / factor;
        });
        f.insert("sin", one(std::sin));
        f.insert("cos", one(std::cos));
        f.insert("tan", one(std::tan));
        f.insert("asin", one(std::asin));
        f.insert("acos", one(std::acos));
        f.insert("atan", one(std::atan));
        f.insert("sinh", one(std::sinh));
        f.insert("cosh", one(std::cosh));
        f.insert("tanh", one(std::tanh));
        f.insert("min", [](const QList<double> &a) {
            double out = INFINITY;
            for (double x : a)
                out = std::isnan(x) || std::isnan(out) ? std::nan("") : std::min(out, x);
            return out;
        });
        f.insert("max", [](const QList<double> &a) {
            double out = -INFINITY;
            for (double x : a)
                out = std::isnan(x) || std::isnan(out) ? std::nan("") : std::max(out, x);
            return out;
        });
        f.insert("pow", [](const QList<double> &a) { return std::pow(arg(a, 0), arg(a, 1)); });
        f.insert("hypot", [](const QList<double> &a) {
            double sum = 0;
            for (double x : a)
                sum += x * x;
            return std::sqrt(sum);
        });
        f.insert("arcsin", f.value("asin"));
        f.insert("arccos", f.value("acos"));
        f.insert("arctan", f.value("atan"));
        return f;
    }();
    return table;
}

const QSet<QString> trig{"sin", "cos", "tan"};
const QSet<QString> inverseTrig{"asin", "acos", "atan", "arcsin", "arccos", "arctan"};
const QSet<QString> unitPreserving{"abs", "floor", "ceil", "round", "trunc", "min", "max"};
const QSet<QString> convertWords{"to", "in", "as", "into"};

constexpr int Scientific = -1;
int baseNamed(const QString &word) {
    static const QHash<QString, int> bases{{"hex", 16}, {"hexadecimal", 16}, {"bin", 2},  {"binary", 2},
                                           {"oct", 8},  {"octal", 8},        {"dec", 10}, {"decimal", 10},
                                           {"sci", Scientific}, {"scientific", Scientific}};
    return bases.value(word, 0);
}

const char *const monthShort[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
const char *const monthLong[] = {"january", "february", "march",     "april",   "may",      "june",
                                 "july",    "august",   "september", "october", "november", "december"};
const char *const weekdayShort[] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};
const char *const weekdayLong[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};

int monthIndex(const QString &word) {
    const QString w = word.toLower();
    if (w == "sept")
        return 8;
    for (int i = 0; i < 12; ++i)
        if (w == QLatin1String(monthShort[i]) || w == QLatin1String(monthLong[i]))
            return i;
    return -1;
}

int weekdayIndex(const QString &word) {
    const QString w = word.toLower();
    for (int i = 0; i < 7; ++i)
        if (w == QLatin1String(weekdayShort[i]) || w == QLatin1String(weekdayLong[i]))
            return i;
    return -1;
}

// Fixed-date holidays, as their next occurrence: [month, day].
const QHash<QString, std::pair<int, int>> &holidays() {
    static const QHash<QString, std::pair<int, int>> table{
        {"christmas", {11, 25}},      {"xmas", {11, 25}},          {"christmas eve", {11, 24}},
        {"christmas day", {11, 25}},  {"new year", {0, 1}},         {"new years", {0, 1}},
        {"new year's", {0, 1}},       {"new years day", {0, 1}},    {"new year's day", {0, 1}},
        {"new years eve", {11, 31}},  {"new year's eve", {11, 31}}, {"halloween", {9, 31}},
        {"valentines", {1, 14}},      {"valentine's", {1, 14}},     {"valentines day", {1, 14}},
        {"valentine's day", {1, 14}},
    };
    return table;
}

// Places for time zones: what is typed, the IANA zone, and how it is shown.
struct Place {
    const char *zone;
    const char *label;
};

const QHash<QString, Place> &places() {
    static const QHash<QString, Place> table{
        {"utc", {"UTC", QT_TR_NOOP("UTC")}},
        {"gmt", {"UTC", QT_TR_NOOP("GMT")}},
        {"z", {"UTC", QT_TR_NOOP("UTC")}},
        {"est", {"America/New_York", QT_TR_NOOP("Eastern Time")}},
        {"edt", {"America/New_York", QT_TR_NOOP("Eastern Time")}},
        {"et", {"America/New_York", QT_TR_NOOP("Eastern Time")}},
        {"eastern", {"America/New_York", QT_TR_NOOP("Eastern Time")}},
        {"cst", {"America/Chicago", QT_TR_NOOP("Central Time")}},
        {"cdt", {"America/Chicago", QT_TR_NOOP("Central Time")}},
        {"central", {"America/Chicago", QT_TR_NOOP("Central Time")}},
        {"mst", {"America/Denver", QT_TR_NOOP("Mountain Time")}},
        {"mdt", {"America/Denver", QT_TR_NOOP("Mountain Time")}},
        {"mountain", {"America/Denver", QT_TR_NOOP("Mountain Time")}},
        {"pst", {"America/Los_Angeles", QT_TR_NOOP("Pacific Time")}},
        {"pdt", {"America/Los_Angeles", QT_TR_NOOP("Pacific Time")}},
        {"pt", {"America/Los_Angeles", QT_TR_NOOP("Pacific Time")}},
        {"pacific", {"America/Los_Angeles", QT_TR_NOOP("Pacific Time")}},
        {"cet", {"Europe/Berlin", QT_TR_NOOP("Central European Time")}},
        {"cest", {"Europe/Berlin", QT_TR_NOOP("Central European Time")}},
        {"bst", {"Europe/London", QT_TR_NOOP("British Time")}},
        {"ist", {"Asia/Kolkata", QT_TR_NOOP("India")}},
        {"jst", {"Asia/Tokyo", QT_TR_NOOP("Japan")}},
        {"aest", {"Australia/Sydney", QT_TR_NOOP("Sydney")}},
        {"hst", {"Pacific/Honolulu", QT_TR_NOOP("Hawaii")}},
        {"akst", {"America/Anchorage", QT_TR_NOOP("Alaska")}},
        {"new york", {"America/New_York", QT_TR_NOOP("New York")}},
        {"nyc", {"America/New_York", QT_TR_NOOP("New York")}},
        {"ny", {"America/New_York", QT_TR_NOOP("New York")}},
        {"boston", {"America/New_York", QT_TR_NOOP("Boston")}},
        {"washington", {"America/New_York", QT_TR_NOOP("Washington")}},
        {"miami", {"America/New_York", QT_TR_NOOP("Miami")}},
        {"atlanta", {"America/New_York", QT_TR_NOOP("Atlanta")}},
        {"toronto", {"America/Toronto", QT_TR_NOOP("Toronto")}},
        {"montreal", {"America/Toronto", QT_TR_NOOP("Montreal")}},
        {"chicago", {"America/Chicago", QT_TR_NOOP("Chicago")}},
        {"dallas", {"America/Chicago", QT_TR_NOOP("Dallas")}},
        {"houston", {"America/Chicago", QT_TR_NOOP("Houston")}},
        {"austin", {"America/Chicago", QT_TR_NOOP("Austin")}},
        {"mexico city", {"America/Mexico_City", QT_TR_NOOP("Mexico City")}},
        {"denver", {"America/Denver", QT_TR_NOOP("Denver")}},
        {"phoenix", {"America/Phoenix", QT_TR_NOOP("Phoenix")}},
        {"calgary", {"America/Edmonton", QT_TR_NOOP("Calgary")}},
        {"los angeles", {"America/Los_Angeles", QT_TR_NOOP("Los Angeles")}},
        {"la", {"America/Los_Angeles", QT_TR_NOOP("Los Angeles")}},
        {"san francisco", {"America/Los_Angeles", QT_TR_NOOP("San Francisco")}},
        {"sf", {"America/Los_Angeles", QT_TR_NOOP("San Francisco")}},
        {"seattle", {"America/Los_Angeles", QT_TR_NOOP("Seattle")}},
        {"vancouver", {"America/Vancouver", QT_TR_NOOP("Vancouver")}},
        {"portland", {"America/Los_Angeles", QT_TR_NOOP("Portland")}},
        {"anchorage", {"America/Anchorage", QT_TR_NOOP("Anchorage")}},
        {"honolulu", {"Pacific/Honolulu", QT_TR_NOOP("Honolulu")}},
        {"hawaii", {"Pacific/Honolulu", QT_TR_NOOP("Hawaii")}},
        {"sao paulo", {"America/Sao_Paulo", QT_TR_NOOP("S\u00e3o Paulo")}},
        {QStringLiteral(u"s\u00e3o paulo"), {"America/Sao_Paulo", QT_TR_NOOP("S\u00e3o Paulo")}},
        {"rio", {"America/Sao_Paulo", QT_TR_NOOP("Rio de Janeiro")}},
        {"rio de janeiro", {"America/Sao_Paulo", QT_TR_NOOP("Rio de Janeiro")}},
        {"buenos aires", {"America/Argentina/Buenos_Aires", QT_TR_NOOP("Buenos Aires")}},
        {"santiago", {"America/Santiago", QT_TR_NOOP("Santiago")}},
        {"bogota", {"America/Bogota", QT_TR_NOOP("Bogot\u00e1")}},
        {"lima", {"America/Lima", QT_TR_NOOP("Lima")}},
        {"london", {"Europe/London", QT_TR_NOOP("London")}},
        {"uk", {"Europe/London", QT_TR_NOOP("United Kingdom")}},
        {"dublin", {"Europe/Dublin", QT_TR_NOOP("Dublin")}},
        {"lisbon", {"Europe/Lisbon", QT_TR_NOOP("Lisbon")}},
        {"paris", {"Europe/Paris", QT_TR_NOOP("Paris")}},
        {"berlin", {"Europe/Berlin", QT_TR_NOOP("Berlin")}},
        {"madrid", {"Europe/Madrid", QT_TR_NOOP("Madrid")}},
        {"barcelona", {"Europe/Madrid", QT_TR_NOOP("Barcelona")}},
        {"rome", {"Europe/Rome", QT_TR_NOOP("Rome")}},
        {"milan", {"Europe/Rome", QT_TR_NOOP("Milan")}},
        {"amsterdam", {"Europe/Amsterdam", QT_TR_NOOP("Amsterdam")}},
        {"brussels", {"Europe/Brussels", QT_TR_NOOP("Brussels")}},
        {"zurich", {"Europe/Zurich", QT_TR_NOOP("Zurich")}},
        {"vienna", {"Europe/Vienna", QT_TR_NOOP("Vienna")}},
        {"prague", {"Europe/Prague", QT_TR_NOOP("Prague")}},
        {"copenhagen", {"Europe/Copenhagen", QT_TR_NOOP("Copenhagen")}},
        {"stockholm", {"Europe/Stockholm", QT_TR_NOOP("Stockholm")}},
        {"oslo", {"Europe/Oslo", QT_TR_NOOP("Oslo")}},
        {"helsinki", {"Europe/Helsinki", QT_TR_NOOP("Helsinki")}},
        {"warsaw", {"Europe/Warsaw", QT_TR_NOOP("Warsaw")}},
        {"athens", {"Europe/Athens", QT_TR_NOOP("Athens")}},
        {"istanbul", {"Europe/Istanbul", QT_TR_NOOP("Istanbul")}},
        {"kyiv", {"Europe/Kyiv", QT_TR_NOOP("Kyiv")}},
        {"kiev", {"Europe/Kyiv", QT_TR_NOOP("Kyiv")}},
        {"moscow", {"Europe/Moscow", QT_TR_NOOP("Moscow")}},
        {"cairo", {"Africa/Cairo", QT_TR_NOOP("Cairo")}},
        {"lagos", {"Africa/Lagos", QT_TR_NOOP("Lagos")}},
        {"nairobi", {"Africa/Nairobi", QT_TR_NOOP("Nairobi")}},
        {"johannesburg", {"Africa/Johannesburg", QT_TR_NOOP("Johannesburg")}},
        {"cape town", {"Africa/Johannesburg", QT_TR_NOOP("Cape Town")}},
        {"dubai", {"Asia/Dubai", QT_TR_NOOP("Dubai")}},
        {"tel aviv", {"Asia/Jerusalem", QT_TR_NOOP("Tel Aviv")}},
        {"jerusalem", {"Asia/Jerusalem", QT_TR_NOOP("Jerusalem")}},
        {"riyadh", {"Asia/Riyadh", QT_TR_NOOP("Riyadh")}},
        {"tehran", {"Asia/Tehran", QT_TR_NOOP("Tehran")}},
        {"karachi", {"Asia/Karachi", QT_TR_NOOP("Karachi")}},
        {"india", {"Asia/Kolkata", QT_TR_NOOP("India")}},
        {"mumbai", {"Asia/Kolkata", QT_TR_NOOP("Mumbai")}},
        {"delhi", {"Asia/Kolkata", QT_TR_NOOP("Delhi")}},
        {"new delhi", {"Asia/Kolkata", QT_TR_NOOP("New Delhi")}},
        {"bangalore", {"Asia/Kolkata", QT_TR_NOOP("Bangalore")}},
        {"bengaluru", {"Asia/Kolkata", QT_TR_NOOP("Bengaluru")}},
        {"kathmandu", {"Asia/Kathmandu", QT_TR_NOOP("Kathmandu")}},
        {"dhaka", {"Asia/Dhaka", QT_TR_NOOP("Dhaka")}},
        {"bangkok", {"Asia/Bangkok", QT_TR_NOOP("Bangkok")}},
        {"jakarta", {"Asia/Jakarta", QT_TR_NOOP("Jakarta")}},
        {"hanoi", {"Asia/Bangkok", QT_TR_NOOP("Hanoi")}},
        {"singapore", {"Asia/Singapore", QT_TR_NOOP("Singapore")}},
        {"kuala lumpur", {"Asia/Kuala_Lumpur", QT_TR_NOOP("Kuala Lumpur")}},
        {"manila", {"Asia/Manila", QT_TR_NOOP("Manila")}},
        {"hong kong", {"Asia/Hong_Kong", QT_TR_NOOP("Hong Kong")}},
        {"shanghai", {"Asia/Shanghai", QT_TR_NOOP("Shanghai")}},
        {"beijing", {"Asia/Shanghai", QT_TR_NOOP("Beijing")}},
        {"china", {"Asia/Shanghai", QT_TR_NOOP("China")}},
        {"taipei", {"Asia/Taipei", QT_TR_NOOP("Taipei")}},
        {"seoul", {"Asia/Seoul", QT_TR_NOOP("Seoul")}},
        {"tokyo", {"Asia/Tokyo", QT_TR_NOOP("Tokyo")}},
        {"japan", {"Asia/Tokyo", QT_TR_NOOP("Japan")}},
        {"osaka", {"Asia/Tokyo", QT_TR_NOOP("Osaka")}},
        {"perth", {"Australia/Perth", QT_TR_NOOP("Perth")}},
        {"adelaide", {"Australia/Adelaide", QT_TR_NOOP("Adelaide")}},
        {"brisbane", {"Australia/Brisbane", QT_TR_NOOP("Brisbane")}},
        {"sydney", {"Australia/Sydney", QT_TR_NOOP("Sydney")}},
        {"melbourne", {"Australia/Melbourne", QT_TR_NOOP("Melbourne")}},
        {"auckland", {"Pacific/Auckland", QT_TR_NOOP("Auckland")}},
        {"new zealand", {"Pacific/Auckland", QT_TR_NOOP("New Zealand")}},
        {"reykjavik", {"Atlantic/Reykjavik", QT_TR_NOOP("Reykjav\u00edk")}},
    };
    return table;
}

// ------------------------------------------------------------------ lexer

struct Token {
    enum Type { Num, Date, Time, Cur, Id, Op };
    Type t = Op;
    double v = 0;
    int base = 0;  // 2, 8 or 16 for 0b, 0o and 0x
    QString s;     // a word, an operator, a currency's code
    int y = 0, mo = 0, d = 0; // a date
    int h = 0, m = 0;         // a time
};

QList<Token> lex(const QString &input) {
    static const QRegularExpression dateToken("^(\\d{4})-(\\d{2})-(\\d{2})(?!\\d)");
    static const QRegularExpression clock12("^(\\d{1,2})(?::(\\d{2}))?\\s*(am|pm|a\\.m\\.|p\\.m\\.)(?![a-z])",
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression clock24("^(\\d{1,2}):(\\d{2})(?![\\d:])");
    static const QRegularExpression hex("^0x([0-9a-f]+)(?![0-9a-z])", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bin("^0b([01]+)(?![0-9a-z])", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression oct("^0o([0-7]+)(?![0-9a-z])", QRegularExpression::CaseInsensitiveOption);
    // 1,000,000 groups digits, except inside a call: max(100,200).
    static const QRegularExpression numberInCall("^(?:\\d+(?:\\.\\d+)?(?:e[+-]?\\d+)?|\\.\\d+(?:e[+-]?\\d+)?)",
                                                 QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression number(
        "^(?:(?:\\d{1,3}(?:,\\d{3})+(?!\\d)|\\d+)(?:\\.\\d+)?(?:e[+-]?\\d+)?|\\.\\d+(?:e[+-]?\\d+)?)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression thousands("^k(?![a-zA-Z])");
    static const QRegularExpression degrees(QStringLiteral(u"^\u00b0\\s*([CF])(?![a-zA-Z])"));
    static const QRegularExpression word(QStringLiteral(
        u"^[A-Za-z\u00b5\u03bc\u03c0\u03c4\u03c6\u03a9\u00c0-\u00d6\u00d8-\u00f6\u00f8-\u00ff_]"
        u"[A-Za-z0-9\u00b5\u03bc\u00c0-\u00d6\u00d8-\u00f6\u00f8-\u00ff_]*(?:'s)?"));

    QList<Token> tokens;
    qsizetype i = 0;
    int depth = 0;
    auto push = [&](Token::Type type, const QString &s, double v = 0) {
        Token token;
        token.t = type;
        token.s = s;
        token.v = v;
        tokens << token;
    };
    // Digits of another base, as many as a double holds.
    auto digits = [](const QString &text, int base) {
        double value = 0;
        for (const QChar c : text)
            value = value * base + QString(c).toInt(nullptr, 16);
        return value;
    };
    while (i < input.size()) {
        const QString rest = input.mid(i);
        const QChar ch = input[i];
        QRegularExpressionMatch m;
        if (ch.isSpace()) {
            ++i;
            continue;
        }
        if ((m = dateToken.match(rest)).hasMatch()) {
            Token token;
            token.t = Token::Date;
            token.y = m.captured(1).toInt();
            token.mo = m.captured(2).toInt() - 1;
            token.d = m.captured(3).toInt();
            tokens << token;
            i += m.capturedLength();
            continue;
        }
        if ((m = clock12.match(rest)).hasMatch()) {
            const int hour = m.captured(1).toInt(), minute = m.captured(2).isEmpty() ? 0 : m.captured(2).toInt();
            const bool pm = m.captured(3).at(0).toLower() == 'p';
            if (hour < 1 || hour > 12 || minute > 59)
                throw Fail();
            Token token;
            token.t = Token::Time;
            token.h = hour % 12 + (pm ? 12 : 0);
            token.m = minute;
            tokens << token;
            i += m.capturedLength();
            continue;
        }
        if ((m = clock24.match(rest)).hasMatch()) {
            if (m.captured(1).toInt() > 23 || m.captured(2).toInt() > 59)
                throw Fail();
            Token token;
            token.t = Token::Time;
            token.h = m.captured(1).toInt();
            token.m = m.captured(2).toInt();
            tokens << token;
            i += m.capturedLength();
            continue;
        }
        bool based = false;
        for (const auto &[pattern, base] : {std::pair{&hex, 16}, std::pair{&bin, 2}, std::pair{&oct, 8}}) {
            if ((m = pattern->match(rest)).hasMatch()) {
                push(Token::Num, QString(), digits(m.captured(1), base));
                tokens.last().base = base;
                i += m.capturedLength();
                based = true;
                break;
            }
        }
        if (based)
            continue;
        if ((m = (depth > 0 ? numberInCall : number).match(rest)).hasMatch()) {
            double v = QString(m.captured()).remove(',').toDouble();
            qsizetype length = m.capturedLength();
            // 5k is 5000, as Soulver reads it.
            if (thousands.match(input.mid(i + length)).hasMatch()) {
                v *= 1000;
                ++length;
            }
            push(Token::Num, QString(), v);
            i += length;
            continue;
        }
        if (const QString code = currencySymbolCode(ch); !code.isEmpty()) {
            push(Token::Cur, code);
            ++i;
            continue;
        }
        if ((m = degrees.match(rest)).hasMatch()) {
            push(Token::Id, QStringLiteral(u"\u00b0") + m.captured(1));
            i += m.capturedLength();
            continue;
        }
        if (ch == QChar(0x00b0)) {
            push(Token::Id, QStringLiteral(u"\u00b0"));
            ++i;
            continue;
        }
        if (rest.startsWith("**")) {
            push(Token::Op, "^");
            i += 2;
            continue;
        }
        if (rest.startsWith("->") || ch == QChar(0x2192)) {
            push(Token::Id, "to");
            i += ch == QChar(0x2192) ? 1 : 2;
            continue;
        }
        if (QStringLiteral("+-*/^%!(),").contains(ch)) {
            if (ch == '(')
                ++depth;
            if (ch == ')')
                --depth;
            push(Token::Op, ch);
            ++i;
            continue;
        }
        if (ch == QChar(0x00d7) || ch == QChar(0x00b7) || ch == QChar(0x22c5)) {
            push(Token::Op, "*");
            ++i;
            continue;
        }
        if (ch == QChar(0x00f7)) {
            push(Token::Op, "/");
            ++i;
            continue;
        }
        if (ch == QChar(0x2212) || ch == QChar(0x2013)) {
            push(Token::Op, "-");
            ++i;
            continue;
        }
        if (ch == QChar(0x00b2) || ch == QChar(0x00b3)) {
            push(Token::Op, ch);
            ++i;
            continue;
        }
        if (ch == QChar(0x221a)) {
            push(Token::Id, "sqrt");
            ++i;
            continue;
        }
        if ((m = word.match(rest)).hasMatch()) {
            push(Token::Id, m.captured());
            i += m.capturedLength();
            continue;
        }
        throw Fail();
    }
    return tokens;
}

// ------------------------------------------------------------------ values

struct Value {
    enum Type { Number, Date };
    Type type = Number;
    double n = 0;
    UnitRef unit;
    bool pct = false;
    double ms = 0;
    bool hasTime = false;
    bool isUnix = false;
    int base = 0; // 2, 8, 10, 16 or Scientific
};

Value num(double n, const UnitRef &unit = {}) {
    Value v;
    v.n = n;
    v.unit = unit;
    return v;
}

Value pct(double fraction) {
    Value v;
    v.n = fraction;
    v.pct = true;
    return v;
}

Value date(double ms, bool hasTime) {
    Value v;
    v.type = Value::Date;
    v.ms = ms;
    v.hasTime = hasTime;
    return v;
}

bool sameDims(const UnitRef &a, const UnitRef &b) { return a->dims == b->dims; }
bool isDims(const UnitRef &u, const Dims &d) { return u && u->dims == d; }

struct Scaled {
    UnitRef unit;
    double scale = 1;
    std::optional<double> scalar = {}; // the units cancelled out
};

struct State {
    int ops = 0;
    QString kind = QStringLiteral("math");
    UnitRef fromUnit;
    UnitRef toUnit;
    bool fromUnix = false;
};

// One evaluation: the settings, the clock and the zone it runs with.
class Calc {
public:
    explicit Calc(const Calculator::Env &env)
        : env(env), zone(env.zone.isValid() ? env.zone : QTimeZone::systemTimeZone()),
          nowMs(env.nowMs ? env.nowMs : QDateTime::currentMSecsSinceEpoch()) {}

    const Calculator::Env &env;
    QTimeZone zone;
    qint64 nowMs;
    bool wantsRates = false;

    // Without rates a currency still works on its own ("$30 + 20%", "$30/h ×
    // 8 h"): the factor cancels. Converting between two needs rates.
    double currencyFactor(const Unit &unit) {
        if (!env.rates)
            return 1;
        if (unit.currency == env.rates->base)
            return 1;
        const double rate = env.rates->perBase.value(unit.currency, 0);
        if (!(rate > 0)) {
            wantsRates = true;
            throw Fail();
        }
        return 1 / rate;
    }

    double unitFactor(const Unit &unit) {
        if (!unit.currency.isEmpty())
            return currencyFactor(unit);
        if (unit.special == Special::Rem)
            return env.remToPx > 0 ? env.remToPx : 16;
        if (unit.special == Special::WorkDay || unit.special == Special::WorkWeek)
            return (env.workHoursPerDay > 0 ? env.workHoursPerDay : 8) * 3600 * (unit.special == Special::WorkWeek ? 5 : 1);
        return unit.factor;
    }

    double toBase(double n, const Unit &unit) { return (n + unit.offset) * unitFactor(unit); }
    double fromBase(double n, const Unit &unit) { return n / unitFactor(unit) - unit.offset; }

    Value convert(const Value &value, const UnitRef &unit) {
        if (!value.unit)
            throw Fail();
        if (value.unit == unit || (!value.unit->currency.isEmpty() && value.unit->currency == unit->currency))
            return num(value.n, unit);
        if (!sameDims(value.unit, unit))
            throw Fail();
        if (unit->dims[C]) {
            wantsRates = true;
            if (!env.rates)
                throw Fail();
        }
        return num(fromBase(toBase(value.n, *value.unit), *unit), unit);
    }

    // A named unit for dims `d`, from the families of the units it came
    // from: "60 mph × 2 h" is miles, "3 m × 4 m" is m².
    UnitRef preferredUnit(const Dims &d, const QList<const Unit *> &from) {
        const Registry &reg = registry();
        QStringList families;
        static const QRegularExpression power(QStringLiteral(u"[\u00b2\u00b323]$"));
        for (const Unit *unit : from) {
            if (!unit->hint.isEmpty())
                families << unit->hint;
            families << QString(unit->sym).remove(power);
        }
        for (const QString &family : families) {
            for (const QString &candidate : {family, family + QStringLiteral(u"\u00b2"), family + QStringLiteral(u"\u00b3")}) {
                const UnitRef unit = reg.units.value(candidate);
                if (unit && unit->dims == d)
                    return unit;
            }
        }
        if (d == dims({{L, 1}}))
            return reg.units.value("m");
        if (d == dims({{M, 1}}))
            return reg.units.value("kg");
        if (d == dims({{T, 1}}))
            return reg.units.value("s");
        if (d == dims({{L, 2}}))
            return reg.units.value(QStringLiteral(u"m\u00b2"));
        if (d == dims({{L, 3}}))
            return reg.units.value(QStringLiteral(u"m\u00b3"));
        if (d == dims({{L, 1}, {T, -1}}))
            return reg.units.value("m/s");
        if (d == dims({{D, 1}}))
            return reg.units.value("B");
        return {};
    }

    // A product or quotient of units, simplified to a named unit when one fits.
    Scaled compound(const Unit &a, const Unit &b, int sign) {
        const Dims d = combine(a.dims, b.dims, sign);
        const double factor = sign > 0 ? unitFactor(a) * unitFactor(b) : unitFactor(a) / unitFactor(b);
        if (isEmpty(d))
            return Scaled{{}, 1, factor};
        const QString sym = a.sym + (sign > 0 ? QStringLiteral(u"\u00b7") : QStringLiteral("/")) + b.sym;
        const Registry &reg = registry();
        UnitRef named = reg.units.value(sym);
        if (!named)
            named = reg.units.value(QString(sym).replace(QChar(0x00b7), QString()));
        if (named && named->dims == d)
            return Scaled{named, factor / unitFactor(*named)};
        const QList<const Unit *> atoms = a.atoms + b.atoms;
        if (const UnitRef preferred = preferredUnit(d, atoms))
            return Scaled{preferred, factor / unitFactor(*preferred)};
        auto unit = std::make_shared<Unit>();
        unit->sym = unit->name = unit->plural = sym;
        unit->dims = d;
        unit->factor = factor;
        unit->atoms = atoms;
        return Scaled{unit, 1};
    }

    Scaled unitPow(const Unit &u, int p) {
        const Dims d = scaled(u.dims, p);
        const double factor = std::pow(unitFactor(u), p);
        if (const UnitRef preferred = preferredUnit(d, u.atoms))
            return Scaled{preferred, factor / unitFactor(*preferred)};
        const QString sup = p == 2 ? QStringLiteral(u"\u00b2") : p == 3 ? QStringLiteral(u"\u00b3") : "^" + QString::number(p);
        auto unit = std::make_shared<Unit>();
        unit->sym = unit->name = unit->plural = u.sym + sup;
        unit->dims = d;
        unit->factor = factor;
        unit->atoms = u.atoms;
        return Scaled{unit, 1};
    }

    bool isDuration(const Value &v) { return v.type == Value::Number && isDims(v.unit, dims({{T, 1}})); }

    // ------------------------------------------------------------- dates

    QDateTime local(double ms) const { return QDateTime::fromMSecsSinceEpoch(qint64(ms), zone); }
    double startOfDay(double ms) const { return double(local(ms).date().startOfDay(zone).toMSecsSinceEpoch()); }
    double today() const { return startOfDay(double(nowMs)); }

    double makeDate(int y, int mo, double d) const {
        if (!isInteger(d))
            throw Fail();
        const QDate day(y, mo + 1, int(d));
        if (!day.isValid())
            throw Fail();
        return double(day.startOfDay(zone).toMSecsSinceEpoch());
    }

    double nextOccurrence(int mo, int d) const {
        const int y = local(today()).date().year();
        const double t = makeDate(y, mo, d);
        return t < today() ? makeDate(y + 1, mo, d) : t;
    }

    Value addDuration(const Value &d, const Value &v, int sign) {
        const Unit &unit = *v.unit;
        // "3 work days from now" would mean business days, which aren't modelled.
        if (unit.special == Special::WorkDay || unit.special == Special::WorkWeek)
            throw Fail();
        const double n = v.n * sign;
        const Registry &reg = registry();
        const bool calendar = v.unit == reg.day || v.unit == reg.week || v.unit == reg.month || v.unit == reg.year;
        // Calendar units move the calendar; the rest are exact seconds.
        if (calendar && isInteger(n) && std::fabs(n) < 1e6) {
            QDateTime t = local(d.ms);
            if (v.unit == reg.day)
                t = t.addDays(qint64(n));
            else if (v.unit == reg.week)
                t = t.addDays(7 * qint64(n));
            else if (v.unit == reg.month)
                t = t.addMonths(int(n));
            else
                t = t.addYears(int(n));
            if (!t.isValid())
                throw Fail();
            return date(double(t.toMSecsSinceEpoch()), d.hasTime);
        }
        const double seconds = toBase(n, unit);
        return date(d.ms + seconds * 1000, d.hasTime || std::fmod(seconds, 86400) != 0);
    }

    // Seconds as the largest whole-ish unit: "3 days", "2.5 hours".
    Value autoDuration(double seconds) {
        const Registry &reg = registry();
        for (const UnitRef &unit : {reg.year, reg.day, reg.hour, reg.minute, reg.second})
            if (std::fabs(seconds) >= unit->factor)
                return num(seconds / unit->factor, unit);
        return num(seconds, reg.second);
    }

    // ------------------------------------------------------ arithmetic

    Value add(const Value &a, const Value &b, int sign, State &state) {
        state.ops++;
        if (a.type == Value::Date && isDuration(b)) {
            state.kind = "date";
            return addDuration(a, b, sign);
        }
        if (sign > 0 && isDuration(a) && b.type == Value::Date) {
            state.kind = "date";
            return addDuration(b, a, 1);
        }
        if (a.type == Value::Date && b.type == Value::Date && sign < 0) {
            state.kind = "date";
            const double days = (startOfDay(a.ms) - startOfDay(b.ms)) / 864e5;
            if (!a.hasTime && !b.hasTime)
                return num(jsRound(days), registry().day);
            return autoDuration((a.ms - b.ms) / 1000);
        }
        if (a.type != Value::Number || b.type != Value::Number)
            throw Fail();
        if (b.pct && !a.pct) {
            state.kind = "percentage";
            return num(a.n * (1 + sign * b.n), a.unit);
        }
        if (a.pct && b.pct)
            return pct(a.n + sign * b.n);
        if (a.pct || b.pct)
            throw Fail();
        if (a.unit && b.unit) {
            if (!sameDims(a.unit, b.unit))
                throw Fail();
            return num(a.n + sign * convert(b, a.unit).n, a.unit);
        }
        return num(a.n + sign * b.n, a.unit ? a.unit : b.unit);
    }

    Value multiply(const Value &a, const Value &b, bool divide, State &state) {
        state.ops++;
        if (a.type != Value::Number || b.type != Value::Number)
            throw Fail();
        if (b.pct && !a.pct) {
            state.kind = "percentage";
            return num(divide ? a.n / b.n : a.n * b.n, a.unit);
        }
        if (a.pct && !b.pct && !divide) {
            state.kind = "percentage";
            return num(a.n * b.n, b.unit);
        }
        const double n = divide ? a.n / b.n : a.n * b.n;
        if (a.pct && b.pct)
            return pct(n);
        if (a.unit && b.unit) {
            if (a.unit->offset || b.unit->offset)
                throw Fail();
            const Scaled c = compound(*a.unit, *b.unit, divide ? -1 : 1);
            return c.scalar ? num(n * *c.scalar) : num(n * c.scale, c.unit);
        }
        if (b.unit && divide) {
            Unit one;
            one.sym = "1";
            one.factor = 1;
            const Scaled inverse = compound(one, *b.unit, -1);
            return inverse.scalar ? num(n * *inverse.scalar) : num(n * inverse.scale, inverse.unit);
        }
        return num(n, a.unit ? a.unit : b.unit);
    }

    Value power(const Value &a, const Value &b, State &state) {
        state.ops++;
        if (a.type != Value::Number || b.type != Value::Number || b.unit || b.pct)
            throw Fail();
        if (a.unit) {
            if (!isInteger(b.n) || a.unit->offset || std::fabs(b.n) > 64)
                throw Fail();
            const Scaled p = unitPow(*a.unit, int(b.n));
            return num(std::pow(a.n, b.n) * p.scale, p.unit);
        }
        return num(std::pow(a.n, b.n));
    }

    Value factorial(const Value &v, State &state) {
        state.ops++;
        if (v.type != Value::Number || v.unit || v.pct || v.n < 0 || !isInteger(v.n) || v.n > 170)
            throw Fail();
        double r = 1;
        for (int i = 2; i <= int(v.n); ++i)
            r *= i;
        return num(r);
    }

    Value callFunction(const QString &name, const QList<Value> &args, State &state) {
        state.ops++;
        const Function fn = functions().value(name);
        for (const Value &value : args)
            if (value.type != Value::Number)
                throw Fail();
        if (trig.contains(name)) {
            const Value &a = args.value(0);
            const double rad = a.unit ? (isDims(a.unit, dims({{A, 1}})) ? toBase(a.n, *a.unit) : std::nan("")) : a.n;
            return num(fn({rad}));
        }
        if (inverseTrig.contains(name))
            return num(fn({args.value(0).n}), registry().radian);
        if (unitPreserving.contains(name) && !args.isEmpty() && args[0].unit) {
            const UnitRef unit = args[0].unit;
            QList<double> ns;
            for (int i = 0; i < args.size(); ++i)
                ns << (i > 0 && name == "round" ? args[i].n : args[i].unit ? convert(args[i], unit).n : args[i].n);
            return num(fn(ns), unit);
        }
        QList<double> ns;
        for (const Value &value : args) {
            if (value.unit)
                throw Fail();
            ns << value.n;
        }
        return num(fn(ns));
    }

    Value fromUnix(double n) {
        if (!isInteger(n))
            throw Fail();
        return date(std::fabs(n) >= 1e11 ? n : n * 1000, true);
    }

    Value unixValue(double ms) {
        Value v = num(std::floor(ms / 1000));
        v.isUnix = true;
        return v;
    }
};

// ----------------------------------------------------------------- parser

class Parser {
public:
    Parser(Calc &calc, const QList<Token> &tokens) : c(calc), tokens(tokens) {}

    State state;

    Value parseStatement() {
        if (const auto special = parseDurationBetween())
            return *special;
        Value value = parseExpr();
        // "50 as a % of 200", "50 is what % of 200"
        if ((isWord("as") || isWord("is")) && value.type == Value::Number) {
            const int save = i;
            ++i;
            if (isWord("a") || isWord("what"))
                ++i;
            if ((isOp("%") || isWord("percent")) && isWord("of", 1)) {
                i += 2;
                const Value whole = parseExpr();
                if (whole.type != Value::Number || whole.pct)
                    throw Fail();
                const double part = value.unit && whole.unit ? c.convert(value, whole.unit).n : value.n;
                state.ops++;
                state.kind = "percentage";
                value = pct(part / whole.n);
            } else {
                i = save;
            }
        }
        if (!atEnd() && peek()->t == Token::Id && convertWords.contains(peek()->s.toLower())) {
            ++i;
            value = parseTarget(value);
        }
        if (!atEnd())
            throw Fail();
        return value;
    }

private:
    struct Match {
        UnitRef unit;
        int len = 0;
        double scale = 1;
    };

    Calc &c;
    const QList<Token> &tokens;
    int i = 0;

    const Token *peek(int k = 0) const {
        const int at = i + k;
        return at >= 0 && at < tokens.size() ? &tokens[at] : nullptr;
    }
    const Token *next() {
        const Token *t = peek();
        ++i;
        return t;
    }
    bool atEnd() const { return i >= tokens.size(); }
    bool isOp(const QString &v, int k = 0) const {
        const Token *t = peek(k);
        return t && t->t == Token::Op && t->s == v;
    }
    bool isWord(const QString &w, int k = 0) const {
        const Token *t = peek(k);
        return t && t->t == Token::Id && t->s.toLower() == w;
    }
    bool isType(Token::Type type, int k = 0) const {
        const Token *t = peek(k);
        return t && t->t == type;
    }
    void expectOp(const QString &v) {
        if (!isOp(v))
            throw Fail();
        ++i;
    }

    // "unix", "unix time", "unix timestamp", "timestamp", "epoch" at the
    // cursor: how many tokens it spans, or 0.
    int unixWords() const {
        if (isWord("unix"))
            return isWord("time", 1) || isWord("timestamp", 1) ? 2 : 1;
        return isWord("timestamp") || isWord("epoch") ? 1 : 0;
    }

    // The longest unit at the cursor: names of several words, "sq ft".
    std::optional<Match> matchUnit(bool afterNumber) {
        const Registry &reg = registry();
        const Token *t = peek();
        if (!t)
            return std::nullopt;
        if (t->t == Token::Cur)
            return Match{reg.units.value(t->s), 1};
        if (t->t != Token::Id)
            return std::nullopt;
        static const QRegularExpression squared("^(sq|square|cubic)\\s+(.+)$");
        static const QRegularExpression threeLetters("^[a-z]{3}$");
        for (int n = 3; n >= 1; --n) {
            QStringList words;
            for (int k = 0; k < n; ++k) {
                const Token *w = peek(k);
                if (!w || w->t != Token::Id)
                    break;
                words << w->s;
            }
            if (words.size() < n)
                continue;
            const QString phrase = words.join(' ');
            const QString lower = phrase.toLower();
            UnitRef unit;
            double scale = 1;
            if (n == 1) {
                unit = reg.units.value(phrase);
                if (!unit)
                    unit = reg.names.value(lower);
                // Lowercase c and f only read as temperatures after a number.
                if (!unit && afterNumber && (phrase == "c" || phrase == "f"))
                    unit = reg.units.value(phrase.toUpper());
                if (!unit && threeLetters.match(phrase).hasMatch()) {
                    const UnitRef code = reg.units.value(phrase.toUpper());
                    if (code && !code->currency.isEmpty())
                        unit = code;
                }
                if (unit && !afterNumber && reg.numberOnly.contains(phrase))
                    unit = {};
            } else {
                unit = reg.names.value(lower);
                if (!unit)
                    unit = reg.units.value(phrase);
                const QRegularExpressionMatch sq = squared.match(lower);
                if (!unit && sq.hasMatch()) {
                    UnitRef base = reg.units.value(words.mid(1).join(' '));
                    if (!base)
                        base = reg.names.value(sq.captured(2));
                    if (base && base->dims == dims({{L, 1}})) {
                        const Scaled p = c.unitPow(*base, sq.captured(1) == "cubic" ? 3 : 2);
                        unit = p.unit;
                        scale = p.scale;
                    }
                }
            }
            if (unit)
                return Match{unit, n, scale};
        }
        return std::nullopt;
    }

    // A unit expression: atom ( / atom | per atom | ^int | ² )*
    std::optional<Scaled> parseUnit(bool afterNumber) {
        const auto m = matchUnit(afterNumber);
        if (!m)
            return std::nullopt;
        i += m->len;
        return continueUnit(m->unit, m->scale);
    }

    Scaled continueUnit(UnitRef unit, double scale) {
        for (;;) {
            if ((isOp("/") || isWord("per")) && isType(Token::Id, 1)) {
                const int save = i;
                ++i;
                const auto den = matchUnit(true);
                if (!den) {
                    i = save;
                    break;
                }
                i += den->len;
                const Scaled q = c.compound(*unit, *den->unit, -1);
                if (q.scalar)
                    throw Fail();
                unit = q.unit;
                scale *= q.scale / den->scale;
            } else if (isOp("^") && isType(Token::Num, 1)) {
                ++i;
                const double p = next()->v;
                if (!isInteger(p) || std::fabs(p) > 64)
                    throw Fail();
                const Scaled q = c.unitPow(*unit, int(p));
                unit = q.unit;
                scale *= q.scale;
            } else if (isOp(QStringLiteral(u"\u00b2")) || isOp(QStringLiteral(u"\u00b3"))) {
                const Scaled q = c.unitPow(*unit, next()->s == QStringLiteral(u"\u00b2") ? 2 : 3);
                unit = q.unit;
                scale *= q.scale;
            } else {
                break;
            }
        }
        return Scaled{unit, scale};
    }

    // "days until christmas", "how many weeks since 2020-01-01"
    std::optional<Value> parseDurationBetween() {
        const int start = i;
        if (isWord("how") && isWord("many", 1))
            i += 2;
        const auto m = matchUnit(false);
        if (!m || m->unit->dims != dims({{T, 1}})) {
            i = start;
            return std::nullopt;
        }
        const Token *dir = peek(m->len);
        const QString word = dir && dir->t == Token::Id ? dir->s.toLower() : QString();
        if (word != "until" && word != "till" && word != "since" && word != "before") {
            i = start;
            return std::nullopt;
        }
        i += m->len + 1;
        const Value target = parseExpr();
        if (target.type != Value::Date)
            throw Fail();
        const Unit &unit = *m->unit;
        const bool calendar = !target.hasTime && unit.factor >= 86400;
        const double from = calendar ? c.today() : double(c.nowMs);
        double seconds = (word == "since" ? from - target.ms : target.ms - from) / 1000;
        if (calendar)
            seconds = jsRound(seconds / 86400) * 86400; // days with a clock change are 23 or 25 hours
        state.ops++;
        state.kind = "date";
        if (!atEnd())
            throw Fail();
        return num(seconds / unit.factor, m->unit);
    }

    Value parseTarget(Value value) {
        state.ops++;
        const Token *t = peek();
        if (!t)
            throw Fail();
        const bool last = tokens.size() == i + 1;
        if (t->t == Token::Id && baseNamed(t->s.toLower()) && last) {
            ++i;
            if (value.type != Value::Number || value.unit || value.pct)
                throw Fail();
            const int base = baseNamed(t->s.toLower());
            value = num(value.n);
            value.base = base;
            state.kind = "base";
            return value;
        }
        const int unixLength = unixWords();
        if (unixLength && tokens.size() == i + unixLength) {
            i += unixLength;
            if (value.type != Value::Date)
                throw Fail();
            state.kind = "unix";
            return c.unixValue(value.ms);
        }
        if (t->t == Token::Id && t->s.toLower() == "date" && last) {
            ++i;
            if (value.type != Value::Number || value.unit || value.pct)
                throw Fail();
            state.fromUnix = true;
            return c.fromUnix(value.n);
        }
        if ((t->t == Token::Op && t->s == "%") || (t->t == Token::Id && t->s.toLower() == "percent")) {
            ++i;
            if (value.type != Value::Number || value.unit)
                throw Fail();
            state.kind = "percentage";
            return pct(value.n);
        }
        const auto u = parseUnit(true);
        if (!u || value.type != Value::Number)
            throw Fail();
        state.kind = !u->unit->currency.isEmpty() ? "currency" : "conversion";
        state.fromUnit = value.unit;
        state.toUnit = u->unit;
        return c.convert(value, u->unit);
    }

    Value parseExpr() {
        Value left = parseMul();
        for (;;) {
            if (isOp("+") || isOp("-")) {
                const int sign = next()->s == "+" ? 1 : -1;
                left = c.add(left, parseMul(), sign, state);
            } else if (isWord("ago") && c.isDuration(left)) {
                ++i;
                state.kind = "date";
                left = c.addDuration(date(double(c.nowMs), true), left, -1);
                state.ops++;
            } else if (isWord("from") && isWord("now", 1) && c.isDuration(left)) {
                i += 2;
                state.kind = "date";
                left = c.addDuration(date(double(c.nowMs), true), left, 1);
                state.ops++;
            } else if ((isWord("after") || isWord("before") || isWord("from")) && c.isDuration(left)) {
                const int dir = next()->s.toLower() == "before" ? -1 : 1;
                const Value base = parseMul();
                if (base.type != Value::Date)
                    throw Fail();
                state.kind = "date";
                left = c.addDuration(base, left, dir);
                state.ops++;
            } else {
                return left;
            }
        }
    }

    Value parseMul() {
        Value left = parseUnary();
        for (;;) {
            const Token *t = peek();
            if (!t)
                return left;
            if (t->t == Token::Op && (t->s == "*" || t->s == "/")) {
                ++i;
                left = c.multiply(left, parseUnary(), t->s == "/", state);
            } else if ((t->t == Token::Op && t->s == "%") || (t->t == Token::Id && t->s.toLower() == "mod")) {
                ++i;
                const Value r = parseUnary();
                if (left.type != Value::Number || r.type != Value::Number)
                    throw Fail();
                state.ops++;
                const double rn = left.unit && r.unit ? c.convert(r, left.unit).n : r.n;
                left = num(std::fmod(std::fmod(left.n, rn) + rn, rn), left.unit);
            } else if (t->t == Token::Id && left.type == Value::Number && left.pct
                       && (t->s.toLower() == "of" || t->s.toLower() == "off" || t->s.toLower() == "on")) {
                ++i;
                const QString w = t->s.toLower();
                const Value whole = parseUnary();
                if (whole.type != Value::Number)
                    throw Fail();
                state.ops++;
                state.kind = "percentage";
                left = num(w == "of" ? whole.n * left.n : whole.n * (w == "off" ? 1 - left.n : 1 + left.n), whole.unit);
            } else if (left.type == Value::Number && !left.unit && !left.pct
                       && ((t->t == Token::Op && t->s == "(")
                           || (t->t == Token::Id
                               && (constants().contains(t->s.toLower()) || functions().contains(t->s.toLower()))))) {
                left = c.multiply(left, parseUnary(), false, state); // 2pi, 3(4+5), 2 sqrt 9
            } else {
                return left;
            }
        }
    }

    Value parseUnary() {
        if (isOp("-")) {
            ++i;
            const Value v = parseUnary();
            if (v.type != Value::Number)
                throw Fail();
            Value out = num(-v.n, v.unit);
            out.pct = v.pct;
            return out;
        }
        if (isOp("+")) {
            ++i;
            return parseUnary();
        }
        return parsePower();
    }

    Value parsePower() {
        const Value base = parsePostfix();
        if (isOp("^")) {
            ++i;
            return c.power(base, parseUnary(), state);
        }
        return base;
    }

    Value parsePostfix() {
        Value v = parsePrimary();
        for (;;) {
            if (isOp("!")) {
                ++i;
                v = c.factorial(v, state);
            } else if (isOp(QStringLiteral(u"\u00b2")) || isOp(QStringLiteral(u"\u00b3"))) {
                v = c.power(v, num(next()->s == QStringLiteral(u"\u00b2") ? 2 : 3), state);
            } else if (isOp("%") && !startsOperand(1)) {
                ++i;
                if (v.type != Value::Number || v.unit || v.pct)
                    throw Fail();
                v = pct(v.n / 100);
            } else {
                return v;
            }
        }
    }

    // Whether the token at `k` can start an operand ("10 % 3" is a modulo).
    bool startsOperand(int k) const {
        const Token *t = peek(k);
        if (!t)
            return false;
        if (t->t == Token::Num || t->t == Token::Cur)
            return true;
        if (t->t == Token::Op)
            return t->s == "(";
        if (t->t != Token::Id)
            return false;
        const QString w = t->s.toLower();
        return constants().contains(w) || functions().contains(w);
    }

    Value parsePrimary() {
        const Token *t = next();
        if (!t)
            throw Fail();

        if (t->t == Token::Num) {
            if (t->base && t->base != 10)
                state.ops++; // 0xff reads as 255
            // "25 dec", "25 december 2026"
            const int mi = isType(Token::Id) ? monthIndex(peek()->s) : -1;
            if (mi >= 0 && isInteger(t->v) && t->v >= 1 && t->v <= 31) {
                ++i;
                const bool hasYear = isType(Token::Num) && peek()->v >= 1000;
                const int y = hasYear ? int(next()->v) : c.local(c.today()).date().year();
                return date(c.makeDate(y, mi, t->v), false);
            }
            // "in" after a number is inches unless a conversion target follows.
            if (isWord("in") && (isType(Token::Id, 1) || isType(Token::Cur, 1)) && !isWord("in", 1) && !isWord("to", 1))
                return num(t->v);
            const auto u = parseUnit(true);
            if (!u)
                return num(t->v);
            Value quantity = num(t->v * u->scale, u->unit);
            // "5 ft 3 in", "1 h 30 min": adjacent quantities of one dimension add up.
            while (isType(Token::Num) && !peek()->base && !quantity.unit->offset && quantity.unit->currency.isEmpty()) {
                const int save = i;
                const Token *part = next();
                const auto pu = parseUnit(true);
                if (!pu || pu->unit->offset || !pu->unit->currency.isEmpty() || !sameDims(pu->unit, quantity.unit)) {
                    i = save;
                    break;
                }
                quantity = c.add(quantity, num(part->v * pu->scale, pu->unit), 1, state);
            }
            return quantity;
        }

        if (t->t == Token::Cur) {
            const Value amount = parsePostfix();
            if (amount.type != Value::Number || amount.unit || amount.pct)
                throw Fail();
            const Scaled per = continueUnit(registry().units.value(t->s), 1); // "$30/h"
            return num(amount.n * per.scale, per.unit);
        }

        if (t->t == Token::Op && t->s == "(") {
            const Value inner = parseExpr();
            expectOp(")");
            // "(2 + 3) kg"
            const auto pu = parseUnit(true);
            if (pu && inner.type == Value::Number && !inner.unit)
                return num(inner.n * pu->scale, pu->unit);
            if (pu)
                throw Fail();
            return inner;
        }

        if (t->t == Token::Date)
            return date(c.makeDate(t->y, t->mo, t->d), false);
        if (t->t == Token::Time) {
            const QDateTime at(c.local(c.today()).date(), QTime(t->h, t->m), c.zone);
            return date(double(at.toMSecsSinceEpoch()), true);
        }

        if (t->t == Token::Id) {
            const QString w = t->s.toLower();
            if (functions().contains(w)) {
                QList<Value> args;
                if (isOp("(")) {
                    ++i;
                    args << parseExpr();
                    while (isOp(",")) {
                        ++i;
                        args << parseExpr();
                    }
                    expectOp(")");
                } else {
                    args << parsePower();
                }
                return c.callFunction(w, args, state);
            }
            if (constants().contains(t->s) || (constants().contains(w) && w != "e")) {
                if (w != "e")
                    state.ops++;
                return num(constants().contains(t->s) ? constants().value(t->s) : constants().value(w));
            }
            // "unix 1700000000", "timestamp 1700000000"; "unix time" and
            // "unix now" are the current one. A bare "unix" is a word.
            --i;
            const int unixLength = unixWords();
            ++i;
            if (unixLength) {
                i += unixLength - 1;
                if (isType(Token::Num) && !peek()->base) {
                    state.ops++;
                    state.fromUnix = true;
                    return c.fromUnix(next()->v);
                }
                if (w == "unix" && (unixLength == 2 || isWord("now"))) {
                    if (isWord("now"))
                        ++i;
                    state.ops++;
                    state.kind = "unix";
                    return c.unixValue(double(c.nowMs));
                }
                i -= unixLength - 1;
            }
            const Registry &reg = registry();
            if (w == "now")
                return date(double(c.nowMs), true);
            if (w == "today")
                return date(c.today(), false);
            if (w == "tomorrow" || w == "yesterday")
                return date(c.addDuration(date(c.today(), false), num(1, reg.day), w == "tomorrow" ? 1 : -1).ms, false);
            if (w == "noon" || w == "midnight") {
                const QDateTime at(c.local(c.today()).date(), QTime(w == "noon" ? 12 : 0, 0), c.zone);
                return date(double(at.toMSecsSinceEpoch()), true);
            }
            // Holidays, the longest name first.
            for (int n = 3; n >= 1; --n) {
                QStringList words{t->s};
                for (int k = 0; k < n - 1 && isType(Token::Id, k); ++k)
                    words << peek(k)->s;
                const auto holiday = holidays().constFind(words.join(' ').toLower());
                if (words.size() == n && holiday != holidays().constEnd()) {
                    i += n - 1;
                    return date(c.nextOccurrence(holiday->first, holiday->second), false);
                }
            }
            // "dec 25", "december 25 2026", "dec 25, 2026"
            const int month = monthIndex(t->s);
            if (month >= 0 && isType(Token::Num)) {
                const double day = next()->v;
                if (isOp(",") && isType(Token::Num, 1))
                    ++i;
                const bool hasYear = isType(Token::Num) && peek()->v >= 1000;
                const int y = hasYear ? int(next()->v) : c.local(c.today()).date().year();
                return date(c.makeDate(y, month, day), false);
            }
            // "friday", "next friday", "last friday"
            const QString rel = w == "next" || w == "last" || w == "this" ? w : QString();
            const int wd = weekdayIndex(!rel.isEmpty() ? (isType(Token::Id) ? peek()->s : QString()) : t->s);
            if (wd >= 0) {
                if (!rel.isEmpty())
                    ++i;
                const QDate base = c.local(c.today()).date();
                int delta = (wd - base.dayOfWeek() % 7 + 7) % 7;
                if (rel == "next" && delta == 0)
                    delta = 7;
                if (rel == "last")
                    delta = delta == 0 ? -7 : delta - 7;
                return date(double(base.addDays(delta).startOfDay(c.zone).toMSecsSinceEpoch()), false);
            }
            // A unit alone is one of it: "kg to lb", "mile in km".
            --i;
            if (const auto lone = parseUnit(false))
                return num(lone->scale, lone->unit);
            ++i;
        }
        throw Fail();
    }
};

// ------------------------------------------------------------- formatting

// "1e+21" as JavaScript writes it: "1e21".
QString exponential(double x) {
    QString s = QString::number(x, 'e', QLocale::FloatingPointShortest);
    static const QRegularExpression exponent("e([+-])0*(\\d)");
    s.replace(exponent, "e\\1\\2");
    return s.replace("e+", "e");
}

// At most 12 significant digits, without rounding noise: 0.1 + 0.2 is 0.3.
QString trimNumber(double x) {
    if (x == 0)
        return "0";
    if (isInteger(x) && std::fabs(x) < 1e15)
        return QString::number(x, 'f', 0);
    const double r = QString::number(x, 'g', 12).toDouble();
    const double a = std::fabs(r);
    if (a >= 1e15 || a < 1e-9)
        return exponential(r);
    return QString::number(r, 'f', QLocale::FloatingPointShortest);
}

// A measured quantity: 4 decimals, or 4 significant digits below 1.
QString trimMeasure(double x) {
    if (std::fabs(x) >= 1 || x == 0)
        return trimNumber(jsRound(x * 1e4) / 1e4);
    return trimNumber(QString::number(x, 'g', 4).toDouble());
}

// A plain number ("-1234.5") as the language writes it: "-1,234.5".
QString group(const QString &plain) {
    const QLocale locale;
    QString s = plain;
    const bool negative = s.startsWith('-');
    if (negative)
        s.remove(0, 1);
    if (s.contains('e'))
        return plain;
    const QString whole = s.section('.', 0, 0), fraction = s.section('.', 1);
    QString out;
    for (qsizetype k = 0; k < whole.size(); ++k) {
        if (k > 0 && (whole.size() - k) % 3 == 0)
            out += locale.groupSeparator();
        out += whole[k];
    }
    if (!fraction.isEmpty())
        out += locale.decimalPoint() + fraction;
    return negative ? locale.negativeSign() + out : out;
}

QString fixed(double x, int decimals) {
    const double factor = std::pow(10, decimals);
    QString s = QString::number(jsRound(x * factor) / factor, 'f', decimals);
    static const QRegularExpression negativeZero("^-0(\\.0+)?$");
    if (negativeZero.match(s).hasMatch())
        s.remove(0, 1);
    return s;
}

int countFor(double n) { return std::fabs(n) == 1 ? 1 : 2; }

QString caption(const Unit &unit, int count) {
    if (unit.caption)
        return translated(unit.caption, count);
    return unit.currency.isEmpty() && !unit.atoms.contains(&unit) ? unit.sym : titleCase(count == 1 ? unit.name : unit.plural);
}

QString currencyName(const QString &code) {
    const Currency *c = currency(code);
    return (c ? translated(c->caption) : code) + " (" + code + ")";
}

struct Shown {
    QString display;
    QString copy;
    QString caption;
};

const char *const englishOnes[] = {"zero",    "one",     "two",       "three",    "four",    "five",    "six",
                                   "seven",   "eight",   "nine",      "ten",      "eleven",  "twelve",  "thirteen",
                                   "fourteen", "fifteen", "sixteen",  "seventeen", "eighteen", "nineteen"};
const char *const englishTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

QString englishBelow1000(int n) {
    QStringList out;
    if (n >= 100) {
        out << QString::fromLatin1(englishOnes[n / 100]) + " hundred";
        n %= 100;
    }
    if (n >= 20)
        out << QString::fromLatin1(englishTens[n / 10]) + (n % 10 ? "-" + QString::fromLatin1(englishOnes[n % 10]) : QString());
    else if (n > 0)
        out << QString::fromLatin1(englishOnes[n]);
    return out.join(' ');
}

QString englishWords(qint64 n) {
    if (n == 0)
        return "Zero";
    static const char *const scales[] = {"", "thousand", "million", "billion", "trillion"};
    QStringList parts;
    qint64 a = n < 0 ? -n : n;
    for (int s = 0; a > 0; ++s) {
        const int chunk = int(a % 1000);
        if (chunk)
            parts.prepend(englishBelow1000(chunk) + (*scales[s] ? " " + QString::fromLatin1(scales[s]) : QString()));
        a /= 1000;
    }
    return titleCase((n < 0 ? "minus " : "") + parts.join(' '));
}

QString germanBelow1000(int n, bool last) {
    static const char16_t *const ones[] = {u"",        u"eins",     u"zwei",     u"drei",         u"vier",
                                           u"f\u00fcnf", u"sechs",  u"sieben",   u"acht",         u"neun",
                                           u"zehn",    u"elf",      u"zw\u00f6lf", u"dreizehn",   u"vierzehn",
                                           u"f\u00fcnfzehn", u"sechzehn", u"siebzehn", u"achtzehn", u"neunzehn"};
    static const char16_t *const tens[] = {u"",         u"",        u"zwanzig",  u"drei\u00dfig", u"vierzig",
                                           u"f\u00fcnfzig", u"sechzig", u"siebzig", u"achtzig",    u"neunzig"};
    auto one = [](int k) { return k == 1 ? QStringLiteral("ein") : QString::fromUtf16(ones[k]); };
    QString out;
    if (n >= 100) {
        out += one(n / 100) + "hundert";
        n %= 100;
    }
    if (n == 1)
        out += last ? "eins" : "ein";
    else if (n > 0 && n < 20)
        out += QString::fromUtf16(ones[n]);
    else if (n >= 20)
        out += (n % 10 ? one(n % 10) + "und" : QString()) + QString::fromUtf16(tens[n / 10]);
    return out;
}

QString germanWords(qint64 n) {
    if (n == 0)
        return "Null";
    struct Scale {
        qint64 size;
        const char *one;
        const char *many;
    };
    static const Scale scales[] = {{1000000000000LL, "eine Billion", "Billionen"},
                                   {1000000000LL, "eine Milliarde", "Milliarden"},
                                   {1000000LL, "eine Million", "Millionen"}};
    qint64 a = n < 0 ? -n : n;
    QStringList parts;
    for (const Scale &scale : scales) {
        const int chunk = int(a / scale.size);
        a %= scale.size;
        if (chunk)
            parts << (chunk == 1 ? QString::fromLatin1(scale.one) : germanBelow1000(chunk, true) + " " + QString::fromLatin1(scale.many));
    }
    QString small;
    if (const int thousands = int(a / 1000))
        small += germanBelow1000(thousands, false) + "tausend";
    small += germanBelow1000(int(a % 1000), true);
    if (!small.isEmpty())
        parts << small;
    QString out = (n < 0 ? "minus " : "") + parts.join(' ');
    out[0] = out[0].toUpper();
    return out;
}

QString danishBelow100(int n) {
    static const char16_t *const ones[] = {u"",       u"en",      u"to",     u"tre",     u"fire",
                                           u"fem",    u"seks",    u"syv",    u"otte",    u"ni",
                                           u"ti",     u"elleve",  u"tolv",   u"tretten", u"fjorten",
                                           u"femten", u"seksten", u"sytten", u"atten",   u"nitten"};
    static const char16_t *const tens[] = {u"", u"", u"tyve", u"tredive", u"fyrre", u"halvtreds", u"tres",
                                           u"halvfjerds", u"firs", u"halvfems"};
    if (n < 20)
        return QString::fromUtf16(ones[n]);
    return (n % 10 ? QString::fromUtf16(ones[n % 10]) + "og" : QString()) + QString::fromUtf16(tens[n / 10]);
}

QString danishBelow1000(int n) {
    QStringList parts;
    if (n >= 100)
        parts << (n / 100 == 1 ? QStringLiteral("et") : danishBelow100(n / 100)) + " hundrede";
    if (n % 100)
        parts << (n >= 100 ? "og " : "") + danishBelow100(n % 100);
    return parts.join(' ');
}

QString danishWords(qint64 n) {
    if (n == 0)
        return "Nul";
    struct Scale {
        qint64 size;
        const char *one;
        const char *many;
    };
    static const Scale scales[] = {{1000000000000LL, "en billion", "billioner"},
                                   {1000000000LL, "en milliard", "milliarder"},
                                   {1000000LL, "en million", "millioner"},
                                   {1000LL, "et tusind", "tusind"}};
    qint64 a = n < 0 ? -n : n;
    QStringList parts;
    for (const Scale &scale : scales) {
        const int chunk = int(a / scale.size);
        a %= scale.size;
        if (chunk)
            parts << (chunk == 1 ? QString::fromLatin1(scale.one) : danishBelow1000(chunk) + " " + QString::fromLatin1(scale.many));
    }
    if (a)
        parts << (!parts.isEmpty() && a < 100 ? "og " : "") + danishBelow1000(int(a));
    QString out = (n < 0 ? "minus " : "") + parts.join(' ');
    out[0] = out[0].toUpper();
    return out;
}

class Presenter {
public:
    explicit Presenter(Calc &calc) : c(calc) {}

    QString clock(const QTime &time) const {
        return QLocale().toString(time, c.env.hour12 ? QStringLiteral("h:mm AP") : QStringLiteral("HH:mm"));
    }

    QString dateText(double ms, bool hasTime) const {
        const QDateTime t = c.local(ms);
        const QString day = QLocale().toString(t.date(), Text::tr("dddd, d MMMM yyyy"));
        return hasTime ? Text::tr("%1 at %2").arg(day, clock(t.time())) : day;
    }

    QString relativeDays(double ms) const {
        const int days = int(jsRound((c.startOfDay(ms) - c.today()) / 864e5));
        if (days == 0)
            return Text::tr("Today");
        if (days == 1)
            return Text::tr("Tomorrow");
        if (days == -1)
            return Text::tr("Yesterday");
        return days > 0 ? Text::tr("In %Ln days", nullptr, days) : Text::tr("%Ln days ago", nullptr, -days);
    }

    Shown present(const Value &v) const {
        if (v.type == Value::Date) {
            const QString text = dateText(v.ms, v.hasTime);
            return {text, text, relativeDays(v.ms)};
        }
        if (v.isUnix) {
            const QString stamp = QString::number(v.n, 'f', 0);
            return {stamp, stamp, Text::tr("Unix Timestamp")};
        }
        if (v.base == Scientific) {
            const QString e = exponential(v.n);
            return {e, e, Text::tr("Scientific Notation")};
        }
        if (v.base) {
            if (!isInteger(v.n) || std::fabs(v.n) > 9007199254740991.0)
                throw Fail();
            const QString prefix = v.base == 16 ? "0x" : v.base == 2 ? "0b" : v.base == 8 ? "0o" : "";
            const QString digits = QString::number(qulonglong(std::fabs(v.n)), v.base).toUpper();
            const QString out = (v.n < 0 ? "-" : "") + prefix + digits;
            const QString name = v.base == 16  ? Text::tr("Hexadecimal")
                                 : v.base == 2 ? Text::tr("Binary")
                                 : v.base == 8 ? Text::tr("Octal")
                                               : Text::tr("Decimal");
            return {out, out, name};
        }
        if (v.pct) {
            const QString p = trimNumber(v.n * 100);
            return {group(p) + "%", p + "%", Text::tr("Percent")};
        }
        if (v.unit && !v.unit->currency.isEmpty()) {
            const Currency *cur = currency(v.unit->currency);
            const QString amount = fixed(v.n, cur ? cur->decimals : 2);
            const bool negative = amount.startsWith('-');
            const QString digits = negative ? amount.mid(1) : amount;
            const QString symbol = cur ? QString::fromUtf16(cur->symbol) : QString();
            const QString code = v.unit->currency;
            const QString display = !symbol.isEmpty() ? (negative ? "-" : "") + symbol + group(digits) : group(amount) + " " + code;
            const QString copy = !symbol.isEmpty() ? (negative ? "-" : "") + symbol + digits : amount + " " + code;
            return {display, copy, currencyName(code)};
        }
        const QString n = v.unit ? trimMeasure(v.n) : trimNumber(v.n);
        if (v.unit) {
            const Unit &unit = *v.unit;
            const int count = countFor(v.n);
            const QString english = unit.longForm ? (count == 1 ? unit.name : unit.plural) : unit.sym;
            const QString shown = unit.longForm && unit.words ? translated(unit.words, count) : english;
            return {group(n) + " " + shown, n + " " + english, caption(unit, count)};
        }
        return {group(n), n, numberWordsOf(v.n)};
    }

    static QString numberWordsOf(double n) {
        if (!isInteger(n) || std::fabs(n) >= 1e15)
            return {};
        switch (QLocale().language()) {
        case QLocale::English:
            return englishWords(qint64(n));
        case QLocale::German:
            return germanWords(qint64(n));
        case QLocale::Danish:
            return danishWords(qint64(n));
        default:
            return {};
        }
    }

    static QString utcLabel(int offsetMinutes) {
        if (offsetMinutes == 0)
            return "UTC";
        const int a = std::abs(offsetMinutes);
        return QStringLiteral("UTC") + (offsetMinutes > 0 ? "+" : "-") + QString::number(a / 60)
               + (a % 60 ? ":" + QString::number(a % 60).rightJustified(2, '0') : QString());
    }

    QString dayLabel(const QDate &date) const { return QLocale().toString(date, Text::tr("dddd, d MMMM")); }

private:
    Calc &c;
};

// ----------------------------------------------------------- time zones

struct PlaceMatch {
    QString zone;
    QString label;
    int len = 0;
};

std::optional<PlaceMatch> placeAt(const QList<Token> &tokens, int i) {
    for (int n = 3; n >= 1; --n) {
        if (i + n > tokens.size())
            continue;
        QStringList words;
        for (int k = 0; k < n && tokens[i + k].t == Token::Id; ++k)
            words << tokens[i + k].s.toLower();
        if (words.size() < n)
            continue;
        const auto place = places().constFind(words.join(' '));
        if (place != places().constEnd())
            return PlaceMatch{QString::fromLatin1(place->zone), translated(place->label), n};
    }
    return std::nullopt;
}

// "time in tokyo", "tokyo time", "now in london", "3pm in tokyo", "3pm
// london", "3pm london to new york", "15:00 utc in nyc"
std::optional<Calculator::Result> timeZone(Calc &c, const QList<Token> &tokens, const QString &query) {
    auto words = [&](int k) { return k < tokens.size() && tokens[k].t == Token::Id ? tokens[k].s.toLower() : QString(); };
    int i = 0;
    std::optional<QTime> time;
    bool explicitNow = false;
    if (words(0) == "what" && words(1) == "time" && words(2) == "is" && words(3) == "it") {
        i = 4;
        explicitNow = true;
    } else if (words(0) == "current" && words(1) == "time") {
        i = 2;
        explicitNow = true;
    } else if (words(0) == "time" || words(0) == "now") {
        i = 1;
        explicitNow = true;
    } else if (!tokens.isEmpty() && tokens[0].t == Token::Time) {
        time = QTime(tokens[0].h, tokens[0].m);
        i = 1;
    } else if (words(0) == "noon" || words(0) == "midnight") {
        time = QTime(words(0) == "noon" ? 12 : 0, 0);
        i = 1;
    }

    std::optional<PlaceMatch> from, to;
    if (time) {
        if ((from = placeAt(tokens, i)))
            i += from->len;
        if (convertWords.contains(words(i)) || words(i) == "at") {
            ++i;
            if (!(to = placeAt(tokens, i)))
                return std::nullopt;
            i += to->len;
        }
        if (!from && !to)
            return std::nullopt;
    } else {
        if (words(i) == "in" || words(i) == "at")
            ++i;
        if (!(to = placeAt(tokens, i)))
            return std::nullopt;
        i += to->len;
        if (words(i) == "time" || words(i) == "now") {
            ++i;
            explicitNow = true;
        }
        if (!explicitNow)
            return std::nullopt;
    }
    if (i != tokens.size())
        return std::nullopt;

    const QTimeZone fromZone = from ? QTimeZone(from->zone.toLatin1()) : c.zone;
    const QTimeZone toZone = to ? QTimeZone(to->zone.toLatin1()) : c.zone;
    if (!fromZone.isValid() || !toZone.isValid())
        throw Fail();
    // A time is that wall-clock time today, where it was said.
    const qint64 instant =
        time ? QDateTime(QDateTime::fromMSecsSinceEpoch(c.nowMs, fromZone).date(), *time, fromZone).toMSecsSinceEpoch()
             : c.nowMs;
    const QDateTime there = QDateTime::fromMSecsSinceEpoch(instant, toZone);
    const QDateTime here = QDateTime::fromMSecsSinceEpoch(instant, fromZone);
    const Presenter presenter(c);
    const qint64 shift = here.date().daysTo(there.date());
    const QString clock = presenter.clock(there.time());
    const QString fromLabel = from ? from->label : time ? Text::tr("Local Time") : QString();
    const QString toLabel = to ? to->label : Text::tr("Local Time");

    Calculator::Result result;
    result.kind = "time";
    result.input = query;
    result.result = shift > 0   ? Text::tr("%1 (+%n days)", nullptr, int(shift)).arg(clock)
                    : shift < 0 ? Text::tr("%1 (-%n days)", nullptr, int(-shift)).arg(clock)
                                : clock;
    result.copy = clock;
    result.resultCaption = presenter.dayLabel(there.date()) + QStringLiteral(u" \u00b7 ") + toLabel + " ("
                           + Presenter::utcLabel(there.offsetFromUtc() / 60) + ")";
    result.inputCaption = time ? presenter.dayLabel(here.date()) + QStringLiteral(u" \u00b7 ") + fromLabel + " ("
                                     + Presenter::utcLabel(here.offsetFromUtc() / 60) + ")"
                               : Text::tr("Current Time");
    return result;
}

// ---------------------------------------------------------------- colours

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
        return QString("hsl(%1, %2%, %3%)").arg(hue).arg(qRound(color.hslSaturationF() * 100)).arg(qRound(color.lightnessF() * 100));
    }
    return color.name();
}

// "#ff8800 to rgb", "rgb(255 136 0) as hsl", "hsl(32, 100%, 50%) in hex",
// and a colour on its own, "#ff8800", shown in the other forms.
std::optional<Calculator::Result> colour(const QString &text) {
    static const QRegularExpression asked("^(.+?)\\s+(?:to|in|as)\\s+(hex|rgb|hsl)$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bare("^#[0-9a-f]{6}$", QRegularExpression::CaseInsensitiveOption);
    Calculator::Result result;
    result.kind = "color";
    result.input = text;
    result.inputCaption = Text::tr("Color");
    if (const QRegularExpressionMatch found = asked.match(text); found.hasMatch()) {
        const auto color = colorNamed(found.captured(1).trimmed());
        if (!color)
            return std::nullopt;
        const QString form = found.captured(2).toLower();
        result.result = result.copy = colorAs(*color, form);
        result.resultCaption = form == "hex" ? QStringLiteral("Hex") : form.toUpper();
        result.color = color->name();
        return result;
    }
    if (!bare.match(text).hasMatch())
        return std::nullopt;
    const QColor color(text);
    result.result = result.copy = colorAs(color, "rgb");
    result.resultCaption = colorAs(color, "hsl");
    result.color = color.name();
    return result;
}

} // namespace

// ------------------------------------------------------------------- API

std::optional<Calculator::Result> Calculator::evaluate(const QString &query, const Env &env, bool *wantsRates) {
    if (wantsRates)
        *wantsRates = false;
    QString q = query.trimmed();
    if (q.isEmpty() || q.size() > 200)
        return std::nullopt;
    // A trailing "=" asks for the answer, as on a calculator.
    if (q.endsWith('=')) {
        q = q.chopped(1).trimmed();
        if (q.isEmpty())
            return std::nullopt;
    }
    if (auto result = colour(q))
        return result;

    Calc c(env);
    std::optional<Result> result;
    try {
        const QList<Token> tokens = lex(q);
        if (tokens.isEmpty())
            return std::nullopt;
        result = timeZone(c, tokens, q);
        if (!result) {
            Parser parser(c, tokens);
            const Value value = parser.parseStatement();
            const State &state = parser.state;
            if (state.ops > 0 && (value.type == Value::Number ? std::isfinite(value.n) : std::isfinite(value.ms))) {
                const Presenter presenter(c);
                const Shown shown = presenter.present(value);
                Result out;
                out.kind = value.type == Value::Date ? QStringLiteral("date") : state.kind;
                out.input = q;
                out.result = shown.display;
                out.copy = shown.copy;
                out.value = value.type == Value::Number ? value.n : value.ms;
                out.resultCaption = shown.caption;
                if (state.fromUnix)
                    out.inputCaption = Text::tr("Unix Timestamp");
                else if (out.kind == "math")
                    out.inputCaption = Text::tr("Expression");
                else if (out.kind == "percentage")
                    out.inputCaption = Text::tr("Percentage");
                else if (out.kind == "date" || out.kind == "unix")
                    out.inputCaption = Text::tr("Date");
                else if (out.kind == "base")
                    out.inputCaption = Text::tr("Number");
                if ((out.kind == "conversion" || out.kind == "currency") && state.fromUnit)
                    out.inputCaption = !state.fromUnit->currency.isEmpty() ? currencyName(state.fromUnit->currency)
                                                                           : caption(*state.fromUnit, 2);
                result = out;
            }
        }
    } catch (const Fail &) {
        result.reset();
    }
    if (wantsRates)
        *wantsRates = c.wantsRates;
    return result;
}

QString Calculator::numberWords(double n) { return Presenter::numberWordsOf(n); }

QStringList Calculator::currencyCodes() {
    QStringList codes;
    for (const Currency &c : currencies())
        codes << QString::fromLatin1(c.code);
    return codes;
}

std::optional<Calculator::Rates> Calculator::readEcbRates(const QByteArray &xml) {
    Rates rates;
    static const QRegularExpression code("^[A-Z]{3}$");
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QLatin1String("Cube"))
            continue;
        const QXmlStreamAttributes attributes = reader.attributes();
        if (attributes.hasAttribute("time"))
            rates.date = QDate::fromString(attributes.value("time").toString(), Qt::ISODate);
        bool ok = false;
        const double rate = attributes.value("rate").toDouble(&ok);
        const QString currency = attributes.value("currency").toString();
        if (ok && rate > 0 && code.match(currency).hasMatch())
            rates.perBase.insert(currency, rate);
    }
    if (reader.hasError() || rates.perBase.isEmpty())
        return std::nullopt;
    return rates;
}

QStringList Calculator::uncaptionedUnits() {
    QStringList out;
    for (const auto &unit : registry().all) {
        if (!unit->currency.isEmpty())
            continue;
        if (!unit->caption)
            out << titleCase(unit->plural) + " / " + titleCase(unit->name);
        if (unit->longForm && !unit->words)
            out << unit->plural + " / " + unit->name;
    }
    out.removeDuplicates();
    return out;
}

QList<Calculator::HistoryEntry> Calculator::pushHistory(const QList<HistoryEntry> &history, const HistoryEntry &entry,
                                                        qint64 nowMs) {
    QList<HistoryEntry> list;
    HistoryEntry first = entry;
    first.createdAt = nowMs;
    list << first;
    for (const HistoryEntry &h : history)
        if (h.query != entry.query && nowMs - h.createdAt < HistoryMaxAgeMs && list.size() < HistoryLimit)
            list << h;
    return list;
}

QList<Calculator::HistoryEntry> Calculator::filterHistory(const QList<HistoryEntry> &history, const QString &query) {
    const QString q = query.trimmed().toLower();
    if (q.isEmpty())
        return history;
    QList<HistoryEntry> out;
    for (const HistoryEntry &h : history)
        if ((h.query + " " + h.result).toLower().contains(q))
            out << h;
    return out;
}
