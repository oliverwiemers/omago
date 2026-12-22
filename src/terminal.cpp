#include "terminal.h"

#include <QStringList>
#include <QVariantMap>

namespace {

QString hex(int r, int g, int b) { return QStringLiteral("#%1%2%3").arg(r, 2, 16, QChar('0')).arg(g, 2, 16, QChar('0')).arg(b, 2, 16, QChar('0')); }

// xterm's 256 colours past the first 16: a 6×6×6 cube, then greys.
QString color256(int n) {
    if (n < 16)
        return QString::number(n);
    if (n < 232) {
        const int i = n - 16;
        auto level = [](int v) { return v == 0 ? 0 : 55 + 40 * v; };
        return hex(level(i / 36), level(i / 6 % 6), level(i % 6));
    }
    const int grey = 8 + 10 * (n - 232);
    return hex(grey, grey, grey);
}

// Whether `escape` is a whole sequence yet: CSI ends with a final byte, OSC
// with BEL or ESC \, any other with its second character.
bool complete(const QString &escape) {
    if (escape.size() < 2)
        return false;
    if (escape[1] == '[') {
        const QChar last = escape.back();
        return escape.size() > 2 && last.unicode() >= 0x40 && last.unicode() <= 0x7e;
    }
    if (escape[1] == ']')
        return escape.endsWith(QChar(0x07)) || escape.endsWith(QStringLiteral("\x1b\\"));
    return true;
}

} // namespace

QVariant TerminalModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_lines.size())
        return {};
    const QList<Run> &line = m_lines[index.row()];
    if (role == TextRole) {
        QString text;
        for (const Run &run : line)
            text += run.text;
        return text;
    }
    if (role == RunsRole) {
        QVariantList runs;
        for (const Run &run : line)
            runs << QVariantMap{{"text", run.text}, {"color", run.color}, {"bold", run.bold}};
        return runs;
    }
    return {};
}

QHash<int, QByteArray> TerminalModel::roleNames() const { return {{TextRole, "text"}, {RunsRole, "runs"}}; }

void TerminalModel::clear() {
    beginResetModel();
    m_lines.clear();
    m_decoder.resetState();
    m_escape.clear();
    m_carriage = false;
    m_lineEnded = false;
    m_color.clear();
    m_bold = false;
    endResetModel();
    emit countChanged();
}

void TerminalModel::append(const QByteArray &data) {
    const int before = int(m_lines.size());
    const QString text = m_decoder.decode(data);
    for (const QChar c : text) {
        if (!m_escape.isEmpty()) {
            m_escape += c;
            if (complete(m_escape)) {
                apply(m_escape);
                m_escape.clear();
            }
            continue;
        }
        if (c == QChar(0x1b))
            m_escape = c;
        else if (c == '\n')
            newLine();
        else if (c == '\r')
            m_carriage = true;
        else if (c == '\b') {
            if (!m_lineEnded && !m_lines.isEmpty() && !m_lines.last().isEmpty()) {
                m_lines.last().last().text.chop(1);
                if (m_lines.last().last().text.isEmpty())
                    m_lines.last().removeLast();
            }
        } else if (c == '\t') {
            // A tab goes to the next stop, every eight columns, as spaces.
            int column = 0;
            if (!m_carriage && !m_lineEnded && !m_lines.isEmpty())
                for (const Run &run : std::as_const(m_lines.last()))
                    column += int(run.text.size());
            for (int i = column % TabWidth; i < TabWidth; ++i)
                put(' ');
        } else if (c.unicode() >= 0x20)
            put(c);
    }
    // Rows past the end, then the rows that changed: whole lines are
    // announced once each, however many pieces they came in.
    const int after = int(m_lines.size());
    if (after > before) {
        if (before > 0)
            emit dataChanged(index(before - 1), index(before - 1));
        beginInsertRows({}, before, after - 1);
        endInsertRows();
    } else if (after > 0) {
        emit dataChanged(index(after - 1), index(after - 1));
    }
    if (m_lines.size() > MaxLines) {
        const int drop = int(m_lines.size()) - MaxLines;
        beginRemoveRows({}, 0, drop - 1);
        m_lines.remove(0, drop);
        endRemoveRows();
    }
    if (after != before)
        emit countChanged();
}

void TerminalModel::put(QChar c) {
    if (m_lines.isEmpty() || m_lineEnded)
        m_lines.append(QList<Run>());
    m_lineEnded = false;
    QList<Run> &line = m_lines.last();
    if (m_carriage) {
        // Text after a lone carriage return starts the line over.
        line.clear();
        m_carriage = false;
    }
    if (line.isEmpty() || line.last().color != m_color || line.last().bold != m_bold)
        line.append(Run{QString(), m_color, m_bold});
    line.last().text += c;
}

void TerminalModel::newLine() {
    // The next line starts with its first character, so output that ends
    // with a newline shows no empty line after it; a second newline does.
    if (m_lines.isEmpty() || m_lineEnded)
        m_lines.append(QList<Run>());
    m_carriage = false;
    m_lineEnded = true;
}

void TerminalModel::apply(const QString &sequence) {
    // Only colours and bold (SGR, ESC [ … m) mean something here.
    if (sequence.size() < 3 || sequence[1] != '[' || sequence.back() != 'm')
        return;
    const QStringList parts = sequence.mid(2, sequence.size() - 3).split(';');
    for (int i = 0; i < parts.size(); ++i) {
        const int code = parts[i].isEmpty() ? 0 : parts[i].toInt();
        if (code == 0) {
            m_color.clear();
            m_bold = false;
        } else if (code == 1) {
            m_bold = true;
        } else if (code == 22) {
            m_bold = false;
        } else if (code >= 30 && code <= 37) {
            m_color = QString::number(code - 30);
        } else if (code >= 90 && code <= 97) {
            m_color = QString::number(code - 90 + 8);
        } else if (code == 39) {
            m_color.clear();
        } else if (code == 38 || code == 48) {
            // An extended colour: 5;n or 2;r;g;b. Backgrounds are skipped.
            const int kind = parts.value(i + 1).toInt();
            if (kind == 5) {
                if (code == 38)
                    m_color = color256(parts.value(i + 2).toInt());
                i += 2;
            } else if (kind == 2) {
                if (code == 38)
                    m_color = hex(parts.value(i + 2).toInt(), parts.value(i + 3).toInt(), parts.value(i + 4).toInt());
                i += 4;
            }
        }
    }
}

QString TerminalModel::text() const {
    QStringList lines;
    for (const QList<Run> &line : m_lines) {
        QString text;
        for (const Run &run : line)
            text += run.text;
        lines << text;
    }
    return lines.join('\n');
}
