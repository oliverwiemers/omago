#pragma once

#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <optional>

#include "ai.h"
#include "audio.h"
#include "clipboardhistory.h"
#include "config.h"
#include "devices.h"
#include "packages.h"
#include "passwords.h"
#include "processes.h"
#include "reminders.h"
#include "files.h"
#include "pick.h"
#include "placeholders.h"
#include "rootsearch.h"
#include "scripts.h"
#include "shell.h"
#include "terminal.h"
#include "translation.h"

class AppSource;
class BookmarkSource;
class CalculatorStore;
class ClipboardStore;
class CommandStore;
class EmojiStore;
class ExchangeRates;
class FileIndex;
class FrecencyStore;
class MediaPlayers;
class Hyprland;
class MenuSource;
class Platform;
class QuicklinkStore;
class ScriptSource;
class SnippetSource;
class ThemeSource;
class Thumbnailer;
class WindowManager;

// A list the launcher shows: the root search, an Omarchy submenu, or a field
// that asks for one text (an alias, a web search's query).
struct View {
    // root, menu, input, calculator-history, windows, themes, clipboard,
    // emoji, script-output (a script's output as it comes), script-filter,
    // pick (`omago pick`'s lines), snippets, bookmarks, snippet-form (a
    // snippet written in the window: its name in the search field, its
    // keyword and text in `fields`), files (Search Files), open-with
    // (the apps for the file `commandId`), text (what can be done with
    // the text `subject`: the selection, a copy, what was typed) or
    // translate (`subject` translated into `language`)
    QString kind = QStringLiteral("root");
    QString title;
    QString menuId;
    // An input view's: the command it is for, what it asks and does.
    QString commandId;
    QString purpose; // alias or argument
    QString argument;
    QString placeholder;
    QString value;
    // The row to select once it is listed (the current theme), which may be
    // after the view opens.
    QString select = {};
    // What an input view's text is for, when not the command's "open"
    // (save-as-snippet).
    QString action = {};
    // A form's other fields as they start, by name, and the one that has
    // the keyboard first when it isn't the search field.
    QHash<QString, QString> fields = {};
    QString focus = {};
    // A text view's text, what it is (text, link or files) and whether it
    // is what's selected in the window behind, which it can replace.
    QString subject = {};
    QString subjectKind = {};
    bool fromSelection = false;
    // A translate view's language, Google's code; empty: the user's.
    QString language = {};
};
Q_DECLARE_METATYPE(View)

// A message at the bottom of the card. Its actions are reached with Ctrl+T.
struct Toast {
    struct Action {
        QString id;
        QString title;
        QString done;              // the toast that replaces this one once it has run
        std::function<void()> run; // or…
        QString copy;              // …text to put on the clipboard
    };
    bool failure = false;
    QString title;
    QString message;
    QList<Action> actions;
    bool printed = false; // the title is what a script printed
};

// What an action did, for the window to follow up: close (with a message in
// Omarchy's OSD), show a new view, show a toast, ask first, or search the
// root again for new text (Keep Calculating).
struct Outcome {
    bool close = false;
    // Back to the view before (a form that is done), on the row `select`.
    bool back = false;
    QString select = {};
    QString hud;
    std::optional<View> push = {};
    std::optional<QString> query = {};
    std::optional<Toast> toast = {};
    std::optional<RootSearch::Confirmation> confirm = {};
    // The search field empties, in the view that stays (a question asked).
    bool clear = false;
};

// The root search and everything a row can do: the candidates from apps,
// Omarchy's menu and Omago's own commands, ranked for a view and a query,
// and the actions run on them (omacast's Backend.qml).
class Backend : public QObject {
    Q_OBJECT

public:
    struct Sources {
        AppSource *apps = nullptr;
        MenuSource *menu = nullptr;
        CommandStore *commands = nullptr;
        FrecencyStore *frecency = nullptr;
        CalculatorStore *calculator = nullptr;
        ExchangeRates *rates = nullptr;
        WindowManager *windows = nullptr;
        ThemeSource *themes = nullptr;
        ClipboardStore *clipboard = nullptr;
        EmojiStore *emoji = nullptr;
        ScriptSource *scripts = nullptr;
        SnippetSource *snippets = nullptr;
        QuicklinkStore *quicklinks = nullptr;
        BookmarkSource *bookmarks = nullptr;
        FileIndex *files = nullptr;
        Thumbnailer *thumbnails = nullptr;
        MediaPlayers *media = nullptr;
    };

    Backend(const Sources &sources, Platform *platform, Hyprland *hyprland, const QString &runtimeDirectory,
            QObject *parent = nullptr);

    void setConfig(const Config &config);
    // What tells the time, for tests.
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }
    // Calls its argument once Omago's window has given the keyboard back,
    // so a window focused then keeps it.
    void setKeyboardRelease(std::function<void(std::function<void()>)> release) { m_release = std::move(release); }

    // Reads the candidates from the sources again.
    void rebuild();
    // Runs the Omarchy menu's guards and providers again (on every show).
    void refresh();
    const QList<RootSearch::Candidate> &candidates() const { return m_candidates; }

    QList<RootSearch::Section> sections(const View &view, const QString &query, const QString &filter) const;
    // A row as it is shown now: its alias, favourite place, frecency.
    std::optional<RootSearch::Candidate> candidate(const QString &id, const QString &query = QString()) const;
    // The calculator's row is the query, calculated again, so these take it.
    QList<RootSearch::Action> actions(const QString &id, const QString &query = QString()) const;
    QList<QPair<QString, QString>> about(const QString &id, const QString &query = QString()) const;
    // What the query calculates to, if it is a calculation.
    std::optional<Calculator::Result> calculate(const QString &query) const;
    QStringList searchHistory() const;

    // Runs `action` on the row `id`. `query` is what was typed, learned as a
    // search term; `arguments` fill a command's inputs.
    Outcome perform(const QString &id, const QString &action, const QString &query,
                    const QHash<QString, QString> &arguments = {}, bool confirmed = false);
    // Saves an alias typed in the alias view.
    Outcome saveAlias(const QString &id, const QString &alias);
    // Saves a snippet form: a new snippet for builtin:create-snippet, or
    // the snippet `id` again.
    Outcome saveSnippet(const QString &id, const QString &name, const QString &keyword, const QString &text);
    // Once the keyboard is back, focuses the window under the pointer, when
    // it is on another monitor than `launcherMonitor`: where the user just
    // clicked to leave the launcher.
    void focusUnderCursor(const QString &launcherMonitor);
    // Puts text on the clipboard (wl-copy, the text on its input).
    void copy(const QString &text);
    // Puts text on the clipboard and pastes it into the window that gets
    // the keyboard back: Ctrl+Shift+V in a terminal, Shift+Insert elsewhere.
    void paste(const QString &text);
    // The same for any content: `mime` names its type for wl-copy, which
    // otherwise guesses it. `left` moves the caret back that many characters
    // after a paste: a snippet's {cursor}.
    void copyData(const QByteArray &data, const QString &mime, bool paste, int left = 0);
    // What snippets and quicklinks fill their placeholders from; the
    // selection is read only for a template that asks for it.
    Placeholders::Env placeholderEnv(const QString &selection = QString()) const;

    // A copy the clipboard watcher saw: recorded with the app in front as
    // its source, unless that app's copies are ignored.
    void recordClipboard(const ClipboardHistory::Observation &observation);
    // Emoji & Symbols' categories, in Unicode's order, for its filter.
    QStringList emojiGroups() const;
    // What the detail pane shows for a Clipboard History row or a snippet.
    std::optional<ClipboardHistory::Detail> clipboardDetail(const QString &id) const;
    // The entries a paste sequence goes through, and how far it has come.
    QStringList pasteSequence() const { return m_sequence; }
    int pasteSequenceNext() const { return m_sequenceNext; }
    // A paste sequence ends after this long without a paste.
    static constexpr int PasteSequenceMs = 10 * 60 * 1000;
    // Shows a message in Omarchy's OSD, over the shell's socket. Where the
    // shell has none, it goes through omarchy-shell's arguments, which every
    // local user can read: then a `printed` message (what a script printed)
    // is said in Omago's own words instead.
    void hud(const QString &message, bool failure = false, bool printed = false);
    // Runs a Window Management command on the window in front, from a key
    // binding (`omago run builtin:window-management.leftHalf`): `done` gets
    // the error, which is shown in the OSD too.
    void runWindowCommand(const QString &name, std::function<void(const QString &error)> done = {});

    // The output of the script whose output is shown, and how it is doing.
    TerminalModel *output() { return &m_output; }
    QString outputStatus() const;
    bool outputRunning() const { return m_outputRun.running; }
    // Ends the script whose output is shown, when its view closes.
    void stopOutput();
    // Inline scripts run again, when due, while the window is shown.
    void setShown(bool shown);
    static constexpr int inlineCheckMs = 10000;
    // A script command's own id, for its output view.
    static const QString OutputPrefix;

    // A script filter's view asks its script for rows with each query:
    // the query goes on its standard input, a pause after the last key, and
    // a run still going for an older query is stopped. The same query again
    // asks nothing.
    void filter(const QString &path, const QString &query);
    // Stops asking, when the view closes.
    void stopFilter();
    bool filterRunning() const { return m_filter.running; }
    static constexpr int FilterDebounceMs = 120;

    // Asks the file index for what `view` and `query` list, before
    // `sections`: up to five files in the root search, Search Files' hits.
    // The hits come in the background, and `changed` follows.
    void searchFiles(const View &view, const QString &query, const QString &filter);
    // Search Files' state, for its empty list: off, indexing or ready.
    QString filesStatus() const;
    static constexpr int RootFiles = 5;
    static constexpr int ViewFiles = 60;
    static constexpr int RecentFiles = 40;
    // A word this long at least searches the files from the root.
    static constexpr int RootFilesFrom = 3;

    // `omago pick`'s lines, listed in its view while it is open.
    void setPick(const Pick::Request &request);
    void clearPick();
    bool picking() const { return m_pick.has_value(); }

    // Where `>` finds programs to complete, and Search Passwords its
    // manager's tool ($PATH, unless a test says).
    void setProgramPath(const QString &path);
    // The mimeapps.list files Open With reads the default app from, ':'
    // between them (the XDG folders', unless a test says).
    void setMimeapps(const QString &files) { m_mimeapps = files; }
    // Open With's rows: open-with:<desktop id>.
    static const QString OpenWithPrefix;

    // `omago selection`: what's selected in the window in front, from the
    // primary selection. With `copyFallback`, a window that offers none is
    // sent its copy shortcut and the copy taken from the clipboard, which
    // is then put back; never a terminal, where Ctrl+C stops a program.
    struct Subject {
        QString text;
        QString kind; // text, link or files; empty when nothing is selected
    };
    void readSelection(bool copyFallback, std::function<void(const Subject &subject)> done);
    static constexpr int CopyFallbackMs = 1000;
    // The text view for a text, from the selection or not.
    static View textView(const QString &text, bool fromSelection);
    // The text view in front, whose rows act on its subject; none.
    void setSubject(const View &view);
    // A text view's rows: text:<transform> and text:<what>.
    static const QString TextPrefix;
    // The root's fallback that opens the text view on what was typed.
    static const QString TypedTextId;
    // Whether a window class may be a terminal's, where the copy shortcut
    // Ctrl+C would stop a program: a wider net than the paste's.
    static bool isTerminalClass(const QString &windowClass);

    // Translations by Google Translate: the root's card for a query that
    // names a language ("hello in german"), and the translate view for a
    // text. Asked for here before `sections`, a pause after the last key in
    // the root; the answer comes in the background, and `changed` follows.
    // What was translated is kept in memory only.
    void prepareTranslation(const View &view, const QString &query);
    static constexpr int TranslateDebounceMs = 350;
    static constexpr int KeptTranslations = 32;
    // The root's card, and the translate view's rows: translate:result
    // and translate:to:<code>.
    static const QString TranslationId;
    static const QString TranslatePrefix;
    static View translateView(const QString &text, const QString &language, bool fromSelection);
    // Where a translation goes when no language is named: [translate]
    // language, else the language Omago is shown in.
    QString translationTarget() const;

    // The volume a query asks for ("vol 40"), and the audio views' rows:
    // audio-output:<sink>, audio-input:<source> (backend_system.cpp).
    static const QString VolumeId;
    static const QString AudioOutputPrefix;
    static const QString AudioInputPrefix;
    // The Bluetooth, Wi-Fi and keyboard layout views' rows: bluetooth:<MAC>,
    // wifi:<SSID> and layout:<index>.
    static const QString BluetoothPrefix;
    static const QString NetworkPrefix;
    static const QString LayoutPrefix;
    // xkb's list of layout names (evdev.xml), unless a test says.
    void setLayoutList(const QString &path) {
        m_layoutList = path;
        m_layoutNames.reset();
    }

    // A row that only opens something (an app, a view, a link), which a
    // deeplink may do without asking.
    static bool onlyOpens(const RootSearch::Candidate &c);
    // The daily note a query adds to ("note buy milk"), in backend_notes.cpp.
    static const QString NoteId;
    // A reminder a query asks for ("timer 10 tea"), the reminders view's
    // rows (reminder:<unit>) and the processes view's (process:<pid>:<start>),
    // in backend_reminders.cpp.
    static const QString ReminderId;
    static const QString ReminderPrefix;
    // What a reminder's unit runs when it goes off: `omago reminder <unit>`.
    void setClientPath(const QString &path) { m_clientPath = path; }
    // Where processes are read from: /proc, unless the demo or a test says.
    void setProcessRoot(const QString &path) { m_processRoot = path; }
    // A reminder went off: its message, read from its file, in a
    // notification, and the file gone. False for a unit that isn't one.
    bool remind(const QString &unit);

    // Install a Package's rows (package:<name>), the AUR's (aur:<name>)
    // and SSH Hosts' (ssh:<alias>), in backend_packages.cpp.
    static const QString PackagePrefix;
    static const QString AurPrefix;
    static const QString AurSearchId;
    static const QString SshPrefix;
    // Search Passwords' rows (password:<manager>:<id>) and what it says
    // instead when the vault can't be listed (password-status:<what>), in
    // backend_passwords.cpp.
    static const QString PasswordPrefix;
    static const QString PasswordStatusPrefix;
    // At most this many packages are listed for a query.
    static constexpr int PackageRows = 60;

    // Quick AI (backend_ai.cpp): the ai view's chat, one at a time. Its
    // rows: ai:new (the root's Ask AI), ai:ask (a question typed in the
    // view), ai:answer (what the answer can be used for) and ai:setup:<how>
    // while no model can be asked.
    static const QString AiPrefix;
    static View aiView(const QString &title, bool fromSelection);
    struct AiTurn {
        QString question; // what was sent
        QString shown;    // what the chat shows for it: the question, or an AI command's name
        QString answer = {};
        QJsonArray content = {}; // Anthropic's blocks, once the answer is complete
        bool done = false;
        bool failed = false;
        QString error = {};
        QString note = {}; // what to know about an answer that came (cut off)
    };
    const QList<AiTurn> &aiTurns() const { return m_ai.turns; }
    bool aiRunning() const { return m_ai.running; }
    bool aiSetup() const { return m_ai.setup; }
    // An AI command's answer meant to take its text's place: shown as the
    // text it is, not as Markdown.
    bool aiReplaces() const { return m_ai.replaces; }
    // Ask AI About This: a text the questions are about.
    bool aiHasContext() const { return !m_ai.context.isEmpty(); }
    // Who answers, as last asked: "Claude", a local model's name.
    QString aiProviderName() const { return m_ai.provider; }
    QString aiModel() const { return m_ai.model; }
    // Stops the answer being written, when its view closes.
    void stopAi();
    // Starts a chat with a first question, for the ai view about to open.
    void startChat(const QString &question, const QString &shown, const QString &system, bool fromSelection);
    // The instructions every Quick AI question goes with.
    static QString quickSystem();
    // AI commands, Omago's own and the config's: on the root search as
    // ai-command:<id>, and in the text view as text:ai:<id>.
    static const QString AiCommandPrefix;
    QList<Ai::Command> aiCommands() const;

    // Where the redirect pages for web searches are written.
    QString runtimeDirectory() const { return m_runtime; }
    static constexpr int redirectLifetimeMs = 60000;

signals:
    // The candidates or what decorates them changed: search again.
    void changed();
    // Omago should come back with this query (a picked colour).
    void reopen(const QString &query);
    // Something went wrong outside an action (an app that couldn't start).
    void failed(const QString &message);
    // A script run in the background is done: a toast while the window is
    // there, the OSD otherwise.
    void notify(const Toast &toast);
    // The output view's text or state changed.
    void outputChanged();
    // ↵ in a pick's view: what was picked, before the view closes.
    void picked(const QStringList &values);
    // A text view to open once its text is known (the selection).
    void subjectReady(const View &view);
    // The chat's text changed: an answer came on, or ended.
    void aiChanged();

private:
    RootSearch::Context context() const;
    const QList<Apps::Entry> &appEntries() const;
    Calculator::Env calculatorEnv() const;
    Outcome calculatorAction(const RootSearch::Candidate &candidate, const QString &action);
    Outcome windowAction(const RootSearch::Candidate &candidate, const QString &action);
    Outcome clipboardAction(const RootSearch::Candidate &candidate, const QString &action);
    Outcome emojiAction(const RootSearch::Candidate &candidate, const QString &action, const QString &query);
    Outcome scriptAction(const RootSearch::Candidate &candidate, const QString &action, const QString &query,
                         const QHash<QString, QString> &arguments, bool confirmed);
    Outcome outputAction(const QString &action);
    std::optional<RootSearch::Candidate> outputCandidate() const;
    // Runs a script to its end and says how it went: in the OSD (silent) or
    // as a notice (compact).
    void runScript(const Scripts::Command &command, const Scripts::Run &run, bool silent);
    void startOutput(const Scripts::Command &command, const Scripts::Run &run);
    void refreshInline();
    // A script's row as listed: an inline one shows its last line.
    RootSearch::Candidate scriptCandidate(const Scripts::Command &command) const;
    bool showInFileManager(const QString &path);
    Outcome pasteNext();
    Outcome pastePlainText();
    Outcome pickColor();
    // Puts an entry back on the clipboard, pasted if asked; as plain text
    // (a file list's paths) if asked.
    bool writeEntry(const ClipboardHistory::Entry &entry, bool paste, bool plain = false);
    // Runs `program` on an image of Clipboard History's and copies what it
    // printed: tesseract's text or zbarimg's QR code.
    void copyFromImage(const ClipboardHistory::Entry &entry, bool qr);
    // Opens a link through a private page, or a file with its app.
    bool openLink(const ClipboardHistory::Entry &entry, QString *error);
    void pressPaste(int left = 0);
    // Calls `then` with the selection when `text` uses it, else at once.
    void withSelection(const QString &text, std::function<void(const QString &selection)> then);
    Outcome snippetAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                          const QHash<QString, QString> &arguments);
    // Create Snippet (its text then written in the editor) and Save
    // Selection as Snippet.
    Outcome createSnippet(const QHash<QString, QString> &arguments, bool fromSelection);
    View snippetForm(const QString &title, const QString &id, const QString &name) const;
    Outcome saveAsSnippet(const RootSearch::Candidate &c, const QString &name);
    Outcome openView(const RootSearch::Candidate &candidate);
    Outcome openMenu(const QString &menuId);
    Outcome failure(const QString &title, const QString &message = QString()) const;
    void launch(const RootSearch::Candidate &candidate);
    void launchAction(const RootSearch::Candidate &candidate);
    void focusOrLaunch(const RootSearch::Candidate &candidate);
    void focus(const QString &address, const QString &workspace);
    void runShell(const QString &command);
    void summon(const QString &plugin, const QString &payload);
    // Opens a URL with something the user typed in it through a private
    // page that forwards to it, so the text never shows in another
    // program's arguments.
    bool openPrivately(const QString &url, QString *error);
    // That page, as a file:// URL; empty, with the reason, when it can't be
    // written.
    QString redirectPage(const QString &url, QString *error);
    // Opens a link as `how` says: browser, private, webapp, or an app's
    // desktop id. `userText` says it holds what the user typed, copied or
    // selected, which then goes through a redirect page.
    bool openTarget(const QString &target, const QString &how, bool userText, QString *error);
    Outcome quicklinkAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                            const QHash<QString, QString> &arguments);
    Outcome createQuicklink(const QHash<QString, QString> &arguments);
    // The quicklinks offered as fallbacks for `query`.
    QList<RootSearch::Candidate> fallbackRows(const QString &query) const;
    // A link's row with its site's icon from the browsers, unless it names one.
    RootSearch::Candidate withIcon(RootSearch::Candidate c) const;
    bool start(const QStringList &command);

    Sources m_sources;
    Platform *m_platform;
    Hyprland *m_hyprland;
    QString m_runtime;
    Config m_config;
    std::function<qint64()> m_clock;
    std::function<void(std::function<void()>)> m_release;
    QList<RootSearch::Candidate> m_candidates;
    QHash<QString, int> m_byId;
    RootSearch::Index m_index;
    QTimer m_rebuild;
    // The last calculation, as the list, the footer and the action panel
    // all ask for the same one.
    struct Calculation {
        QString query;
        qint64 at = 0;
        int revision = 0;
        std::optional<Calculator::Result> result = {};
    };
    mutable Calculation m_calculation;
    int m_calculatorRevision = 0;
    // The window in front when Omago was shown: where a paste goes.
    QString m_activeClass;
    QStringList m_sequence;
    int m_sequenceNext = 0;
    QTimer m_sequenceTimer;
    // The script whose output is shown.
    TerminalModel m_output;
    struct OutputRun {
        QString path;  // a script command's
        QString shell; // or a `>` command's text
        Scripts::Run run;
        int job = 0;
        bool running = false;
        int exitCode = 0;
        int generation = 0;
    };
    OutputRun m_outputRun;
    // Inline scripts' last lines, by path.
    struct InlineLine {
        QString text;
        bool failure = false;
        qint64 at = 0;
        bool running = false;
    };
    QHash<QString, InlineLine> m_inline;
    QTimer m_inlineTimer;
    // The script filter whose view is open, and its last rows.
    struct FilterRun {
        QString path;
        QString query; // the last asked for
        int job = 0;
        bool running = false;
        int generation = 0;
        QByteArray output;
        Scripts::Items items;
    };
    FilterRun m_filter;
    void startFilter(int generation);
    // The output view's run: a script's, or a `>` command's.
    void beginOutput(OutputRun run, const QStringList &line, const QByteArray &input);
    QString outputId() const;
    // `>`: the command into a private file bash reads, and how it runs.
    QString shellFile(const QString &command, bool terminal, QString *error);
    bool startShell(const QString &command, QString *error);
    Outcome shellAction(const RootSearch::Candidate &c, const QString &action);
    std::optional<Pick::List> m_pick;
    Outcome pickAction(const RootSearch::Candidate &c, const QString &action);
    QString m_programPath;
    mutable std::optional<QList<Shell::Executable>> m_executables;
    // Files: the search asked for last and its hits, the file Open With is
    // for, and the files with an alias or a favourite place, which are
    // listed in the root search as commands are.
    struct FileAsk {
        QString query;
        QString filter;
        int limit = 0;
    };
    std::optional<FileAsk> m_fileAsk;
    QList<Files::Hit> m_fileHits;
    QString m_openWith;
    QString m_mimeapps;
    QStringList m_keptFiles;
    QStringList keptFiles() const;
    QHash<QString, double> fileBoosts() const;
    QString fileHome() const;
    QList<RootSearch::Section> fileSections(const QString &query, const QString &filter, const RootSearch::Context &ctx) const;
    QList<RootSearch::Candidate> recentFiles(const QString &filter) const;
    QList<RootSearch::Section> openWithSections(const QString &query) const;
    std::optional<RootSearch::Candidate> fileCandidate(const QString &id) const;
    std::optional<RootSearch::Candidate> openWithCandidate(const QString &id) const;
    Outcome fileAction(const RootSearch::Candidate &c, const QString &action, const QString &query);
    Outcome openWithAction(const RootSearch::Candidate &c, const QString &action);
    std::optional<RootSearch::Candidate> itemCandidate(const QString &id) const;
    QList<RootSearch::Action> itemActions(const RootSearch::Candidate &c) const;
    Outcome itemAction(const RootSearch::Candidate &c, const QString &action);
    // The text view in front: its rows, what each makes of the text, and
    // what they do (backend_text.cpp).
    struct TextSubject {
        QString text;
        QString kind;
        bool fromSelection = false;
        QString language = {}; // a translate view's
        bool translating = false; // the translate view's, not the text view's
    };
    std::optional<TextSubject> m_subject;
    QList<RootSearch::Candidate> textRows() const;
    QList<RootSearch::Section> textSections(const QString &query, const RootSearch::Context &ctx) const;
    std::optional<RootSearch::Candidate> textCandidate(const QString &id) const;
    QList<RootSearch::Action> textActions(const RootSearch::Candidate &c) const;
    Outcome textAction(const RootSearch::Candidate &c, const QString &action);
    std::optional<ClipboardHistory::Detail> textDetail(const QString &id) const;
    // What a text row stands for: a transform's result, the paths, the
    // text itself.
    QString textResult(const QString &id) const;
    // Opens the text view on the selection, once it is read (Text Actions
    // on Selection), or on the clipboard's text.
    Outcome openSelection();
    Outcome openClipboardText();
    // The copy shortcut's copy, waited for from the clipboard watcher.
    struct AwaitedCopy {
        int number = 0;
        std::function<void(const QString &text)> done;
    };
    std::optional<AwaitedCopy> m_awaitedCopy;
    int m_copyNumber = 0;
    void copyFallback(std::function<void(const Subject &subject)> done);
    // A copy that came for the copy shortcut: delivered, never recorded.
    bool takeAwaitedCopy(const ClipboardHistory::Observation &observation);

    // Translations asked for, newest last (backend_translate.cpp). A
    // request without a language goes to translationTarget(), or to
    // [translate] second_language when the text is in that already.
    struct TranslationEntry {
        QString key;
        QString text;
        QString target;
        bool automatic = false;
        bool done = false;
        bool failed = false;
        QString result = {};
        QString source = {};
        QString error = {};
    };
    QList<TranslationEntry> m_translations;
    std::optional<Translation::Request> m_translationAsk;
    QTimer m_translationTimer;
    QString translationKey(const Translation::Request &request) const;
    const TranslationEntry *translation(const Translation::Request &request) const;
    TranslationEntry *translationByKey(const QString &key);
    void fetchTranslation(const Translation::Request &request);
    void runTranslation(const QString &key, const QString &target);
    // What the root's query asks to translate, when it does and may.
    std::optional<Translation::Request> rootTranslation(const QString &query) const;
    std::optional<Translation::Request> viewTranslation() const;
    RootSearch::Candidate translationCard(const Translation::Request &request) const;
    QList<RootSearch::Section> translateSections(const QString &query) const;
    std::optional<RootSearch::Candidate> translateCandidate(const QString &id) const;
    QList<RootSearch::Action> translationActions(const RootSearch::Candidate &c) const;
    Outcome translationAction(const RootSearch::Candidate &c, const QString &action, const QString &query);
    std::optional<ClipboardHistory::Detail> translateDetail(const QString &id) const;

    // Audio devices as last read, when their view opened.
    struct AudioState {
        QList<Audio::Device> devices;
        bool read = false;
        QString error = {};
    };
    AudioState m_outputs;
    AudioState m_inputs;
    void readAudio(bool inputs);
    QList<RootSearch::Section> audioSections(bool inputs, const QString &query, const RootSearch::Context &ctx) const;
    std::optional<RootSearch::Candidate> audioCandidate(const QString &id) const;
    Outcome audioAction(const RootSearch::Candidate &c, const QString &action);
    std::optional<RootSearch::Candidate> volumeCandidate(const QString &query) const;
    Outcome volumeAction(const QString &query);
    // What a command shows of the desktop's state: the media playing.
    void decorateSystem(RootSearch::Candidate *c) const;
    Outcome mediaAction(const QString &id);

    // Bluetooth devices, Wi-Fi networks and keyboard layouts as last read,
    // when their view opened or a scan ended.
    struct DeviceState {
        bool read = false;
        bool busy = false; // scanning
        QString error = {};
    };
    QList<Devices::Bluetooth> m_bluetooth;
    DeviceState m_bluetoothState;
    QList<Devices::Network> m_networks;
    DeviceState m_networkState;
    QList<Devices::Layout> m_layouts;
    QString m_layoutList = Devices::LayoutList;
    std::optional<QHash<QString, QString>> m_layoutNames;
    void readBluetooth(bool scan);
    void readNetworks(bool rescan);
    void readLayouts();
    QList<RootSearch::Section> deviceSections(const QString &kind, const QString &query, const RootSearch::Context &ctx) const;
    std::optional<RootSearch::Candidate> deviceCandidate(const QString &id) const;
    QList<RootSearch::Action> deviceActions(const RootSearch::Candidate &c) const;
    Outcome deviceAction(const RootSearch::Candidate &c, const QString &action, const QHash<QString, QString> &arguments);
    // Runs a connect or disconnect, and says in the OSD how it went.
    void runDeviceCommand(const QStringList &command, const QByteArray &input, const QString &done, const QString &failed,
                          bool bluetooth);
    // Bluetooth or Wi-Fi on or off, or the next keyboard layout.
    Outcome toggleRadio(const QString &id);

    // Reminders waiting, as last read when their view opened.
    QList<Reminders::Pending> m_reminders;
    bool m_remindersRead = false;
    QString m_clientPath = QStringLiteral("omago");
    void readReminders();
    // The message a reminder's file holds, or empty.
    QString reminderMessage(const QString &unit) const;
    std::optional<RootSearch::Candidate> reminderCandidate(const QString &id, const QString &query) const;
    // Today's daily note, as [notes] places it.
    QString notePath() const;
    std::optional<RootSearch::Candidate> noteCandidate(const QString &query) const;
    // Adds a line to today's note, or opens it in the editor.
    Outcome addToNote(const QString &text);
    Outcome openNote();
    // config.toml, beside the quicklinks: written from the example first
    // when there is none, then opened in the editor.
    QString configFile() const;
    Outcome openConfig();
    QList<RootSearch::Section> reminderSections(const QString &query, const RootSearch::Context &ctx) const;
    QList<RootSearch::Action> reminderActions(const RootSearch::Candidate &c) const;
    Outcome reminderAction(const RootSearch::Candidate &c, const QString &action, const QString &query);
    Outcome setReminder(const Reminders::Request &request);
    void refreshIndicator();

    // The user's processes, as last read when their view opened.
    QList<Processes::Process> m_processes;
    QString m_processRoot = QStringLiteral("/proc");
    void readProcesses();
    std::optional<RootSearch::Candidate> processCandidate(const QString &id) const;
    QList<RootSearch::Section> processSections(const QString &query, const RootSearch::Context &ctx) const;
    QList<RootSearch::Action> processActions(const RootSearch::Candidate &c) const;
    Outcome processAction(const RootSearch::Candidate &c, const QString &action, bool confirmed);

    // The repositories' packages, read when Install a Package opens, with
    // an index to search them by, and the AUR's for the last query asked.
    QList<Packages::Package> m_packages;
    QHash<QString, int> m_packageAt; // by name
    RootSearch::Index m_packageIndex;
    QList<RootSearch::Candidate> m_packageRows;
    bool m_packagesRead = false;
    QString m_packagesError;
    QList<Packages::Package> m_aur;
    QString m_aurQuery;
    bool m_aurBusy = false;
    QString m_aurError;
    void readPackages();
    void searchAur(const QString &query);
    RootSearch::Candidate packageRow(const Packages::Package &package) const;
    std::optional<RootSearch::Candidate> packageCandidate(const QString &id, const QString &query) const;
    QList<RootSearch::Section> packageSections(const QString &query, const RootSearch::Context &ctx) const;
    QList<RootSearch::Section> aurSections(const View &view, const QString &query, const RootSearch::Context &ctx) const;
    QList<RootSearch::Action> packageActions(const RootSearch::Candidate &c) const;
    Outcome packageAction(const RootSearch::Candidate &c, const QString &action, const QString &query, bool confirmed);
    // Runs a package command in Omarchy's floating terminal, where pacman
    // can ask for the password.
    bool inTerminal(const QString &command, const QString &package);
    // An app's own: removes its web app, TUI or package, after asking.
    Outcome uninstallApp(const RootSearch::Candidate &c, bool confirmed);

    // The chat in the ai view, and the answer being read.
    struct AiChat {
        int generation = 0;
        QList<AiTurn> turns;
        QString system;
        bool fromSelection = false;
        QString provider = {};
        QString model = {};
        int job = 0;
        bool running = false;
        // No model could be asked: the view offers ways to set one up.
        bool setup = false;
        bool stopping = false;
        Ai::Reader reader = Ai::Reader();
        // An AI command's: the text it works on, and whether its answer is
        // meant to take the text's place.
        QString original = {};
        bool replaces = false;
        // Ask AI About This: the text the first question is about.
        QString context = {};
        // Run in the background, with no view: replace or copy once done,
        // into the window that was in front (its address) for a replace.
        QString deliver = {};
        QString window = {};
        QString title = {};
    };
    AiChat m_ai;
    // Counts the requests, so what comes for one that was replaced is let be.
    int m_aiRequest = 0;
    // Asks for the last turn's answer: finds who answers, then streams it.
    void askAi();
    // Who answers as [ai] says, with its key from the keyring or Omarchy's
    // file; `failed` says why none can, `setup` that none is set up.
    void resolveAi(std::function<void(const std::optional<Ai::Provider> &provider, const QString &failed, bool setup)> done);
    void lookupAiKey(const QString &provider, std::function<void(const QString &key, bool ran)> done);
    std::optional<Ai::Provider> localAi() const;
    void streamAi(const Ai::Provider &provider);
    void endAi(int generation, int exitCode);
    QList<Ai::Message> aiMessages() const;
    QString aiError(int exitCode, const Ai::Reader &reader, const QString &provider) const;
    std::optional<RootSearch::Candidate> aiCandidate(const QString &id, const QString &query) const;
    QList<RootSearch::Section> aiSections(const QString &query) const;
    QList<RootSearch::Action> aiActions(const RootSearch::Candidate &c) const;
    Outcome aiAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                     const QHash<QString, QString> &arguments);
    // The answer the ai view's rows act on: the last one that came.
    const AiTurn *lastAnswer() const;
    Outcome storeAiKey(const QString &provider, const QString &key);
    std::optional<Ai::Command> aiCommand(const QString &id) const;
    RootSearch::Candidate aiCommandCandidate(const Ai::Command &command) const;
    QList<RootSearch::Candidate> aiTextRows() const;
    // Runs a command on `text`: a view to show for a preview, an answer or
    // a chat, or the window closed while it runs in the background.
    Outcome runAiCommand(const Ai::Command &command, const QString &text, bool fromSelection);
    // Puts a background command's result where it goes, or says why not.
    void deliverAi(bool stopped);
    // While a command starts, it answers for itself rather than deliverAi.
    bool m_aiStarting = false;
    // Whether the window shows, so the selection is read without pressing
    // Ctrl+C into Omago itself.
    bool m_shown = false;

    // The hosts in ~/.ssh/config, read when SSH Hosts opens.
    QList<Ssh::Host> m_sshHosts;
    void readSshHosts();
    std::optional<RootSearch::Candidate> sshCandidate(const QString &id) const;
    QList<RootSearch::Section> sshSections(const QString &query, const RootSearch::Context &ctx) const;
    QList<RootSearch::Action> sshActions(const RootSearch::Candidate &c) const;
    Outcome sshAction(const RootSearch::Candidate &c, const QString &action);

    // The password manager's vault as last listed: its entries without
    // their secrets, or why there are none (loading, locked, login,
    // missing, error, empty). Bitwarden's session key is kept in memory
    // only, until the vault locks again.
    struct Vault {
        Passwords::Manager manager = Passwords::Manager::None;
        QString state;
        QString error = {};
        QList<Passwords::Entry> entries = {};
    };
    Vault m_vault;
    QString m_bwSession;
    QTimer m_vaultLock;
    // The wl-copy that holds a copied secret until it is cleared.
    int m_secretJob = 0;
    Passwords::Manager passwordManager() const;
    QString passwordStore() const;
    bool hasProgram(const QString &name) const;
    void readVault();
    void lockVault();
    void touchVault();
    // Runs a manager's tool: bw with the session key on its standard input.
    void runVault(const QStringList &arguments, std::function<void(int, const QByteArray &, const QByteArray &)> done);
    const Passwords::Entry *vaultEntry(const QString &id) const;
    std::optional<RootSearch::Candidate> passwordCandidate(const QString &id) const;
    QList<RootSearch::Section> passwordSections(const QString &query, const RootSearch::Context &ctx) const;
    QList<RootSearch::Action> passwordActions(const RootSearch::Candidate &c) const;
    Outcome passwordAction(const RootSearch::Candidate &c, const QString &action, const QHash<QString, QString> &arguments);
    using SecretDone = std::function<void(const QString &value, const QString &error)>;
    // A secret of an entry (password, user or totp), asked for now and kept
    // nowhere.
    void fetchSecret(const Passwords::Entry &entry, const QString &field, SecretDone done);
    void copySecret(const QString &secret);
};
