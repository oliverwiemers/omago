#include "transfer.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include "placeholders.h"
#include "yaml.h"

namespace {

// strftime's conversions and the Unicode patterns they stand for.
const QHash<QChar, QString> &strftimeTable() {
    static const QHash<QChar, QString> table{
        {'Y', "yyyy"}, {'y', "yy"},   {'m', "MM"},    {'d', "dd"},   {'e', "d"},       {'H', "HH"},
        {'k', "H"},    {'I', "hh"},   {'l', "h"},     {'M', "mm"},   {'S', "ss"},      {'p', "a"},
        {'P', "a"},    {'a', "EEE"},  {'A', "EEEE"},  {'b', "MMM"},  {'h', "MMM"},     {'B', "MMMM"},
        {'j', "DDD"},  {'Z', "zzz"},  {'z', "Z"},     {'F', "yyyy-MM-dd"}, {'T', "HH:mm:ss"},
        {'R', "HH:mm"}, {'D', "MM/dd/yy"}, {'u', "e"},
    };
    return table;
}

// Text as a Unicode pattern's literal: quoted where it has letters.
QString literal(const QString &text) {
    if (text.isEmpty())
        return {};
    QString escaped = text;
    escaped.replace('\'', "''");
    static const QRegularExpression letters(QStringLiteral("[A-Za-z]"));
    return text.contains(letters) ? "'" + escaped + "'" : escaped;
}

// "+2d -3h" as seconds; nothing for months and years, which have no fixed
// length, or for text that is no offset.
std::optional<qint64> offsetSeconds(const QString &offset) {
    static const QRegularExpression part(QStringLiteral("([+-]?)\\s*(\\d+)\\s*([yMwdhms])"));
    qint64 total = 0;
    QString rest = offset;
    for (auto it = part.globalMatch(offset); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const QChar unit = m.captured(3).at(0);
        if (unit == 'y' || unit == 'M')
            return std::nullopt;
        const qint64 seconds = unit == 'w' ? 604800 : unit == 'd' ? 86400 : unit == 'h' ? 3600 : unit == 'm' ? 60 : 1;
        total += (m.captured(1) == "-" ? -1 : 1) * m.captured(2).toLongLong() * seconds;
        rest.remove(m.captured(0));
    }
    if (!rest.trimmed().isEmpty())
        return std::nullopt;
    return total;
}

// Seconds as Omago's offset, in the largest unit that divides them.
QString offsetText(qint64 seconds) {
    const QString sign = seconds < 0 ? "-" : "+";
    const qint64 magnitude = std::abs(seconds);
    const struct {
        qint64 size;
        char unit;
    } units[] = {{86400, 'd'}, {3600, 'h'}, {60, 'm'}, {1, 's'}};
    for (const auto &unit : units)
        if (magnitude % unit.size == 0)
            return sign + QString::number(magnitude / unit.size) + QChar(unit.unit);
    return sign + QString::number(magnitude) + 's';
}

// A value for a placeholder's option, with its quotes escaped.
QString option(const QString &value) {
    return QString(value).replace('"', "\\\"");
}

QString scalar(const QVariant &value) {
    return value.typeId() == QMetaType::QString ? value.toString() : QString();
}

QStringList strings(const QVariant &value) {
    QStringList out;
    if (value.typeId() == QMetaType::QString)
        return {value.toString()};
    for (const QVariant &item : value.toList())
        if (item.typeId() == QMetaType::QString)
            out << item.toString();
    return out;
}

// A name for a match that has no label: its trigger, or its text's start.
QString nameFor(const QString &label, const QStringList &triggers, const QString &text) {
    if (!label.trimmed().isEmpty())
        return label.trimmed();
    if (!triggers.isEmpty())
        return triggers.first();
    QString first = text.section('\n', 0, 0).trimmed();
    if (first.size() > 40)
        first = first.left(39) + QStringLiteral("…");
    return first;
}

// An espanso variable as Omago's placeholder; nothing for one it has no
// match for.
std::optional<QString> placeholderFor(const QString &name, const QVariantMap &var, QString *why) {
    const QString type = scalar(var.value("type"));
    const QVariantMap params = var.value("params").toMap();
    if (type == "clipboard")
        return QStringLiteral("{clipboard}");
    if (type == "date") {
        QString out = QStringLiteral("{date");
        const QString format = scalar(params.value("format"));
        if (!format.isEmpty())
            out += QStringLiteral(" format=\"%1\"").arg(option(Transfer::fromStrftime(format)));
        bool ok = false;
        const qint64 offset = scalar(params.value("offset")).toLongLong(&ok);
        if (ok && offset != 0)
            out += QStringLiteral(" offset=\"%1\"").arg(offsetText(offset));
        const QString locale = scalar(params.value("locale"));
        if (!locale.isEmpty())
            out += QStringLiteral(" locale=\"%1\"").arg(option(locale));
        return out + "}";
    }
    if (type == "echo")
        return scalar(params.value("echo"));
    if (type == "choice") {
        QStringList values;
        for (const QVariant &value : params.value("values").toList()) {
            if (value.typeId() == QMetaType::QString)
                values << value.toString();
            else
                values << scalar(value.toMap().value("id", value.toMap().value("label")));
        }
        values.removeAll(QString());
        if (values.isEmpty()) {
            *why = QStringLiteral("its choice {{%1}} has no values").arg(name);
            return std::nullopt;
        }
        return QStringLiteral("{argument name=\"%1\" options=\"%2\"}").arg(option(name), option(values.join(", ")));
    }
    if (type == "shell" || type == "script")
        *why = QStringLiteral("{{%1}} runs a %2, which a snippet doesn't").arg(name, type);
    else if (type.isEmpty())
        *why = QStringLiteral("{{%1}} isn't defined in the file").arg(name);
    else
        *why = QStringLiteral("{{%1}} is espanso's %2, which Omago has no placeholder for").arg(name, type);
    return std::nullopt;
}

QString quote(const QString &what) {
    return QStringLiteral("\u201c%1\u201d").arg(what);
}

} // namespace

QString Transfer::fromStrftime(const QString &format) {
    QString out;
    QString pending;
    for (int i = 0; i < format.size(); ++i) {
        if (format[i] != '%' || i + 1 >= format.size()) {
            pending += format[i];
            continue;
        }
        QChar c = format[++i];
        // chrono's padding flags: %-d without a zero, %_d with a space.
        bool unpadded = false;
        if ((c == '-' || c == '_' || c == '0') && i + 1 < format.size()) {
            unpadded = c != '0';
            c = format[++i];
        }
        if (c == '%' || c == 'n' || c == 't') {
            pending += c == '%' ? QChar('%') : c == 'n' ? QChar('\n') : QChar('\t');
            continue;
        }
        const auto found = strftimeTable().constFind(c);
        if (found == strftimeTable().constEnd()) {
            pending += '%';
            pending += c;
            continue;
        }
        out += literal(pending);
        pending.clear();
        QString pattern = *found;
        if (unpadded && pattern.size() == 2 && pattern[0] == pattern[1])
            pattern.chop(1);
        out += pattern;
    }
    return out + literal(pending);
}

QString Transfer::toStrftime(const QString &pattern) {
    QString out;
    for (int i = 0; i < pattern.size();) {
        const QChar c = pattern[i];
        if (c == '\'') {
            // 'literal', and '' for a quote.
            if (i + 1 < pattern.size() && pattern[i + 1] == '\'') {
                out += '\'';
                i += 2;
                continue;
            }
            ++i;
            while (i < pattern.size()) {
                if (pattern[i] == '\'') {
                    if (i + 1 < pattern.size() && pattern[i + 1] == '\'') {
                        out += '\'';
                        i += 2;
                        continue;
                    }
                    ++i;
                    break;
                }
                out += pattern[i] == '%' ? QStringLiteral("%%") : QString(pattern[i]);
                ++i;
            }
            continue;
        }
        if (!c.isLetter() || c.unicode() > 127) {
            out += c == '%' ? QStringLiteral("%%") : QString(c);
            ++i;
            continue;
        }
        int run = 1;
        while (i + run < pattern.size() && pattern[i + run] == c)
            ++run;
        i += run;
        switch (c.unicode()) {
        case 'y': out += run == 2 ? "%y" : "%Y"; break;
        case 'M': case 'L': out += run >= 4 ? "%B" : run == 3 ? "%b" : run == 2 ? "%m" : "%-m"; break;
        case 'd': out += run >= 2 ? "%d" : "%-d"; break;
        case 'E': case 'c': out += run >= 4 ? "%A" : "%a"; break;
        case 'H': out += run >= 2 ? "%H" : "%-H"; break;
        case 'h': out += run >= 2 ? "%I" : "%-I"; break;
        case 'm': out += run >= 2 ? "%M" : "%-M"; break;
        case 's': out += run >= 2 ? "%S" : "%-S"; break;
        case 'a': out += "%p"; break;
        case 'D': out += "%j"; break;
        case 'z': out += "%Z"; break;
        case 'Z': case 'x': case 'X': out += "%z"; break;
        default: out += QString(run, c); break;
        }
    }
    return out;
}

Transfer::Found Transfer::fromRaycastSnippets(const QByteArray &json) {
    Found out;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) {
        out.problems << QStringLiteral("it is no list of Raycast snippets: %1")
                            .arg(error.error != QJsonParseError::NoError ? error.errorString() : QStringLiteral("not a list"));
        return out;
    }
    for (const QJsonValue &value : document.array()) {
        const QJsonObject object = value.toObject();
        const QString text = object.value("text").toString();
        const QString keyword = object.value("keyword").toString().trimmed();
        if (text.isEmpty()) {
            out.problems << QStringLiteral("%1 has no text").arg(quote(object.value("name").toString()));
            continue;
        }
        out.snippets << Snippets::Snippet{QString(), QString(),
                                          nameFor(object.value("name").toString(), keyword.isEmpty() ? QStringList() : QStringList{keyword}, text),
                                          keyword, text};
    }
    return out;
}

QByteArray Transfer::toRaycastSnippets(const QList<Snippets::Snippet> &snippets) {
    QJsonArray array;
    for (const Snippets::Snippet &snippet : snippets) {
        QJsonObject object{{"name", snippet.name}, {"text", snippet.text}};
        if (!snippet.keyword.isEmpty())
            object.insert("keyword", snippet.keyword);
        array << object;
    }
    return QJsonDocument(array).toJson(QJsonDocument::Indented).trimmed();
}

QList<Quicklinks::Link> Transfer::fromRaycastQuicklinks(const QByteArray &json, QString *error) {
    QJsonParseError parse;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isArray()) {
        if (error)
            *error = QStringLiteral("it is no list of Raycast quicklinks: %1")
                         .arg(parse.error != QJsonParseError::NoError ? parse.errorString() : QStringLiteral("not a list"));
        return {};
    }
    QList<Quicklinks::Link> links;
    for (const QJsonValue &value : document.array()) {
        const QJsonObject object = value.toObject();
        Quicklinks::Link link;
        link.name = object.value("name").toString().trimmed();
        link.link = object.value("link").toString().trimmed();
        if (link.name.isEmpty() || link.link.isEmpty())
            continue;
        // Raycast's names a Mac app; Omago's own ways are kept.
        const QString openWith = object.value("openWith").toString();
        if (openWith == "browser" || openWith == "private" || openWith == "webapp")
            link.openWith = openWith;
        links << link;
    }
    Quicklinks::assignIds(&links);
    return links;
}

QByteArray Transfer::toRaycastQuicklinks(const QList<Quicklinks::Link> &links) {
    QJsonArray array;
    for (const Quicklinks::Link &link : links)
        array << QJsonObject{{"name", link.name}, {"link", link.link}};
    return QJsonDocument(array).toJson(QJsonDocument::Indented).trimmed();
}

Transfer::Found Transfer::fromEspanso(const QString &yaml, const QString &file) {
    Found out;
    QString error;
    const QVariant document = Yaml::read(yaml, &error);
    if (!error.isEmpty()) {
        out.problems << QStringLiteral("%1 could not be read: %2").arg(file, error);
        return out;
    }
    const QVariantMap top = document.toMap();
    QHash<QString, QVariantMap> globals;
    for (const QVariant &var : top.value("global_vars").toList())
        globals.insert(scalar(var.toMap().value("name")), var.toMap());
    if (top.contains("imports"))
        out.problems << QStringLiteral("%1 imports other files, which are only read when named themselves").arg(file);

    static const QRegularExpression variable(QStringLiteral("\\{\\{\\s*([\\w.-]+)\\s*\\}\\}"));
    for (const QVariant &item : top.value("matches").toList()) {
        const QVariantMap match = item.toMap();
        QStringList triggers = strings(match.value("trigger"));
        triggers += strings(match.value("triggers"));
        const QString label = scalar(match.value("label"));
        const QString what = file + ": " + quote(label.isEmpty() ? triggers.value(0) : label);
        if (match.contains("regex")) {
            out.problems << QStringLiteral("%1 is a regex match, which a snippet can't be").arg(what);
            continue;
        }
        QString text;
        if (match.contains("replace"))
            text = scalar(match.value("replace"));
        else if (match.contains("markdown"))
            text = scalar(match.value("markdown"));
        else if (match.contains("html"))
            text = scalar(match.value("html"));
        if (text.isEmpty()) {
            out.problems << (match.contains("image_path") ? QStringLiteral("%1 is an image, which a snippet can't be").arg(what)
                             : match.contains("form")     ? QStringLiteral("%1 is a form, which a snippet can't be").arg(what)
                                                          : QStringLiteral("%1 has no text").arg(what));
            continue;
        }
        QHash<QString, QVariantMap> vars = globals;
        for (const QVariant &var : match.value("vars").toList())
            vars.insert(scalar(var.toMap().value("name")), var.toMap());

        // Its variables as placeholders, and its cursor.
        QString converted;
        qsizetype last = 0;
        QStringList unmatched;
        for (auto it = variable.globalMatch(text); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            converted += text.mid(last, m.capturedStart() - last);
            last = m.capturedEnd();
            QString why;
            const std::optional<QString> placeholder = placeholderFor(m.captured(1), vars.value(m.captured(1)), &why);
            if (placeholder) {
                converted += *placeholder;
            } else {
                converted += m.captured(0);
                unmatched << why;
            }
        }
        converted += text.mid(last);
        converted.replace(QStringLiteral("$|$"), QStringLiteral("{cursor}"));
        for (const QString &why : std::as_const(unmatched))
            out.problems << QStringLiteral("%1: %2; it is kept as written").arg(what, why);
        out.snippets << Snippets::Snippet{QString(), QString(), nameFor(label, triggers, text), triggers.value(0), converted};
    }
    return out;
}

QString Transfer::toEspanso(const QList<Snippets::Snippet> &snippets) {
    QStringList without;
    QStringList approximate;
    QString matches;
    for (const Snippets::Snippet &snippet : snippets) {
        if (snippet.keyword.isEmpty()) {
            without << snippet.name;
            continue;
        }
        QString replace;
        QString vars;
        bool clipboard = false;
        int dates = 0;
        bool exact = true;
        for (const Placeholders::Token &token : Placeholders::parse(snippet.text)) {
            if (token.name.isEmpty()) {
                replace += token.text;
            } else if (token.name == "cursor") {
                replace += QStringLiteral("$|$");
            } else if (token.name == "clipboard" && token.options.isEmpty() && token.modifiers.isEmpty()) {
                replace += QStringLiteral("{{clipboard}}");
                if (!clipboard)
                    vars += QStringLiteral("      - name: clipboard\n        type: clipboard\n");
                clipboard = true;
            } else if ((token.name == "date" || token.name == "time" || token.name == "datetime" || token.name == "day")
                       && token.modifiers.isEmpty() && !token.options.contains("locale")
                       && (!token.options.contains("offset") || offsetSeconds(token.options.value("offset")))) {
                const QString pattern = token.options.value("format");
                const QString format = !pattern.isEmpty()         ? toStrftime(pattern)
                                       : token.name == "date"     ? QStringLiteral("%x")
                                       : token.name == "time"     ? QStringLiteral("%X")
                                       : token.name == "datetime" ? QStringLiteral("%c")
                                                                  : QStringLiteral("%A");
                const QString name = QStringLiteral("date%1").arg(++dates);
                replace += "{{" + name + "}}";
                vars += QStringLiteral("      - name: %1\n        type: date\n        params:\n          format: %2\n")
                            .arg(name, Yaml::quoted(format));
                if (token.options.contains("offset"))
                    vars += QStringLiteral("          offset: %1\n").arg(*offsetSeconds(token.options.value("offset")));
            } else {
                replace += token.text;
                exact = false;
            }
        }
        if (!exact)
            approximate << snippet.name;
        matches += QStringLiteral("  - trigger: %1\n    label: %2\n    replace: %3\n")
                       .arg(Yaml::quoted(snippet.keyword), Yaml::quoted(snippet.name), Yaml::quoted(replace));
        if (!vars.isEmpty())
            matches += QStringLiteral("    vars:\n") + vars;
    }
    QString out = QStringLiteral("# Snippets exported from Omago.\n");
    if (!without.isEmpty())
        out += QStringLiteral("# Left out, with no keyword to trigger them: %1\n").arg(without.join(", "));
    if (!approximate.isEmpty())
        out += QStringLiteral("# With placeholders espanso has no match for, kept as written: %1\n").arg(approximate.join(", "));
    return out + (matches.isEmpty() ? QStringLiteral("matches: []\n") : QStringLiteral("matches:\n") + matches);
}

Transfer::Report Transfer::importSnippets(const QString &path, SnippetSource *source) {
    Report report;
    const QFileInfo info(path);
    if (!info.exists() || !source) {
        report.problems << QStringLiteral("%1 isn't there").arg(path);
        return report;
    }
    Found found;
    auto readText = [&](const QString &file, QByteArray *contents) {
        QFile in(file);
        if (!in.open(QIODevice::ReadOnly)) {
            report.problems << QStringLiteral("%1 could not be read: %2").arg(file, in.errorString());
            return false;
        }
        *contents = in.readAll();
        return true;
    };
    if (info.isDir()) {
        // espanso's match folder: every file in it and below, but those
        // starting with _, which espanso only reads when imported.
        QStringList files;
        QDirIterator it(path, {"*.yml", "*.yaml"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString file = it.next();
            if (!QFileInfo(file).fileName().startsWith('_'))
                files << file;
        }
        files.sort();
        for (const QString &file : std::as_const(files)) {
            QByteArray contents;
            if (!readText(file, &contents))
                continue;
            const Found one = fromEspanso(QString::fromUtf8(contents), QDir(path).relativeFilePath(file));
            found.snippets += one.snippets;
            found.problems += one.problems;
            report.read = true;
        }
        if (files.isEmpty())
            report.problems << QStringLiteral("%1 has no espanso match files").arg(path);
    } else {
        QByteArray contents;
        if (!readText(path, &contents))
            return report;
        report.read = true;
        const QString suffix = info.suffix().toLower();
        found = suffix == "yml" || suffix == "yaml" ? fromEspanso(QString::fromUtf8(contents), info.fileName())
                                                    : fromRaycastSnippets(contents);
    }
    report.problems += found.problems;

    // What is here already, by name and text, is left alone.
    QSet<QString> here;
    for (const Snippets::Snippet &snippet : source->snippets())
        here << snippet.name + '\n' + snippet.text;
    for (const Snippets::Snippet &snippet : std::as_const(found.snippets)) {
        const QString key = snippet.name + '\n' + snippet.text;
        if (here.contains(key)) {
            ++report.existing;
            continue;
        }
        QString error;
        if (source->create(snippet.name, snippet.text, &error, snippet.keyword).isEmpty()) {
            report.problems << QStringLiteral("%1 could not be saved: %2").arg(quote(snippet.name), error);
            continue;
        }
        here << key;
        ++report.added;
    }
    return report;
}

Transfer::Report Transfer::importQuicklinks(const QString &path, QuicklinkStore *store) {
    Report report;
    QFile in(path);
    if (!store || !in.open(QIODevice::ReadOnly)) {
        report.problems << QStringLiteral("%1 could not be read: %2").arg(path, in.errorString());
        return report;
    }
    report.read = true;
    QString error;
    const QList<Quicklinks::Link> links = fromRaycastQuicklinks(in.readAll(), &error);
    if (!error.isEmpty()) {
        report.problems << error;
        return report;
    }
    report.added = store->merge(links);
    if (report.added == 0 && !links.isEmpty() && !store->problem().isEmpty())
        report.problems << QStringLiteral("the quicklinks could not be saved: %1").arg(store->problem());
    report.existing = int(links.size()) - report.added;
    return report;
}

QString Transfer::summary(const Report &report, const QString &what, const QString &path) {
    QStringList lines;
    if (report.read) {
        lines << QStringLiteral("Imported %1 %2 from %3").arg(report.added).arg(what, path)
                     + (report.existing > 0 ? QStringLiteral(" (%1 were here already)").arg(report.existing) : QString());
    }
    for (const QString &problem : report.problems)
        lines << (report.read ? QStringLiteral("Note: %1") : QStringLiteral("%1")).arg(problem);
    return lines.join('\n');
}
