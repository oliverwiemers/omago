#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <functional>

#include "actions.h"
#include "catalogs.h"
#include "config.h"
#include "item.h"
#include "learning.h"

// The list under the three slots: whatever the focused slot is choosing from.
class ResultsModel : public QAbstractListModel {
    Q_OBJECT

public:
    struct Row {
        Item item;     // what the row stands for in the subject and target slots
        Action action; // and in the action slot
        QString title;
        QString subtitle;
        QString icon;
        QList<int> positions; // the letters of the title the query landed on
        QString key;          // the hidden key that fit instead of the title
        QString badge;        // the key that runs it, in Combo Mode
    };
    enum Role { Title = Qt::UserRole + 1, Subtitle, Icon, Positions, Key, Badge };

    explicit ResultsModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void set(const QList<Row> &rows);

private:
    QList<Row> m_rows;
};

// What the window shows and what the keys do. A command is a sentence of up
// to three parts, each picked in its own slot: a subject, an action, and for
// some actions a target. The window only draws this and passes the keys on.
class Launcher : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(int pane READ pane NOTIFY changed)
    Q_PROPERTY(QVariantList panes READ panes NOTIFY changed)
    Q_PROPERTY(QAbstractItemModel *results READ results CONSTANT)
    Q_PROPERTY(int index READ index NOTIFY changed)
    Q_PROPERTY(bool listShown READ listShown NOTIFY changed)
    Q_PROPERTY(bool editing READ editing NOTIFY changed)
    Q_PROPERTY(QString text READ text NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool failed READ failed NOTIFY changed)
    Q_PROPERTY(QString largeType READ largeType NOTIFY changed)
    Q_PROPERTY(QString crumbs READ crumbs NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString navigation READ navigation NOTIFY changed)
    // What Return and Ctrl+Return would do now, for the footer.
    Q_PROPERTY(QString returnHint READ returnHint NOTIFY changed)
    Q_PROPERTY(QString alternativeHint READ alternativeHint NOTIFY changed)

public:
    enum Pane { Subject, Verb, Target };

    Launcher(Catalogs *catalogs, Actions *actions, Learning *learning, QObject *parent = nullptr);

    // `error` is what is wrong with config.toml, shown until it is fixed.
    void setConfig(const Config &config, const QString &error = QString());
    // The time in milliseconds, for the typing timeout. Tests set their own.
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }

    bool shown() const { return m_shown; }
    QString mode() const;
    int pane() const { return m_pane; }
    QVariantList panes() const;
    QAbstractItemModel *results() { return &m_results; }
    int index() const;
    bool listShown() const;
    bool editing() const { return !m_combo && m_panes[m_pane].editing; }
    QString text() const { return m_panes[m_pane].text; }
    QString status() const;
    bool failed() const { return m_failed || (m_status.isEmpty() && !m_configError.isEmpty()); }
    QString largeType() const { return m_largeType; }
    QString crumbs() const;
    QString returnHint() const;
    QString alternativeHint() const;
    bool busy() const { return m_busy; }
    QString navigation() const { return m_config.navigation; }

    // A key from the window. False when it is the editor's to handle: in
    // Text Mode the letters, the arrows and the clipboard keys are.
    Q_INVOKABLE bool key(int key, int modifiers, const QString &text);
    // What the editor holds, in Text Mode.
    Q_INVOKABLE void setText(const QString &text);
    Q_INVOKABLE void focusPane(int pane);
    // A click on a row: pick it and run.
    Q_INVOKABLE void activate(int row);
    Q_INVOKABLE void setMode(const QString &mode);
    Q_INVOKABLE void quit() { emit quitRequested(); }
    // A title with the letters at these positions set off in `color`.
    Q_INVOKABLE QString highlighted(const QString &title, const QVariantList &positions, const QString &color) const;

    void type(const QString &text);
    void backspace(bool whole = false);
    void move(int delta);
    void commit();
    void commitAlternative();
    void escape();
    void enter();
    void leave();
    void nextPane();
    void previousPane();
    void stageCurrent();
    void grabSelection();
    void pasteClipboard();
    void copySelected();
    // The command as `bonito run …`, for a key binding: `bonito stage …`
    // when the target is still to be chosen. Empty when there is none.
    QString commandLine() const;
    void copyCommand();
    void repeatLast();
    void rescan();

    // What the command line asks for. Each answers with what went wrong, or
    // with nothing when it went well.
    QString stage(const QString &subject, const QString &action = QString(), const QString &target = QString());
    // Shows these to pick from, as `bonito pick` asks, and says what was
    // picked: false when the launcher was closed instead.
    using Picked = std::function<void(bool picked, const QStringList &values)>;
    void pick(const QList<Item> &items, const QString &prompt, Picked done);
    bool picking() const { return bool(m_picked); }
    // Shows the launcher in Text Mode holding this, or in Combo Mode.
    void open(const QString &mode, const QString &text = QString());
    QString run(const QString &subject, const QString &action = QString(), const QString &target = QString());

    Item current(int pane) const;
    QList<Item> subjects() const;
    Action action() const;

public slots:
    void summon();
    void dismiss();
    void toggle();

signals:
    void changed();
    void shownChanged();
    // The text changed from this side, so the editor has to take it over.
    void textReset();
    void helpRequested();
    void quitRequested();

private:
    int alternativeRow() const;
    void finishPick(bool picked, const QStringList &values);
    // Brings back the command run `steps` commands ago, counting from the
    // last; false when there is no such command left to bring back.
    bool recall(int steps, int direction);
    using Row = ResultsModel::Row;

    // One step into a folder or a source, and what to go back to.
    struct Frame {
        Item parent;
        QString query;
        int index = 0;
        // Reached by going up from an item, so going up again goes further.
        bool upward = false;
    };
    struct Slot {
        QString query;
        QString text;
        bool editing = false;
        // The rows were put here, not searched for, and stay until typing.
        bool held = false;
        // Nothing was found, and the rows are the Smart Links offering to
        // search for it instead.
        bool fallback = false;
        QList<Row> rows;
        int index = 0;
        QList<Frame> frames;
        qint64 lastKey = 0;
    };

    void reset();
    void publish();
    void refreshSubjects();
    void refreshActions();
    void refreshTarget();
    void refreshCombo();
    QList<Row> ranked(const QString &query, const QList<Item> &pool, bool learned) const;
    QList<Row> interpretations(const QString &text) const;
    QList<Row> opening() const;
    QList<Item> targetPool(const Action &action) const;
    static Row row(const Item &item);
    void hold(const QList<Item> &items);
    void select(int pane, const QString &id);
    // By value: the text is often the very query that starting over clears.
    void startText(QString text);
    void stopText();
    void fail(const QString &message);
    void perform(const Action &action, const QList<Item> &items, const Item &target, bool learn);
    void finished(const Action &action, const QList<Item> &items, const Item &target, const QString &query, bool learn,
                  const Outcome &outcome);
    void comboKey(const QString &key);
    void runBinding(const Config::Binding &binding);
    Item resolve(const QString &id) const;
    QString prepare(const QString &subject, const QString &action, const QString &target, Action *chosen, QList<Item> *items,
                    Item *aim) const;

    Catalogs *m_catalogs;
    Actions *m_actions;
    Learning *m_learning;
    Config m_config = Config::defaults();
    QString m_configError;
    std::function<qint64()> m_clock;

    ResultsModel m_results;
    Slot m_panes[3];
    int m_pane = Subject;
    QList<Item> m_staged;
    bool m_combo = false;
    QList<Config::Binding> m_bindings; // the keys at this level of Combo Mode
    QStringList m_trail;               // the groups entered to get here
    QList<Row> m_comboRows;
    int m_comboIndex = 0;
    int m_recalled = -1; // how far back ↑ has gone, or -1
    QList<Item> m_pickable; // what `bonito pick` was given
    QString m_pickPrompt;
    Picked m_picked;

    bool m_shown = false;
    bool m_revealed = true;
    QTimer m_reveal;
    QString m_status;
    bool m_failed = false;
    QString m_largeType;
    bool m_busy = false;
    QString m_lastAction;
    Item m_lastTarget;
    qint64 m_scanned = 0;
};
