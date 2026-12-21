#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include "config.h"

class Surface;

// One line of the list: a section heading or something to act on.
struct Row {
    enum Kind { Section, Item };
    Kind kind = Item;
    QString id;       // the candidate's id (app:firefox); a section's own name (applications)
    QString title;    // as shown; a section's is translated from its id
    QString subtitle;
    QString icon;     // an icon theme name, a path, or "text:<characters>"
    QString type;     // what it is (application, command, window), shown on the right
    QString action;   // what ↵ does (open-application, switch-to-window)

    static Row section(const QString &name);
};

// The rows as QML lists them. An update changes rows in place where it can,
// so the delegates on screen stay and nothing flickers (omacast's Rows.js).
class RowsModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role { KindRole = Qt::UserRole + 1, IdRole, TitleRole, SubtitleRole, IconRole, TypeRole };

    explicit RowsModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    const QList<Row> &rows() const { return m_rows; }
    void setRows(const QList<Row> &rows);
    // The language changed: every translated text is read again.
    void retranslate();

private:
    QList<Row> m_rows;
};

// What the window shows and the keys do to it. The window itself (where it
// is, whether it has the keyboard) is the Surface's.
class Launcher : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(RowsModel *rows READ rows CONSTANT)
    Q_PROPERTY(int selected READ selected NOTIFY selectedChanged)
    Q_PROPERTY(QString primaryAction READ primaryAction NOTIFY selectedChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY settingsChanged)
    Q_PROPERTY(bool compact READ compact NOTIFY compactChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    explicit Launcher(QObject *parent = nullptr);

    // Without one (a test of this alone), shown is all there is.
    void setSurface(Surface *surface) { m_surface = surface; }

    bool shown() const { return m_shown; }
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    RowsModel *rows() { return &m_rows; }
    int selected() const { return m_selected; }
    QString primaryAction() const;
    double zoom() const { return m_config.zoom; }
    bool compact() const { return m_config.mode == "compact" && m_query.isEmpty(); }
    QString problem() const { return m_problems.value(0); }

    void setRows(const QList<Row> &rows);
    void setConfig(const Config &config, const QStringList &problems);
    const Config &config() const { return m_config; }

    // `clientClock` is when the client that asked started, if it said.
    Q_INVOKABLE void show(qint64 clientClock = 0);
    Q_INVOKABLE void hide();
    Q_INVOKABLE void toggle(qint64 clientClock = 0);
    // Moves the selection by `delta` rows, past the headings, stopping at
    // the ends.
    Q_INVOKABLE void move(int delta);
    Q_INVOKABLE void select(int row);
    // ↵ on the selected row.
    Q_INVOKABLE void activate();
    // Esc: the query goes first, then the window.
    Q_INVOKABLE void escape();
    // A click beside the card.
    Q_INVOKABLE void clickedOutside();

    // The language changed: translated texts are read again.
    void retranslate();

signals:
    void shownChanged();
    void queryChanged();
    void selectedChanged();
    void settingsChanged();
    void compactChanged();
    void problemChanged();
    // ↵ on a row; what it does is the row's action.
    void activated(const QString &id, const QString &action);

private:
    int firstSelectable() const;
    void setSelected(int row);

    Surface *m_surface = nullptr;
    bool m_shown = false;
    QString m_query;
    RowsModel m_rows;
    int m_selected = -1;
    Config m_config;
    QStringList m_problems;
};
