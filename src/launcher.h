#pragma once

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "backend.h"
#include "config.h"

class JsonStore;
class Surface;

// One line of the list: a section heading or something to act on.
struct Row {
    enum Kind { Section, Item };
    Kind kind = Item;
    QString id;        // the candidate's id (app:firefox); a section's own name (applications)
    QString title;     // as shown; a section without one is named from its id
    QString subtitle;
    QString icon;      // an icon theme name, a path, or "text:<characters>"
    QString type;      // what it is (Application, Command), shown on the right
    QString action;    // what ↵ does, as shown in the footer
    QString glyph = {};     // Nerd Font characters standing in for an icon
    QString glyphFont = {}; // their font when it isn't the usual one ("omarchy")
    QString accessory = {}; // the alias, shown as a chip
    bool checked = false;   // a menu item that is on now
    bool disabled = false;  // a menu item that is already done
    // The calculator's card: the question is the subtitle, the answer the
    // title, each with a caption.
    bool calculator = false;
    QString questionCaption = {};
    QString answerCaption = {};
    QString swatch = {}; // a colour answer's
    QString image = {};  // a theme's preview, shown beside the list
    // A line of Emoji & Symbols' grid: its cells' ids, what they show and
    // their names.
    QStringList cells = {};
    QStringList cellGlyphs = {};
    QStringList cellTitles = {};

    static Row section(const QString &name, const QString &title = QString());
};

// The rows as QML lists them. An update changes rows in place where it can,
// so the delegates on screen stay and nothing flickers (omacast's Rows.js).
class RowsModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        KindRole = Qt::UserRole + 1,
        IdRole,
        TitleRole,
        SubtitleRole,
        IconRole,
        TypeRole,
        GlyphRole,
        GlyphFontRole,
        AccessoryRole,
        CheckedRole,
        DisabledRole,
        QuestionCaptionRole,
        AnswerCaptionRole,
        SwatchRole,
        CellsRole,
    };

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

// What the window shows and the keys do to it: the list for the view in
// front, the action and About panels, toasts and confirmations. The window
// itself (where it is, whether it has the keyboard) is the Surface's, and
// what a row is and does is the Backend's.
class Launcher : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(RowsModel *rows READ rows CONSTANT)
    Q_PROPERTY(int selected READ selected NOTIFY selectedChanged)
    Q_PROPERTY(QString primaryAction READ primaryAction NOTIFY selectedChanged)
    // A grid (Emoji & Symbols) selects a cell of the selected line; its
    // name is shown in the footer.
    Q_PROPERTY(bool grid READ grid NOTIFY viewChanged)
    Q_PROPERTY(int selectedColumn READ selectedColumn NOTIFY selectedChanged)
    Q_PROPERTY(QString selectedTitle READ selectedTitle NOTIFY selectedChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY zoomChanged)
    Q_PROPERTY(bool compact READ compact NOTIFY compactChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    Q_PROPERTY(QString navigation READ navigation NOTIFY settingsChanged)
    Q_PROPERTY(bool clipboardHistory READ clipboardHistory NOTIFY settingsChanged)
    // The view in front: its title (empty at the root), what the field asks.
    Q_PROPERTY(QString viewTitle READ viewTitle NOTIFY viewChanged)
    Q_PROPERTY(QString viewKind READ viewKind NOTIFY viewChanged)
    // The search field holds a password: hidden as it is typed.
    Q_PROPERTY(bool secret READ secret NOTIFY viewChanged)
    Q_PROPERTY(QString placeholder READ placeholder NOTIFY placeholderChanged)
    // The selected row's picture, as a URL (Switch Theme's previews).
    Q_PROPERTY(QString preview READ preview NOTIFY selectedChanged)
    Q_PROPERTY(QString previewTitle READ previewTitle NOTIFY selectedChanged)
    Q_PROPERTY(bool previewCurrent READ previewCurrent NOTIFY selectedChanged)
    // Clipboard History's detail pane for the selected entry: its text,
    // image (a URL) or colour, and the information rows ({label, value}).
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    // The filter (Ctrl+P): the root's all, applications or commands;
    // Clipboard History's types; Emoji & Symbols' categories.
    Q_PROPERTY(QString filter READ filter NOTIFY filterChanged)
    Q_PROPERTY(QString filterTitle READ filterTitle NOTIFY filterChanged)
    // Search Files' index: off, indexing or ready, for its empty list.
    Q_PROPERTY(QString filesStatus READ filesStatus NOTIFY listChanged)
    // A panel over the list: actions, about, toast (the toast's actions) or none.
    Q_PROPERTY(QString panel READ panel NOTIFY panelChanged)
    Q_PROPERTY(QString panelTitle READ panelTitle NOTIFY panelChanged)
    Q_PROPERTY(QVariantList panelItems READ panelItems NOTIFY panelChanged)
    Q_PROPERTY(int panelSelected READ panelSelected NOTIFY panelChanged)
    Q_PROPERTY(QString panelFilter READ panelFilter WRITE setPanelFilter NOTIFY panelChanged)
    Q_PROPERTY(QVariantList aboutItems READ aboutItems NOTIFY panelChanged)
    // The toast at the bottom.
    Q_PROPERTY(bool toastShown READ toastShown NOTIFY toastChanged)
    Q_PROPERTY(QString toastTitle READ toastTitle NOTIFY toastChanged)
    Q_PROPERTY(QString toastMessage READ toastMessage NOTIFY toastChanged)
    Q_PROPERTY(bool toastFailure READ toastFailure NOTIFY toastChanged)
    Q_PROPERTY(bool toastHasActions READ toastHasActions NOTIFY toastChanged)
    // A question before something that can't be taken back.
    Q_PROPERTY(bool alertShown READ alertShown NOTIFY alertChanged)
    Q_PROPERTY(QString alertTitle READ alertTitle NOTIFY alertChanged)
    Q_PROPERTY(QString alertMessage READ alertMessage NOTIFY alertChanged)
    Q_PROPERTY(QString alertPrimary READ alertPrimary NOTIFY alertChanged)
    Q_PROPERTY(bool alertDestructive READ alertDestructive NOTIFY alertChanged)
    // The keyboard shortcuts overlay (F1, ?).
    Q_PROPERTY(bool helpShown READ helpShown NOTIFY helpChanged)
    // The selected command's arguments, as pills beside the search field:
    // {name, type, placeholder, required, options [{title, value}]}; what is
    // typed into each, by name; and the pill with the keyboard, -1 for none.
    Q_PROPERTY(QVariantList arguments READ arguments NOTIFY argumentsChanged)
    Q_PROPERTY(QVariantMap argumentValues READ argumentValues NOTIFY argumentValuesChanged)
    Q_PROPERTY(int argumentFocus READ argumentFocus NOTIFY argumentFocusChanged)
    // A script's output, in its view, as it comes.
    Q_PROPERTY(QObject *output READ output NOTIFY viewChanged)
    Q_PROPERTY(QString outputStatus READ outputStatus NOTIFY outputChanged)
    // …or a script filter's asking.
    Q_PROPERTY(bool outputRunning READ outputRunning NOTIFY outputChanged)
    // Quick AI's chat, in its view, as the answer is written: each turn as
    // {question, answer, error, note, done}; who answers; and whether no
    // model is set up, when the view lists ways to set one up instead.
    Q_PROPERTY(QVariantList aiTurns READ aiTurns NOTIFY aiChanged)
    Q_PROPERTY(bool aiRunning READ aiRunning NOTIFY aiChanged)
    Q_PROPERTY(QString aiStatus READ aiStatus NOTIFY aiChanged)
    Q_PROPERTY(bool aiSetup READ aiSetup NOTIFY aiChanged)
    // A form's fields besides the name in the search field, as the view
    // opens with them ({keyword, text}), and the one to start in ("text",
    // or empty for the search field).
    Q_PROPERTY(QVariantMap form READ form NOTIFY viewChanged)

public:
    explicit Launcher(QObject *parent = nullptr);

    using Picked = std::function<void(bool picked, const QStringList &values)>;

    // Without one (a test of this alone), shown is all there is.
    void setSurface(Surface *surface);
    // Without one, the rows are what setRows() gives.
    void setBackend(Backend *backend);
    // Where the zoom set with the keyboard is kept.
    void setStateStore(JsonStore *store);

    bool shown() const { return m_shown; }
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    RowsModel *rows() { return &m_rows; }
    int selected() const { return m_selected; }
    QString selectedId() const;
    QString primaryAction() const;
    bool grid() const { return current().view.kind == "emoji"; }
    int selectedColumn() const;
    QString selectedTitle() const;
    double zoom() const;
    bool compact() const { return m_compact; }
    QString problem() const { return m_problems.value(0); }
    QString navigation() const { return m_config.navigation; }
    bool clipboardHistory() const { return m_config.clipboardHistory; }
    QString viewTitle() const { return current().view.title; }
    QString viewKind() const { return current().view.kind; }
    bool secret() const { return current().view.purpose == "password"; }
    QString placeholder() const;
    QString preview() const;
    QString previewTitle() const;
    bool previewCurrent() const;
    int depth() const { return int(m_stack.size()) - 1; }
    QString filter() const { return depth() == 0 ? m_filter : current().filter; }
    QVariantMap detail() const;
    QString filterTitle() const;
    QString filesStatus() const;
    QString panel() const { return m_panel; }
    QString panelTitle() const;
    QVariantList panelItems() const;
    int panelSelected() const { return m_panelSelected; }
    QString panelFilter() const { return m_panelFilter; }
    void setPanelFilter(const QString &filter);
    QVariantList aboutItems() const { return m_about; }
    bool toastShown() const { return m_toast.has_value(); }
    QString toastTitle() const { return m_toast ? m_toast->title : QString(); }
    QString toastMessage() const { return m_toast ? m_toast->message : QString(); }
    bool toastFailure() const { return m_toast && m_toast->failure; }
    bool toastHasActions() const { return m_toast && !m_toast->actions.isEmpty(); }
    bool alertShown() const { return m_alert.has_value(); }
    QString alertTitle() const { return m_alert ? m_alert->confirmation.title : QString(); }
    QString alertMessage() const { return m_alert ? m_alert->confirmation.message : QString(); }
    QString alertPrimary() const { return m_alert ? m_alert->confirmation.primary : QString(); }
    bool alertDestructive() const { return m_alert && m_alert->confirmation.destructive; }
    bool helpShown() const { return m_help; }
    QVariantList arguments() const;
    QVariantMap argumentValues() const;
    int argumentFocus() const { return m_argumentFocus; }
    QObject *output() const;
    QString outputStatus() const;
    bool outputRunning() const;
    QVariantList aiTurns() const;
    bool aiRunning() const;
    QString aiStatus() const;
    bool aiSetup() const;
    QVariantMap form() const;
    // The form in front has changes that aren't saved.
    bool formEdited() const;

    void setRows(const QList<Row> &rows);
    void setConfig(const Config &config, const QStringList &problems);
    const Config &config() const { return m_config; }

    // `clientClock` is when the client that asked started, if it said.
    Q_INVOKABLE void show(qint64 clientClock = 0);
    Q_INVOKABLE void hide();
    Q_INVOKABLE void toggle(qint64 clientClock = 0);
    // Runs a row's command from outside (`omago run <id>`): shown only when
    // it needs the window (a view, a question). `values` fill its arguments
    // in order. The error, or empty.
    QString run(const QString &id, qint64 clientClock = 0, const QStringList &values = {});
    // Opens an omago:// link (`omago deeplink <url>`): a search, or a
    // command, asked first unless it only opens an app, a view or a link,
    // since any web page can open one. The error, or empty.
    QString openLink(const QString &url, qint64 clientClock = 0);
    // `omago selection`: shows the window on a text view of its own, over
    // the root.
    void openSubject(const View &view, qint64 clientClock = 0);
    // Reads the selection first; nothing selected says so in the OSD.
    void openSelection(qint64 clientClock = 0, bool copyFallback = true);
    // `omago pick`: shows the lines to choose from, in place of whatever was
    // open. `done` gets what is picked, or nothing once the view closes
    // without; a pick that comes while one is open ends that one. Returns
    // the pick's number, for cancelPick().
    int pick(const Pick::Request &request, qint64 clientClock, Picked done);
    // The asker went away: its pick closes, and nobody is told.
    void cancelPick(int number);
    // Moves the selection by `delta` rows, past the headings, stopping at
    // the ends; in a panel, its selection.
    Q_INVOKABLE void move(int delta);
    // ↑ and ↓: on the first row of an empty root, ↑ walks the search history.
    Q_INVOKABLE void up();
    Q_INVOKABLE void down();
    // Ctrl+↑ / Ctrl+↓: the first row of the section before or after.
    Q_INVOKABLE void jumpSection(int direction);
    Q_INVOKABLE void select(int row);
    // A grid: ← and → move a cell, onto the next line at either end; a
    // pointer picks one.
    Q_INVOKABLE void moveColumn(int delta);
    Q_INVOKABLE void selectCell(int row, int column);
    // ↵: the selected row's first action, or what a panel or question offers.
    Q_INVOKABLE void activate();
    // Ctrl+↵ and Ctrl+Shift+↵: the second and third action.
    Q_INVOKABLE void runAction(int index);
    // An action by its id, from its own shortcut: open-new, copy (the
    // row's copy action), favorite-toggle, favorite-up, favorite-down, disable.
    // True when the selected row has the action, and it ran.
    Q_INVOKABLE bool runShortcut(const QString &action);
    // The action whose shortcut is `keys` ("Ctrl D"), on the selected row.
    Q_INVOKABLE void runKeys(const QString &keys);
    // Ctrl+1…9: the nth row.
    Q_INVOKABLE void openNth(int n);
    Q_INVOKABLE void toggleActions();
    Q_INVOKABLE void toggleAbout();
    // Ctrl+T: the toast's actions.
    Q_INVOKABLE void openToastActions();
    Q_INVOKABLE void selectPanelItem(int index);
    Q_INVOKABLE void closePanel();
    Q_INVOKABLE void confirmAlert();
    Q_INVOKABLE void cancelAlert();
    Q_INVOKABLE void cycleFilter();
    Q_INVOKABLE void toggleHelp();
    // Backspace on an empty query, Ctrl+[: one view back.
    Q_INVOKABLE void popView();
    // Shift+Esc: back to the root, query and all.
    Q_INVOKABLE void popToRoot();
    // Esc: alert, help, panel, query, view, window, in that order.
    Q_INVOKABLE void escape();
    // A click beside the card.
    Q_INVOKABLE void clickedOutside();
    // A click on another monitor: it closes the launcher like one beside the
    // card, and the window clicked gets the keyboard.
    void clickedElsewhere();
    // What is typed into a pill.
    Q_INVOKABLE void setArgument(const QString &name, const QString &value);
    // The keyboard to a pill, or back to the search field with -1.
    Q_INVOKABLE void focusArgument(int index);
    // ← → (and ↑ ↓) on a dropdown pill: its next or previous option.
    Q_INVOKABLE void cycleArgument(int step);
    // Tab and Shift+Tab: through the pills, or Keep Calculating.
    Q_INVOKABLE void tab(bool back);
    // Backspace in an empty pill: the one before, or the search field.
    Q_INVOKABLE void argumentBack();
    // What is typed into a form's field (keyword, text).
    Q_INVOKABLE void setFormField(const QString &field, const QString &value);
    // Ctrl+↵: saves the form.
    Q_INVOKABLE void saveForm();
    // Ctrl+= and Ctrl+- by a step of 0.1, Ctrl+0 back to the setting.
    Q_INVOKABLE void zoomBy(int steps);
    Q_INVOKABLE void zoomReset();

    // The language changed: translated texts are read again.
    void retranslate();

    static constexpr int toastMs = 2500;
    static constexpr int toastWithActionsMs = 6000;

signals:
    void shownChanged();
    void queryChanged();
    void selectedChanged();
    void settingsChanged();
    void zoomChanged();
    void compactChanged();
    void problemChanged();
    void viewChanged();
    void filterChanged();
    void detailChanged();
    // The list was made again (for what is shown when it is empty).
    void listChanged();
    void panelChanged();
    void toastChanged();
    void alertChanged();
    void helpChanged();
    void argumentsChanged();
    void argumentValuesChanged();
    void argumentFocusChanged();
    void outputChanged();
    void aiChanged();
    void placeholderChanged();
    // The window should select the query, so what is typed next replaces it.
    void querySelected();
    // ↵ on a row while there is no backend; what it does is the row's action.
    void activated(const QString &id, const QString &action);

private:
    struct Frame {
        View view;
        QString query;
        QString selectedId;
        // The row the view opens on, until it is there or the user moves.
        QString pendingSelect = {};
        // A view's own filter (Clipboard History's types).
        QString filter = QStringLiteral("all");
        // A form's fields as they are now.
        QHash<QString, QString> form = {};
    };
    // A form left without saving or discarding (the window closed, another
    // view was asked for from outside), for when it opens again.
    struct Draft {
        QString name;
        QHash<QString, QString> fields;
    };
    struct Alert {
        RootSearch::Confirmation confirmation;
        QString id;
        QString action;
        QString query;
        QHash<QString, QString> arguments = {};
        // The question is whether to discard the form in front.
        bool discard = false;
        // The question is whether to run what a link asked for; the
        // command may then ask a question of its own.
        bool fromLink = false;
    };

    QString runFound(const QString &id, qint64 clientClock, const QHash<QString, QString> &arguments);
    const Frame &current() const { return m_stack.constLast(); }
    void refresh();
    void setRowsKeepingSelection(const QList<Row> &rows);
    Row rowFor(const RootSearch::Candidate &candidate) const;
    int firstSelectable() const;
    void setSelected(int row);
    // The first row, and a grid's first cell.
    void selectFirst();
    void selectPending();
    void setQueryInternally(const QString &query);
    void perform(const QString &id, const QString &action);
    void apply(const Outcome &outcome);
    void push(const View &view);
    // One view back, whatever it holds; a changed form is kept as a draft
    // unless `keep` is false (saved, or discarded on purpose).
    void dropView(bool keep = true);
    // Leaving the form in front: asks first when it has changes.
    void closeForm();
    // Keeps a changed form as a draft before it goes.
    void keepDraft(const Frame &frame, const QString &name);
    void submitInput();
    void showToast(const Toast &toast);
    void clearToast();
    void setPanel(const QString &panel);
    void runPanelItem();
    QList<RootSearch::Action> panelActions() const;
    void updateCompact();
    // The pills follow the selected row: another command starts empty.
    void updateArguments();
    // What a view leaves behind when it closes: a script still running.
    void leave(const View &view);
    bool pickOpen() const;
    void finishPick(bool picked, const QStringList &values);
    // The arguments typed for `id`, when they are for it.
    QHash<QString, QString> argumentsFor(const QString &id) const;

    Surface *m_surface = nullptr;
    Backend *m_backend = nullptr;
    JsonStore *m_state = nullptr;
    bool m_shown = false;
    QString m_query;
    RowsModel m_rows;
    int m_selected = -1;
    int m_column = 0; // in a grid line
    Config m_config;
    QStringList m_problems;
    QList<Frame> m_stack;
    QString m_filter = QStringLiteral("all");
    QString m_panel;
    QString m_panelFilter;
    int m_panelSelected = 0;
    QString m_panelFor; // the row the panel is about
    QVariantList m_about;
    std::optional<Toast> m_toast;
    QTimer m_toastTimer;
    std::optional<Alert> m_alert;
    bool m_help = false;
    QHash<QString, Draft> m_drafts; // by the form's command
    QString m_argumentsFor; // the command the pills are for
    QList<RootSearch::Argument> m_argumentList;
    QHash<QString, QString> m_argumentValues;
    int m_argumentFocus = -1;
    bool m_compact = false;
    int m_historyIndex = -1;
    bool m_settingQuery = false;
    std::optional<double> m_zoom;
    Picked m_picked;
    int m_pickNumber = 0;
    // Since the window was hidden, for the pop-to-root timeout.
    QElapsedTimer m_hiddenFor;
};
