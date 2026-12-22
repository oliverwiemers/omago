#include "yaml.h"

#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace {

int indentOf(const QString &line) {
    int i = 0;
    while (i < line.size() && line[i] == ' ')
        ++i;
    return i;
}

bool ignorable(const QString &line) {
    const QString text = line.trimmed();
    return text.isEmpty() || text.startsWith('#');
}

bool isItem(const QString &text) {
    return text == "-" || text.startsWith("- ");
}

// Plain text up to a comment: a # at the start or after a space.
QString withoutComment(const QString &text) {
    for (int i = 0; i < text.size(); ++i)
        if (text[i] == '#' && (i == 0 || text[i - 1].isSpace()))
            return text.left(i).trimmed();
    return text.trimmed();
}

// Where a quoted scalar starting at `from` closes, or -1.
int closingQuote(const QString &text, int from) {
    const QChar quote = text[from];
    for (int i = from + 1; i < text.size(); ++i) {
        if (quote == '"' && text[i] == '\\') {
            ++i;
        } else if (text[i] == quote) {
            if (quote == '\'' && i + 1 < text.size() && text[i + 1] == '\'')
                ++i;
            else
                return i;
        }
    }
    return -1;
}

// The colon that ends a mapping key on a line, or -1 when the line is no
// "key: value".
int keyEnd(const QString &text) {
    if (text.startsWith('"') || text.startsWith('\'')) {
        const int close = closingQuote(text, 0);
        if (close < 0)
            return -1;
        const int colon = close + 1;
        return colon < text.size() && text[colon] == ':' && (colon + 1 == text.size() || text[colon + 1] == ' ') ? colon
                                                                                                               : -1;
    }
    if (text.startsWith('[') || text.startsWith('{') || text.startsWith('#') || text.startsWith('|')
        || text.startsWith('>'))
        return -1;
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] == '#' && i > 0 && text[i - 1] == ' ')
            return -1;
        if (text[i] == ':' && (i + 1 == text.size() || text[i + 1] == ' '))
            return i;
    }
    return -1;
}

// A double-quoted scalar's escape at `text[i]` (just after the backslash),
// added to `out`; false for one YAML doesn't have.
bool unescape(const QString &text, int &i, QString &out) {
    const QChar c = text[i];
    auto hex = [&](int digits) {
        if (i + digits >= text.size())
            return false;
        bool ok = false;
        const uint code = text.mid(i + 1, digits).toUInt(&ok, 16);
        if (!ok)
            return false;
        const char32_t point = char32_t(code);
        out += QString::fromUcs4(&point, 1);
        i += digits;
        return true;
    };
    switch (c.unicode()) {
    case 'n': out += '\n'; return true;
    case 't': case '\t': out += '\t'; return true;
    case 'r': out += '\r'; return true;
    case '0': out += QChar(0); return true;
    case 'a': out += QChar(7); return true;
    case 'b': out += QChar(8); return true;
    case 'e': out += QChar(0x1b); return true;
    case 'f': out += QChar(12); return true;
    case 'v': out += QChar(11); return true;
    case 'N': out += QChar(0x85); return true;
    case '_': out += QChar(0xa0); return true;
    case 'L': out += QChar(0x2028); return true;
    case 'P': out += QChar(0x2029); return true;
    case ' ': case '"': case '/': case '\\': out += c; return true;
    case 'x': return hex(2);
    case 'u': return hex(4);
    case 'U': return hex(8);
    default: return false;
    }
}

class Reader {
public:
    explicit Reader(const QString &text) : m_lines(text.split('\n')) {
        for (QString &line : m_lines)
            if (line.endsWith('\r'))
                line.chop(1);
    }

    QVariant document() {
        skip();
        // The document's start marker and directives.
        while (!atEnd() && (m_lines[m_at].startsWith("---") || m_lines[m_at].startsWith('%'))) {
            ++m_at;
            skip();
        }
        if (atEnd())
            return QVariantMap();
        QVariant value = node(indentOf(m_lines[m_at]));
        skip();
        if (!atEnd() && !m_lines[m_at].startsWith("..."))
            fail(QStringLiteral("unexpected text"));
        return m_error.isEmpty() ? value : QVariant();
    }
    QString error() const { return m_error; }

private:
    bool atEnd() const { return m_at >= m_lines.size(); }
    void skip() {
        while (!atEnd() && ignorable(m_lines[m_at]))
            ++m_at;
    }
    void fail(const QString &what, int line = -1) {
        if (m_error.isEmpty())
            m_error = QStringLiteral("line %1: %2").arg((line >= 0 ? line : m_at) + 1).arg(what);
    }

    QVariant node(int indent) {
        skip();
        if (atEnd())
            return {};
        const QString line = m_lines[m_at];
        const int at = indentOf(line);
        const QString text = line.mid(at);
        if (isItem(text))
            return sequence(at);
        if (keyEnd(text) >= 0)
            return mapping(at);
        return scalar(text, indent - 1);
    }

    QVariant sequence(int indent) {
        QVariantList list;
        while (m_error.isEmpty()) {
            skip();
            if (atEnd())
                break;
            const QString line = m_lines[m_at];
            const int at = indentOf(line);
            if (at > indent)
                fail(QStringLiteral("unexpected indentation"));
            if (at != indent || !isItem(line.mid(at)))
                break;
            int content = at + 1;
            while (content < line.size() && line[content] == ' ')
                ++content;
            const QString rest = line.mid(content);
            if (rest.isEmpty() || rest.startsWith('#')) {
                ++m_at;
                skip();
                list << (!atEnd() && indentOf(m_lines[m_at]) > indent ? node(indentOf(m_lines[m_at])) : QVariant());
            } else if (isItem(rest) || keyEnd(rest) >= 0) {
                // "- key: value": a mapping that starts on this line, at
                // the column after the dash.
                m_lines[m_at] = QString(content, ' ') + rest;
                list << node(content);
            } else {
                list << scalar(rest, indent);
            }
        }
        return list;
    }

    QVariant mapping(int indent) {
        QVariantMap map;
        while (m_error.isEmpty()) {
            skip();
            if (atEnd())
                break;
            const QString line = m_lines[m_at];
            const int at = indentOf(line);
            if (at > indent)
                fail(QStringLiteral("unexpected indentation"));
            if (at != indent || isItem(line.mid(at)))
                break;
            const QString text = line.mid(at);
            const int colon = keyEnd(text);
            if (colon < 0) {
                fail(QStringLiteral("a key was expected"));
                break;
            }
            QString key = text.left(colon).trimmed();
            if (key.startsWith('"') || key.startsWith('\''))
                key = quotedLine(key);
            const QString rest = text.mid(colon + 1).trimmed();
            if (rest.isEmpty() || rest.startsWith('#')) {
                ++m_at;
                skip();
                if (atEnd()) {
                    map.insert(key, QVariant());
                    break;
                }
                const int next = indentOf(m_lines[m_at]);
                if (next > indent)
                    map.insert(key, node(next));
                else if (next == indent && isItem(m_lines[m_at].mid(next)))
                    map.insert(key, sequence(indent));
                else
                    map.insert(key, QVariant());
            } else {
                map.insert(key, scalar(rest, indent));
            }
        }
        return map;
    }

    // A quoted key, all on its line.
    static QString quotedLine(const QString &text) {
        QString out;
        if (text.startsWith('\'')) {
            for (int i = 1; i < text.size() - 1; ++i) {
                out += text[i];
                if (text[i] == '\'' && i + 1 < text.size() - 1 && text[i + 1] == '\'')
                    ++i;
            }
            return out;
        }
        for (int i = 1; i < text.size() - 1; ++i) {
            if (text[i] == '\\' && i + 1 < text.size() - 1) {
                ++i;
                unescape(text, i, out);
            } else {
                out += text[i];
            }
        }
        return out;
    }

    // The value starting with `text` on the current line; lines after it
    // belong to it while they are indented past `parent`.
    QVariant scalar(const QString &text, int parent) {
        if (text.startsWith('|') || text.startsWith('>'))
            return block(withoutComment(text), parent);
        if (text.startsWith('"') || text.startsWith('\''))
            return quoted(text);
        if (text.startsWith('[') || text.startsWith('{'))
            return flow(text);
        // A plain scalar, folded over the lines indented past its parent.
        QString value = withoutComment(text);
        ++m_at;
        while (!atEnd() && !ignorable(m_lines[m_at]) && indentOf(m_lines[m_at]) > parent
               && keyEnd(m_lines[m_at].trimmed()) < 0 && !isItem(m_lines[m_at].trimmed())) {
            value += ' ' + withoutComment(m_lines[m_at]);
            ++m_at;
        }
        return value;
    }

    QVariant block(const QString &header, int parent) {
        const bool folded = header.startsWith('>');
        const QChar chomp = header.contains('-') ? QChar('-') : header.contains('+') ? QChar('+') : QChar();
        int explicitIndent = 0;
        for (const QChar c : header)
            if (c.isDigit())
                explicitIndent = c.digitValue();
        ++m_at;
        QStringList lines;
        int indent = explicitIndent > 0 ? std::max(parent, 0) + explicitIndent : -1;
        while (!atEnd()) {
            const QString line = m_lines[m_at];
            if (line.trimmed().isEmpty()) {
                lines << QString();
                ++m_at;
                continue;
            }
            const int at = indentOf(line);
            if (indent < 0) {
                if (at <= parent)
                    break;
                indent = at;
            }
            if (at < indent)
                break;
            lines << line.mid(indent);
            ++m_at;
        }
        int trailing = 0;
        while (!lines.isEmpty() && lines.constLast().isEmpty()) {
            lines.removeLast();
            ++trailing;
        }
        QString value;
        if (folded) {
            bool text = false;
            for (const QString &line : std::as_const(lines)) {
                if (line.isEmpty()) {
                    value += '\n';
                    text = false;
                } else {
                    if (text)
                        value += ' ';
                    value += line;
                    text = true;
                }
            }
        } else {
            value = lines.join('\n');
        }
        if (lines.isEmpty())
            return chomp == '+' ? QString(trailing, '\n') : QString();
        if (chomp == '-')
            return value;
        if (chomp == '+')
            return value + QString(trailing + 1, '\n');
        return value + '\n';
    }

    // A quoted scalar, over as many lines as it takes: a line break is a
    // space, an empty line a newline.
    QVariant quoted(const QString &first) {
        const int start = m_at;
        const QChar quote = first[0];
        QString value;
        QString line = first;
        int i = 1;
        while (true) {
            bool closed = false;
            bool joined = false;
            for (; i < line.size(); ++i) {
                const QChar c = line[i];
                if (quote == '"' && c == '\\') {
                    if (i + 1 == line.size()) {
                        joined = true; // an escaped line break: no space
                        break;
                    }
                    ++i;
                    if (!unescape(line, i, value)) {
                        fail(QStringLiteral("unknown escape \\%1").arg(line[i]));
                        return QString();
                    }
                } else if (c == quote) {
                    if (quote == '\'' && i + 1 < line.size() && line[i + 1] == '\'') {
                        value += '\'';
                        ++i;
                    } else {
                        closed = true;
                        break;
                    }
                } else {
                    value += c;
                }
            }
            if (closed)
                break;
            ++m_at;
            if (!joined)
                while (value.endsWith(' ') || value.endsWith('\t'))
                    value.chop(1);
            int empty = 0;
            while (!atEnd() && m_lines[m_at].trimmed().isEmpty()) {
                ++empty;
                ++m_at;
            }
            if (atEnd()) {
                fail(QStringLiteral("a quote is not closed"), start);
                return QString();
            }
            if (empty > 0)
                value += QString(empty, '\n');
            else if (!joined)
                value += ' ';
            line = m_lines[m_at].trimmed();
            i = 0;
        }
        ++m_at;
        return value;
    }

    // A flow list or map, [a, b] or {k: v}, over as many lines as it takes.
    QVariant flow(const QString &first) {
        m_flowStart = m_at;
        QString text = first;
        auto balanced = [](const QString &s) {
            int depth = 0;
            for (int i = 0; i < s.size(); ++i) {
                if (s[i] == '"' || s[i] == '\'') {
                    const int close = closingQuote(s, i);
                    if (close < 0)
                        return false;
                    i = close;
                } else if (s[i] == '[' || s[i] == '{') {
                    ++depth;
                } else if (s[i] == ']' || s[i] == '}') {
                    --depth;
                } else if (s[i] == '#' && i > 0 && s[i - 1] == ' ') {
                    break;
                }
            }
            return depth <= 0;
        };
        ++m_at;
        while (!balanced(text) && !atEnd()) {
            text += ' ' + m_lines[m_at].trimmed();
            ++m_at;
        }
        int i = 0;
        const QVariant value = flowValue(text, i, false);
        return m_error.isEmpty() ? value : QVariant();
    }

    QVariant flowValue(const QString &s, int &i, bool key) {
        auto spaces = [&] {
            while (i < s.size() && s[i].isSpace())
                ++i;
        };
        spaces();
        if (i >= s.size()) {
            fail(QStringLiteral("a list or map is not closed"), m_flowStart);
            return {};
        }
        if (s[i] == '[' || s[i] == '{') {
            const bool list = s[i] == '[';
            const QChar end = list ? ']' : '}';
            ++i;
            QVariantList items;
            QVariantMap map;
            while (m_error.isEmpty()) {
                spaces();
                if (i < s.size() && s[i] == end) {
                    ++i;
                    break;
                }
                if (list) {
                    items << flowValue(s, i, false);
                } else {
                    const QString name = flowValue(s, i, true).toString();
                    spaces();
                    if (i < s.size() && s[i] == ':') {
                        ++i;
                        map.insert(name, flowValue(s, i, false));
                    } else {
                        map.insert(name, QVariant());
                    }
                }
                spaces();
                if (i < s.size() && s[i] == ',') {
                    ++i;
                } else if (i < s.size() && s[i] == end) {
                    ++i;
                    break;
                } else {
                    fail(QStringLiteral("a list or map is not closed"), m_flowStart);
                }
            }
            return list ? QVariant(items) : QVariant(map);
        }
        if (s[i] == '"' || s[i] == '\'') {
            const int close = closingQuote(s, i);
            if (close < 0) {
                fail(QStringLiteral("a quote is not closed"), m_flowStart);
                return {};
            }
            const QString value = quotedLine(s.mid(i, close - i + 1));
            i = close + 1;
            return value;
        }
        const int start = i;
        while (i < s.size() && s[i] != ',' && s[i] != ']' && s[i] != '}'
               && !(key && s[i] == ':' && (i + 1 == s.size() || s[i + 1] == ' ')))
            ++i;
        return s.mid(start, i - start).trimmed();
    }

    QStringList m_lines;
    int m_at = 0;
    int m_flowStart = 0;
    QString m_error;
};

} // namespace

QVariant Yaml::read(const QString &text, QString *error) {
    Reader reader(text);
    const QVariant value = reader.document();
    if (error)
        *error = reader.error();
    return value;
}

QString Yaml::quoted(const QString &text) {
    QString out = QStringLiteral("\"");
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '"': out += QStringLiteral("\\\""); break;
        case '\\': out += QStringLiteral("\\\\"); break;
        case '\n': out += QStringLiteral("\\n"); break;
        case '\t': out += QStringLiteral("\\t"); break;
        case '\r': out += QStringLiteral("\\r"); break;
        default:
            if (c.unicode() < 0x20 || c.unicode() == 0x7f)
                out += QStringLiteral("\\x%1").arg(int(c.unicode()), 2, 16, QChar(u'0'));
            else
                out += c;
        }
    }
    return out + '"';
}
