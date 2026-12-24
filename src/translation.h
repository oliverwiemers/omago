#pragma once

#include <QByteArray>
#include <QList>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <optional>

// Translation through Google Translate's keyless endpoint, the one its
// browser widget uses: the languages it knows by name, what in a query
// asks for a translation, and its answer read. The text travels in a
// POST body, never in the address or another program's arguments.
namespace Translation {

struct Language {
    QString code;     // Google's: zh-CN, iw for Hebrew
    QString locale;   // QLocale's, for the language's name in itself
    const char *name; // in English, marked with QT_TR_NOOP
    QStringList aliases = {}; // other English names: farsi, tagalog
};
const QList<Language> &languages();
const Language *language(const QString &code);
// The language's name in the language Omago is shown in ("German" or
// "Deutsch"); an unknown code as QLocale names it, else the code.
QString name(const QString &code);
// Its name in itself: "Deutsch", "dansk".
QString nativeName(const QString &code);
// The code for a language's name in English, in the language Omago is
// shown in, or in itself, with case and accents ignored; with `codes`, a
// code ("de", "zh-tw") too.
std::optional<QString> find(const QString &text, bool codes);
// The languages whose names hold `text`, those starting with it first,
// each in the order of their names as shown.
QList<Language> matching(const QString &text);
// Google's code for a locale's language: pt-BR is pt, zh_TW zh-TW, he iw.
QString codeFor(const QLocale &locale);

struct Request {
    QString text;
    QString target = {}; // empty: the user's language
};
// What in a query asks for a translation: "hello in german", "bonjour to
// english", "translate hello", "translate hallo to da". Only the keyword
// form takes a language's code, or none; the grammar is English, and a
// language may be named in English, in Omago's language or in itself.
std::optional<Request> parse(const QString &query);

// Google takes up to about this much in one request.
constexpr int MaxLength = 5000;
// The address holds only the two languages; `target` is a code from the
// table or codeFor, and anything else is refused (empty).
QString url(const QString &target, const QString &source = QStringLiteral("auto"));
// The form body with the text: q=…, percent-encoded.
QByteArray body(const QString &text);

struct Result {
    QString text;
    QString source; // the language Google took the text for
};
// Google's answer: [[["Hallo","hello",…],…],null,"en",…].
std::optional<Result> read(const QByteArray &json);

} // namespace Translation
