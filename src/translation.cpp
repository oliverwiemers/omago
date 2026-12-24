#include "translation.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

namespace {

// Case and accents set aside, and runs of spaces made one: "Bokmål" is
// "bokmal".
QString fold(const QString &text) {
    const QString decomposed = text.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed)
        if (c.category() != QChar::Mark_NonSpacing)
            out += c;
    return out.toCaseFolded().simplified();
}

QString shown(const Translation::Language &language) {
    return QCoreApplication::translate("Translation", language.name);
}

// Every name a language goes by, folded.
QStringList names(const Translation::Language &language) {
    QStringList all{fold(shown(language)), fold(QString::fromLatin1(language.name)),
                    fold(Translation::nativeName(language.code))};
    for (const QString &alias : language.aliases)
        all << fold(alias);
    all.removeAll(QString());
    all.removeDuplicates();
    return all;
}

bool validCode(const QString &code) {
    static const QRegularExpression valid("^(auto|[A-Za-z]{2,3}(-[A-Za-z]{2,4})?)$");
    return valid.match(code).hasMatch();
}

} // namespace

const QList<Translation::Language> &Translation::languages() {
    // The languages Google Translate takes that have a name in QLocale.
    static const QList<Language> all{
        {"af", "af", QT_TR_NOOP("Afrikaans")},
        {"sq", "sq", QT_TR_NOOP("Albanian")},
        {"am", "am", QT_TR_NOOP("Amharic")},
        {"ar", "ar", QT_TR_NOOP("Arabic")},
        {"hy", "hy", QT_TR_NOOP("Armenian")},
        {"az", "az", QT_TR_NOOP("Azerbaijani")},
        {"eu", "eu", QT_TR_NOOP("Basque")},
        {"be", "be", QT_TR_NOOP("Belarusian")},
        {"bn", "bn", QT_TR_NOOP("Bengali"), {"bangla"}},
        {"bs", "bs", QT_TR_NOOP("Bosnian")},
        {"bg", "bg", QT_TR_NOOP("Bulgarian")},
        {"ca", "ca", QT_TR_NOOP("Catalan")},
        {"zh-CN", "zh_CN", QT_TR_NOOP("Chinese"), {"simplified chinese", "chinese simplified", "mandarin"}},
        {"zh-TW", "zh_TW", QT_TR_NOOP("Traditional Chinese"), {"chinese traditional"}},
        {"hr", "hr", QT_TR_NOOP("Croatian")},
        {"cs", "cs", QT_TR_NOOP("Czech")},
        {"da", "da", QT_TR_NOOP("Danish")},
        {"nl", "nl", QT_TR_NOOP("Dutch"), {"flemish"}},
        {"en", "en", QT_TR_NOOP("English")},
        {"eo", "eo", QT_TR_NOOP("Esperanto")},
        {"et", "et", QT_TR_NOOP("Estonian")},
        {"tl", "fil", QT_TR_NOOP("Filipino"), {"tagalog"}},
        {"fi", "fi", QT_TR_NOOP("Finnish")},
        {"fr", "fr", QT_TR_NOOP("French")},
        {"gl", "gl", QT_TR_NOOP("Galician")},
        {"ka", "ka", QT_TR_NOOP("Georgian")},
        {"de", "de", QT_TR_NOOP("German")},
        {"el", "el", QT_TR_NOOP("Greek")},
        {"gu", "gu", QT_TR_NOOP("Gujarati")},
        {"ht", "ht", QT_TR_NOOP("Haitian Creole"), {"haitian", "creole"}},
        {"iw", "he", QT_TR_NOOP("Hebrew")},
        {"hi", "hi", QT_TR_NOOP("Hindi")},
        {"hu", "hu", QT_TR_NOOP("Hungarian")},
        {"is", "is", QT_TR_NOOP("Icelandic")},
        {"id", "id", QT_TR_NOOP("Indonesian")},
        {"ga", "ga", QT_TR_NOOP("Irish")},
        {"it", "it", QT_TR_NOOP("Italian")},
        {"ja", "ja", QT_TR_NOOP("Japanese")},
        {"kn", "kn", QT_TR_NOOP("Kannada")},
        {"kk", "kk", QT_TR_NOOP("Kazakh")},
        {"km", "km", QT_TR_NOOP("Khmer")},
        {"ko", "ko", QT_TR_NOOP("Korean")},
        {"ku", "ku", QT_TR_NOOP("Kurdish")},
        {"ky", "ky", QT_TR_NOOP("Kyrgyz")},
        {"lo", "lo", QT_TR_NOOP("Lao")},
        {"la", "la", QT_TR_NOOP("Latin")},
        {"lv", "lv", QT_TR_NOOP("Latvian")},
        {"lt", "lt", QT_TR_NOOP("Lithuanian")},
        {"lb", "lb", QT_TR_NOOP("Luxembourgish")},
        {"mk", "mk", QT_TR_NOOP("Macedonian")},
        {"ms", "ms", QT_TR_NOOP("Malay")},
        {"ml", "ml", QT_TR_NOOP("Malayalam")},
        {"mt", "mt", QT_TR_NOOP("Maltese")},
        {"mr", "mr", QT_TR_NOOP("Marathi")},
        {"mn", "mn", QT_TR_NOOP("Mongolian")},
        {"ne", "ne", QT_TR_NOOP("Nepali")},
        {"no", "nb", QT_TR_NOOP("Norwegian"), {"norsk", "bokmal"}},
        {"fa", "fa", QT_TR_NOOP("Persian"), {"farsi"}},
        {"pl", "pl", QT_TR_NOOP("Polish")},
        {"pt", "pt", QT_TR_NOOP("Portuguese")},
        {"pa", "pa", QT_TR_NOOP("Punjabi")},
        {"ro", "ro", QT_TR_NOOP("Romanian")},
        {"ru", "ru", QT_TR_NOOP("Russian")},
        {"sr", "sr", QT_TR_NOOP("Serbian")},
        {"sk", "sk", QT_TR_NOOP("Slovak")},
        {"sl", "sl", QT_TR_NOOP("Slovenian")},
        {"so", "so", QT_TR_NOOP("Somali")},
        {"es", "es", QT_TR_NOOP("Spanish"), {"castilian"}},
        {"sw", "sw", QT_TR_NOOP("Swahili")},
        {"sv", "sv", QT_TR_NOOP("Swedish")},
        {"ta", "ta", QT_TR_NOOP("Tamil")},
        {"te", "te", QT_TR_NOOP("Telugu")},
        {"th", "th", QT_TR_NOOP("Thai")},
        {"tr", "tr", QT_TR_NOOP("Turkish")},
        {"uk", "uk", QT_TR_NOOP("Ukrainian")},
        {"ur", "ur", QT_TR_NOOP("Urdu")},
        {"uz", "uz", QT_TR_NOOP("Uzbek")},
        {"vi", "vi", QT_TR_NOOP("Vietnamese")},
        {"cy", "cy", QT_TR_NOOP("Welsh")},
        {"yi", "yi", QT_TR_NOOP("Yiddish")},
        {"zu", "zu", QT_TR_NOOP("Zulu")},
    };
    return all;
}

const Translation::Language *Translation::language(const QString &code) {
    for (const Language &language : languages())
        if (language.code.compare(code, Qt::CaseInsensitive) == 0)
            return &language;
    return nullptr;
}

QString Translation::name(const QString &code) {
    if (const Language *known = language(code))
        return shown(*known);
    const QLocale locale(code);
    return locale.language() != QLocale::C ? QLocale::languageToString(locale.language()) : code;
}

QString Translation::nativeName(const QString &code) {
    const Language *known = language(code);
    if (!known)
        return {};
    // QLocale names a language by its first country's variant ("American
    // English", "español de España"), and Indonesian as the country.
    static const QHash<QString, QString> plain{{"en", QStringLiteral("English")},
                                               {"es", QStringLiteral("español")},
                                               {"ku", QStringLiteral("kurdî")},
                                               {"id", QStringLiteral("Bahasa Indonesia")}};
    if (plain.contains(known->code))
        return plain.value(known->code);
    const QString native = QLocale(known->locale).nativeLanguageName();
    return native.isEmpty() ? QString::fromLatin1(known->name) : native;
}

std::optional<QString> Translation::find(const QString &text, bool codes) {
    const QString wanted = fold(text);
    if (wanted.isEmpty())
        return std::nullopt;
    for (const Language &language : languages()) {
        if (codes && fold(language.code) == wanted)
            return language.code;
        if (names(language).contains(wanted))
            return language.code;
    }
    // Codes as QLocale and Omarchy write them: he, nb, pt-BR.
    if (codes && validCode(text.trimmed()) && wanted != "auto") {
        const QLocale locale(text.trimmed());
        if (locale.language() != QLocale::C)
            if (const Language *known = language(codeFor(locale)))
                return known->code;
    }
    return std::nullopt;
}

QList<Translation::Language> Translation::matching(const QString &text) {
    const QString wanted = fold(text);
    QList<Language> starting, containing;
    for (const Language &language : languages()) {
        const QStringList all = names(language);
        if (wanted.isEmpty() || std::any_of(all.begin(), all.end(), [&](const QString &n) { return n.startsWith(wanted); }))
            starting << language;
        else if (std::any_of(all.begin(), all.end(), [&](const QString &n) { return n.contains(wanted); }))
            containing << language;
    }
    auto byName = [](const Language &a, const Language &b) { return shown(a).localeAwareCompare(shown(b)) < 0; };
    std::sort(starting.begin(), starting.end(), byName);
    std::sort(containing.begin(), containing.end(), byName);
    return starting + containing;
}

QString Translation::codeFor(const QLocale &locale) {
    if (locale.language() == QLocale::C || locale.language() == QLocale::AnyLanguage)
        return QStringLiteral("en");
    const QString code = QLocale::languageToCode(locale.language(), QLocale::ISO639Part1);
    const QString lang = code.isEmpty() ? QLocale::languageToCode(locale.language()) : code;
    if (lang == "zh") {
        const bool traditional = locale.script() == QLocale::TraditionalChineseScript
                                 || locale.territory() == QLocale::Taiwan || locale.territory() == QLocale::HongKong
                                 || locale.territory() == QLocale::Macao;
        return traditional ? QStringLiteral("zh-TW") : QStringLiteral("zh-CN");
    }
    static const QHash<QString, QString> google{{"he", "iw"}, {"nb", "no"}, {"nn", "no"}, {"fil", "tl"}, {"jv", "jw"}};
    return google.value(lang, lang);
}

std::optional<Translation::Request> Translation::parse(const QString &query) {
    QString q = query.trimmed();
    bool keyword = false;
    static const QRegularExpression lead("^translate\\s+", QRegularExpression::CaseInsensitiveOption);
    if (const QRegularExpressionMatch m = lead.match(q); m.hasMatch()) {
        keyword = true;
        q = q.mid(m.capturedLength()).trimmed();
    }
    // The last "to", "in" or "into" that a language's name follows.
    static const QRegularExpression connector("(?<=\\s)(?:to|in|into)\\s+", QRegularExpression::CaseInsensitiveOption);
    QList<QRegularExpressionMatch> found;
    for (auto it = connector.globalMatch(q); it.hasNext();)
        found << it.next();
    for (qsizetype i = found.size() - 1; i >= 0; --i) {
        const QString text = q.left(found[i].capturedStart()).trimmed();
        if (text.isEmpty())
            continue;
        if (const auto code = find(q.mid(found[i].capturedEnd()), keyword))
            return Request{text, *code};
    }
    if (keyword && !q.isEmpty())
        return Request{q, {}};
    return std::nullopt;
}

QString Translation::url(const QString &target, const QString &source) {
    if (!validCode(target) || target == "auto" || !validCode(source))
        return {};
    return QStringLiteral("https://translate.googleapis.com/translate_a/single?client=gtx&sl=%1&tl=%2&dt=t")
        .arg(source, target);
}

QByteArray Translation::body(const QString &text) {
    return "q=" + QUrl::toPercentEncoding(text);
}

std::optional<Translation::Result> Translation::read(const QByteArray &json) {
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isArray())
        return std::nullopt;
    const QJsonArray root = document.array();
    if (!root.at(0).isArray())
        return std::nullopt;
    Result result;
    // The text comes in pieces, a sentence or a line each.
    for (const QJsonValue &piece : root.at(0).toArray())
        if (piece.isArray())
            result.text += piece.toArray().at(0).toString();
    if (result.text.isEmpty())
        return std::nullopt;
    result.source = root.at(2).toString();
    return result;
}
