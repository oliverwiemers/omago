#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <QStringDecoder>
#include <QVariantList>

// A program's output as a terminal would show it, built from the bytes as
// they come: lines of runs that keep ANSI's colours and bold. A carriage
// return rewrites its line, as progress bars expect; other cursor
// movements are dropped. QML draws each line's runs in the theme's colours.
class TerminalModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCountProperty NOTIFY countChanged)

public:
    enum Role { TextRole = Qt::UserRole + 1, RunsRole };
    struct Run {
        QString text;
        // "" the default, "0".."15" a palette colour, or "#rrggbb".
        QString color;
        bool bold = false;
    };

    explicit TerminalModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_lines.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void clear();
    void append(const QByteArray &data);
    // Everything shown, as plain text.
    QString text() const;
    QList<QList<Run>> lines() const { return m_lines; }

    // Older lines are let go past this many.
    static constexpr int MaxLines = 10000;
    static constexpr int TabWidth = 8;

signals:
    void countChanged();

private:
    int rowCountProperty() const { return int(m_lines.size()); }
    void put(QChar c);
    void newLine();
    void apply(const QString &sequence);

    QList<QList<Run>> m_lines;
    QStringDecoder m_decoder{QStringDecoder::Utf8};
    QString m_escape; // an escape sequence cut by a chunk's end
    bool m_carriage = false;
    bool m_lineEnded = false; // a newline came, and nothing after it yet
    QString m_color;
    bool m_bold = false;
};
