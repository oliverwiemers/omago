#include "textactions.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QTextBoundaryFinder>
#include <QUrl>
#include <algorithm>
#include <functional>
#include <optional>

#include "clipboardhistory.h"
#include "quicklinks.h"

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(TextActions)
};

const QRegularExpression &lineBreak() {
    static const QRegularExpression re("\\r?\\n");
    return re;
}

QStringList lines(const QString &text) { return text.split(lineBreak()); }

// Base64 of UTF-8 text, and nothing else: a word that happens to be valid
// Base64 ("test") decodes to bytes that aren't text, and is left out.
std::optional<QString> fromBase64(const QString &text) {
    const QString compact = text.trimmed().remove(QRegularExpression("\\s+"));
    static const QRegularExpression base64("^(?:[A-Za-z0-9+/_-]{4})*(?:[A-Za-z0-9+/_-]{2}(?:==)?|[A-Za-z0-9+/_-]{3}=?)?$");
    if (compact.size() < 4 || !base64.match(compact).hasMatch())
        return std::nullopt;
    const bool url = compact.contains('-') || compact.contains('_');
    const QByteArray::FromBase64Result decoded = QByteArray::fromBase64Encoding(
        compact.toLatin1(), (url ? QByteArray::Base64UrlEncoding : QByteArray::Base64Encoding)
                                | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.isEmpty())
        return std::nullopt;
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString out = utf8(decoded.decoded);
    if (utf8.hasError())
        return std::nullopt;
    // Text people read: no control characters but line breaks and tabs.
    for (const QChar c : out)
        if (c.category() == QChar::Other_Control && c != '\n' && c != '\r' && c != '\t')
            return std::nullopt;
    return out;
}

bool isJson(const QString &text) {
    const QString t = text.trimmed();
    if (!(t.startsWith('{') && t.endsWith('}')) && !(t.startsWith('[') && t.endsWith(']')))
        return false;
    QJsonParseError error;
    QJsonDocument::fromJson(t.toUtf8(), &error);
    return error.error == QJsonParseError::NoError;
}

QString capitalized(const QString &word) {
    return word.isEmpty() ? word : word.left(1).toUpper() + word.mid(1).toLower();
}

// The programmers' cases join a line's words; each line stays a line.
QString joined(const QString &text, const std::function<QString(const QStringList &)> &join) {
    QStringList out;
    for (const QString &line : lines(text))
        out << join(TextActions::words(line));
    return out.join('\n');
}

QString titleCase(const QString &text) {
    // Words in capitals stay so ("NASA"), unless all of it is in capitals.
    const bool shouting = text == text.toUpper();
    QString out;
    QString word;
    auto flush = [&] {
        if (word.isEmpty())
            return;
        const bool acronym = !shouting && word.size() > 1 && word == word.toUpper() && word != word.toLower();
        out += acronym ? word : capitalized(word);
        word.clear();
    };
    for (const QChar c : text) {
        if (c.isLetterOrNumber() || c == '\'' || c == u'\u2019') {
            word += c;
        } else {
            flush();
            out += c;
        }
    }
    flush();
    return out;
}

QString sentenceCase(const QString &text) {
    QString out = text.toLower();
    bool start = true;
    for (int i = 0; i < out.size(); ++i) {
        const QChar c = out[i];
        if (start && c.isLetter()) {
            out[i] = c.toUpper();
            start = false;
        } else if (c == '.' || c == '!' || c == '?' || c == '\n') {
            start = true;
        } else if (!c.isSpace() && c != '"' && c != '(' && c != u'\u201c') {
            start = false;
        }
    }
    return out;
}

QString slug(const QString &text) {
    // Letters lose their accents rather than the letter: "Café" is "cafe".
    QString out;
    QString folded = text;
    folded.replace(u'ß', QStringLiteral("ss"));
    for (const QChar c : folded.normalized(QString::NormalizationForm_KD)) {
        if (c.isMark())
            continue;
        if (c.isLetterOrNumber() && c.unicode() < 128)
            out += c.toLower();
        else if (!out.isEmpty() && !out.endsWith('-'))
            out += '-';
    }
    while (out.endsWith('-'))
        out.chop(1);
    return out;
}

QString trimmedLines(const QString &text) {
    QStringList out;
    for (const QString &line : lines(text)) {
        qsizetype end = line.size();
        while (end > 0 && line[end - 1].isSpace())
            --end;
        out << line.left(end);
    }
    return out.join('\n').trimmed();
}

QString sortedLines(const QString &text) {
    QStringList all = lines(text);
    std::stable_sort(all.begin(), all.end(), [](const QString &a, const QString &b) {
        const int order = QString::localeAwareCompare(a.toLower(), b.toLower());
        return order != 0 ? order < 0 : a < b;
    });
    return all.join('\n');
}

QString uniqueLines(const QString &text) {
    QStringList out;
    QSet<QString> seen;
    for (const QString &line : lines(text))
        if (line.trimmed().isEmpty() || !seen.contains(line)) {
            out << line;
            seen.insert(line);
        }
    return out.join('\n');
}

QString withoutBlankLines(const QString &text) {
    QStringList out;
    for (const QString &line : lines(text))
        if (!line.trimmed().isEmpty())
            out << line;
    return out.join('\n');
}

QString alternating(const QString &text) {
    QString out = text;
    bool upper = false;
    for (QChar &c : out) {
        if (!c.isLetter())
            continue;
        c = upper ? c.toUpper() : c.toLower();
        upper = !upper;
    }
    return out;
}

} // namespace

QList<TextActions::Transform> TextActions::transforms() {
    auto t = [](const char *id, const char *title, const QStringList &keywords, const char16_t *glyph, bool report = false) {
        return Transform{QString::fromLatin1(id), QCoreApplication::translate("TextActions", title), QString::fromUtf8(title), keywords,
                         QString::fromUtf16(glyph), report};
    };
    // The titles show what they make, as Raycast's do.
    return {
        t("upper", QT_TR_NOOP("UPPERCASE"), {"upper", "case", "capitals"}, u"\uf031"),
        t("lower", QT_TR_NOOP("lowercase"), {"lower", "case", "small"}, u"\uf031"),
        t("title", QT_TR_NOOP("Title Case"), {"title", "case", "capitalize", "headline"}, u"\uf031"),
        t("sentence", QT_TR_NOOP("Sentence case"), {"sentence", "case"}, u"\uf031"),
        t("camel", QT_TR_NOOP("camelCase"), {"camel", "case", "code", "variable"}, u"\uf121"),
        t("pascal", QT_TR_NOOP("PascalCase"), {"pascal", "case", "code", "class"}, u"\uf121"),
        t("snake", QT_TR_NOOP("snake_case"), {"snake", "case", "code", "underscore"}, u"\uf121"),
        t("kebab", QT_TR_NOOP("kebab-case"), {"kebab", "case", "code", "dash", "hyphen"}, u"\uf121"),
        t("constant", QT_TR_NOOP("CONSTANT_CASE"), {"constant", "case", "code", "screaming"}, u"\uf121"),
        t("alternating", QT_TR_NOOP("aLtErNaTiNg cAsE"), {"alternating", "case", "mocking", "spongebob"}, u"\uf031"),
        t("trim", QT_TR_NOOP("Trim Spaces"), {"trim", "whitespace", "strip"}, u"\uf0b0"),
        t("join-lines", QT_TR_NOOP("Join Lines"), {"join", "lines", "single", "line", "unwrap", "whitespace"}, u"\uf0b0"),
        t("remove-blank-lines", QT_TR_NOOP("Remove Blank Lines"), {"blank", "empty", "lines"}, u"\uf0b0"),
        t("sort-lines", QT_TR_NOOP("Sort Lines"), {"sort", "lines", "alphabetical", "order"}, u"\uf15d"),
        t("reverse-lines", QT_TR_NOOP("Reverse Lines"), {"reverse", "lines", "flip"}, u"\uf15d"),
        t("unique-lines", QT_TR_NOOP("Remove Duplicate Lines"), {"unique", "duplicate", "dedupe", "lines"}, u"\uf15d"),
        t("slug", QT_TR_NOOP("Make a Slug"), {"slug", "url", "filename"}, u"\uf0c1"),
        t("url-encode", QT_TR_NOOP("Encode for a URL"), {"url", "encode", "percent", "escape"}, u"\uf0c1"),
        t("url-decode", QT_TR_NOOP("Decode URL"), {"url", "decode", "percent", "unescape"}, u"\uf0c1"),
        t("base64-encode", QT_TR_NOOP("Encode as Base64"), {"base64", "encode"}, u"\uf084"),
        t("base64-decode", QT_TR_NOOP("Decode Base64"), {"base64", "decode"}, u"\uf084"),
        t("sha256", QT_TR_NOOP("SHA-256 Hash"), {"sha256", "sha", "hash", "checksum", "digest"}, u"\uf084"),
        t("json", QT_TR_NOOP("Format JSON"), {"json", "format", "pretty", "indent", "beautify"}, u"\uf121"),
        t("json-minify", QT_TR_NOOP("Minify JSON"), {"json", "minify", "compact"}, u"\uf121"),
        t("count", QT_TR_NOOP("Count Words"), {"count", "words", "characters", "letters", "lines", "length"}, u"\uf292", true),
    };
}

std::optional<TextActions::Transform> TextActions::transform(const QString &id) {
    for (const Transform &t : transforms())
        if (t.id == id)
            return t;
    return std::nullopt;
}

bool TextActions::applies(const QString &id, const QString &text) {
    if (text.isEmpty())
        return false;
    const bool several = text.contains('\n');
    if (id == "trim")
        return trimmedLines(text) != text;
    if (id == "join-lines")
        return several || text.contains(QRegularExpression("\\s{2,}"));
    if (id == "remove-blank-lines")
        return withoutBlankLines(text) != text;
    if (id == "sort-lines")
        return several && sortedLines(text) != text;
    if (id == "reverse-lines")
        return several;
    if (id == "unique-lines")
        return several && uniqueLines(text) != text;
    if (id == "url-decode")
        return text.contains(QRegularExpression("%[0-9A-Fa-f]{2}"));
    if (id == "base64-decode")
        return fromBase64(text).has_value();
    if (id == "json")
        return isJson(text);
    if (id == "json-minify")
        return isJson(text) && apply("json-minify", text) != text;
    if (id == "camel" || id == "pascal" || id == "snake" || id == "kebab" || id == "constant" || id == "slug")
        return !words(text).isEmpty();
    if (id == "sha256" || id == "base64-encode" || id == "url-encode" || id == "count")
        return true;
    // The cases mean something as long as they change the text.
    const auto known = transform(id);
    return known && apply(id, text) != text;
}

QString TextActions::apply(const QString &id, const QString &text) {
    if (id == "upper")
        return text.toUpper();
    if (id == "lower")
        return text.toLower();
    if (id == "title")
        return titleCase(text);
    if (id == "sentence")
        return sentenceCase(text);
    if (id == "camel")
        return joined(text, [](const QStringList &w) {
            QString out;
            for (int i = 0; i < w.size(); ++i)
                out += i == 0 ? w[i].toLower() : capitalized(w[i]);
            return out;
        });
    if (id == "pascal")
        return joined(text, [](const QStringList &w) {
            QString out;
            for (const QString &word : w)
                out += capitalized(word);
            return out;
        });
    if (id == "snake" || id == "kebab" || id == "constant")
        return joined(text, [id](const QStringList &w) {
            QStringList parts;
            for (const QString &word : w)
                parts << (id == "constant" ? word.toUpper() : word.toLower());
            return parts.join(id == "kebab" ? '-' : '_');
        });
    if (id == "alternating")
        return alternating(text);
    if (id == "trim")
        return trimmedLines(text);
    if (id == "join-lines")
        return text.simplified();
    if (id == "remove-blank-lines")
        return withoutBlankLines(text);
    if (id == "sort-lines")
        return sortedLines(text);
    if (id == "reverse-lines") {
        QStringList all = lines(text);
        std::reverse(all.begin(), all.end());
        return all.join('\n');
    }
    if (id == "unique-lines")
        return uniqueLines(text);
    if (id == "slug")
        return slug(text);
    if (id == "url-encode")
        return QString::fromLatin1(QUrl::toPercentEncoding(text));
    if (id == "url-decode")
        return QUrl::fromPercentEncoding(QString(text).replace('+', ' ').toUtf8());
    if (id == "base64-encode")
        return QString::fromLatin1(text.toUtf8().toBase64());
    if (id == "base64-decode")
        return fromBase64(text).value_or(text);
    if (id == "sha256")
        return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
    if (id == "json" || id == "json-minify") {
        const QJsonDocument document = QJsonDocument::fromJson(text.trimmed().toUtf8());
        if (document.isNull())
            return text;
        return QString::fromUtf8(document.toJson(id == "json" ? QJsonDocument::Indented : QJsonDocument::Compact)).trimmed();
    }
    if (id == "count")
        return countSummary(text);
    return text;
}

QStringList TextActions::words(const QString &text) {
    QStringList out;
    QString word;
    auto flush = [&] {
        if (!word.isEmpty())
            out << word;
        word.clear();
    };
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (!c.isLetterOrNumber()) {
            flush();
            continue;
        }
        if (!word.isEmpty()) {
            const QChar before = word.back();
            const QChar after = i + 1 < text.size() ? text[i + 1] : QChar();
            // camelCase: a capital after a small letter starts a word;
            // HTTPServer: so does the last capital before small letters.
            if (c.isUpper() && (before.isLower() || before.isDigit() || (before.isUpper() && after.isLower())))
                flush();
        }
        word += c;
    }
    flush();
    return out;
}

TextActions::Counts TextActions::count(const QString &text) {
    Counts out;
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, text);
    while (graphemes.toNextBoundary() >= 0)
        ++out.characters;
    out.words = int(text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts).size());
    out.lines = text.isEmpty() ? 0 : int(lines(text).size());
    return out;
}

QString TextActions::countSummary(const QString &text) {
    const Counts c = count(text);
    return QStringLiteral("%1 · %2 · %3")
        .arg(Text::tr("%Ln words", "", c.words), Text::tr("%Ln characters", "", c.characters),
             Text::tr("%Ln lines", "", c.lines));
}

QString TextActions::kindOf(const QString &text, const QString &mime) {
    if ((mime == "text/uri-list" || mime.isEmpty()) && !ClipboardHistory::filePaths(text).isEmpty())
        return QStringLiteral("files");
    const QString t = text.trimmed();
    if (!t.isEmpty() && !t.contains(QRegularExpression("\\s")) && Quicklinks::typedUrl(t))
        return QStringLiteral("link");
    return QStringLiteral("text");
}

QStringList TextActions::paths(const QString &uriList) { return ClipboardHistory::filePaths(uriList); }

QString TextActions::preview(const QString &text, int length) {
    // Its lines run together, as a subtitle has one.
    const QString line = text.left(length * 4).simplified();
    if (line.size() > length)
        return line.left(length - 1) + QChar(0x2026);
    return line;
}
