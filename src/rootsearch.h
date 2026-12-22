#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <optional>

#include <QJsonArray>

#include "apps.h"
#include "calculator.h"
#include "clipboardhistory.h"
#include "emoji.h"
#include "flea.h"
#include "omarchymenu.h"
#include "ranker.h"
#include "themes.h"

// What the root search lists and what can be done with each row: a port of
// omacast's core/RootSearch.js (MIT, (c) 2026 typecraft and omacast
// contributors). Texts are translated when a candidate or a section is
// made, so the user searches in their own language; English stays a
// keyword where it differs.
namespace RootSearch {

constexpr int SuggestionsLimit = 6;

// An input a command asks for before it runs (a web search's query, a
// script command's $1), shown as a pill beside the search field.
struct Argument {
    struct Option {
        QString title;
        QString value;
    };
    QString name;
    QString placeholder;
    bool required = false;
    QString type = QStringLiteral("text"); // text, password or dropdown
    QList<Option> options = {};            // a dropdown's
    bool percentEncoded = false;
    QString defaultValue = {}; // used when the pill is left empty
};

// When a row is in the root list: always, only while searching (deep
// Omarchy items, desktop actions), or only with an empty query.
enum class When { Always, Searching, Empty };

struct Candidate : Ranker::Candidate {
    QString kind;      // app, app-action, omarchy-action, omarchy-menu, omarchy-link, builtin, fallback,
                       // calculator, calculator-history, window, theme, script
    QString typeLabel; // shown on the right: Application, Command, Menu
    QString icon;      // an icon theme name or a path
    QString glyph;     // characters from a Nerd Font, for rows without an icon
    QString glyphFont; // "omarchy" for Omarchy's own icon font
    QString detail;    // shown when there is no subtitle: an app's GenericName
    QString appId;
    QString appAction; // a desktop action's id
    QStringList windowKeys;
    QString menuId;
    QString action; // an Omarchy action's command
    QString target;
    QString provider;
    bool checked = false;
    bool disabled = false;
    QString url;    // a web search's, with {query} where the text goes
    QString summon; // an Omarchy shell plugin it summons
    QString payload;
    QList<Argument> arguments;
    When when = When::Always;
    std::optional<int> favoriteOrder = {};
    QString view = {}; // a view a builtin opens (calculator-history)
    // The calculator's: the answer is the title, the question the subtitle.
    QString calcKind = {};
    QString questionCaption = {};
    QString answerCaption = {};
    QString copy = {};      // the answer as copied
    QString swatch = {};    // a colour answer's, "#ff8800"
    QString historyId = {}; // a Calculator History entry's
    QString windowCommand = {}; // a Window Management command's name (leftHalf)
    QString address = {};       // a window's in Switch Windows ("0x…")
    QString workspace = {};     // the name of its workspace
    QString image = {};         // a theme's preview
    QString scriptMode = {};    // a script command's: silent, compact, fullOutput, inline or filter
    bool fallback = false;      // a quicklink offered below the results
    QString origin = {};        // a bookmark's browser and profile: "Firefox (Work)"
    // Rows of Omarchy's menu this one stands in for, left out of the list.
    QStringList supersedes = {};
};

// What the user set for one command in commands.json.
struct Settings {
    QString alias;
    std::optional<int> favoriteOrder = {};
    bool enabled = true;
};

struct Context {
    QHash<QString, Settings> commands;
    QHash<QString, Frecency::Entry> frecency;
    qint64 nowMs = 0;
    QString sensitivity = QStringLiteral("medium");
    QString filter = QStringLiteral("all"); // all, applications or commands
    // Flea's hits for the query, by candidate id (the root search only).
    const QHash<QString, Flea::Hit> *fleaHits = nullptr;
    // What the query calculates to, shown above the results.
    const Calculator::Result *calculation = nullptr;
    // The quicklinks offered with the query below the results; Google and
    // DuckDuckGo when there are none to ask.
    const QList<Candidate> *fallbacks = nullptr;
    // A URL typed in, opened as it is: listed first.
    const Candidate *link = nullptr;
};

struct Section {
    QString id; // favorites, suggestions, commands, apps, results, fallback-commands, menu
    QString title;
    QList<Candidate> rows;
};

Candidate appCandidate(const Apps::Entry &entry);
// One row per [Desktop Action]: "New Incognito Window" under Chromium.
QList<Candidate> appActionCandidates(const Apps::Entry &entry);
Candidate menuCandidate(const OmarchyMenu::Tree &tree, const OmarchyMenu::Item &item, const OmarchyMenu::Guards &guards);
// Every visible menu item, then the rows providers filled in.
QList<Candidate> menuCandidates(const OmarchyMenu::Tree &tree, const OmarchyMenu::Guards &guards,
                                const QHash<QString, QList<OmarchyMenu::Item>> &providerRows);
// Omago's own commands.
QList<Candidate> builtins();
// Window Management's commands, shown while searching.
extern const QString WindowCommandPrefix;
QList<Candidate> windowCommandCandidates();
// Switch Windows: every window, most recently focused first, with the app
// it belongs to found by its class.
extern const QString WindowPrefix;
// `blocks`: Omarchy gives each monitor a block of ten workspaces, and its
// bar numbers each block from 1, so workspace 13 shows as 3.
QList<Section> windowSections(const QJsonArray &clients, const QList<Apps::Entry> &apps, const QString &query,
                              bool blocks = false);
std::optional<Candidate> windowCandidate(const QJsonArray &clients, const QList<Apps::Entry> &apps, const QString &address,
                                         bool blocks = false);
// The name of the app a window class belongs to; the class itself when no
// app claims it.
QString appName(const QList<Apps::Entry> &apps, const QString &windowClass);
// Switch Theme: Omarchy's themes, the current one checked.
extern const QString ThemePrefix;
Candidate themeCandidate(const Themes::Theme &theme, const QString &current);
QList<Section> themeSections(const QList<Themes::Theme> &themes, const QString &current, const QString &query);
// Clipboard History: Pinned in their order, then Today, Yesterday and
// Earlier by the last copy; narrowed to a type and searched.
extern const QString ClipboardPrefix;
Candidate clipboardCandidate(const ClipboardHistory::Entry &entry, qint64 nowMs);
QList<Section> clipboardSections(const QList<ClipboardHistory::Entry> &entries, const QString &query, const QString &filter,
                                 qint64 nowMs);
// Emoji & Symbols: a grid of every emoji, Pinned and Recently Used first,
// with the skin tone applied where it can be.
extern const QString EmojiPrefix;
Candidate emojiCandidate(const Emoji::Item &item, const Emoji::State &state);
QList<Section> emojiSections(const Emoji::Data &data, const QString &query, const Emoji::State &state);
// "Search Google" and "Search DuckDuckGo" for what was typed.
QList<Candidate> fallbacks(const QString &query);

// The calculator's row for what was typed, and a saved calculation's.
extern const QString CalculatorId;
extern const QString HistoryPrefix;
Candidate calculatorCandidate(const Calculator::Result &result);
Candidate historyCandidate(const Calculator::HistoryEntry &entry, qint64 nowMs);
// Calculator History, newest first and filtered by the query: Today, then
// Earlier.
QList<Section> historySections(const QList<Calculator::HistoryEntry> &history, const QString &query, qint64 nowMs);

Candidate decorate(const Candidate &candidate, const Context &context);
bool isEnabled(const Candidate &candidate, const Context &context);

// The rows of one kind in a view of their own (Search Snippets, Search
// Bookmarks): by title while the query is empty, ranked while searching.
QList<Section> kindSections(const QList<Candidate> &candidates, const QString &kind, const QString &sectionId,
                            const QString &query, const Context &context);

// The root list: Favorites, Suggestions, Commands and Applications while the
// query is empty; Results and the fallbacks while typing.
QList<Section> rootSections(const QList<Candidate> &candidates, const QString &query, const Context &context);
// An Omarchy submenu: its children, or its descendants that match.
QList<Section> submenuSections(const QList<Candidate> &candidates, const QString &menuId, const QString &query,
                               const Context &context);

struct Action {
    QString id;
    QString title;
    QString shortcut; // as shown: "Ctrl Shift C"
    QString section;  // primary, copy, favorites, configure, delete
    QString icon;
};

QList<Action> actionsFor(const Candidate &candidate);
// A Clipboard History entry's; `appName` is the window a paste goes to.
QList<Action> clipboardActions(const ClipboardHistory::Entry &entry, const QString &appName);

// An emoji's; `appName` is the window a paste goes to.
QList<Action> emojiActions(const Emoji::Item &item, const Emoji::State &state, const QString &appName);
QList<QPair<QString, QString>> emojiAbout(const Emoji::Item &item, const QString &tone);

// The favourites' new order after `action` (favorite-add, favorite-remove,
// favorite-up, favorite-down) on `id`; nothing for one taken out.
QHash<QString, std::optional<int>> reorderFavorites(const QHash<QString, Settings> &commands, const QString &id,
                                                    const QString &action);

// encodeURIComponent, as the URLs expect.
QString encodeComponent(const QString &text);
QString fallbackUrl(const QString &url, const QString &query);
QString fillArguments(const QString &pattern, const QHash<QString, QString> &values);
// The first required argument left empty, or -1.
int missingArgument(const QList<Argument> &arguments, const QHash<QString, QString> &values);

struct Confirmation {
    QString title;
    QString message;
    QString primary;
    bool destructive = true;
};

// Shut down, restart and log out ask first, and so does emptying
// Calculator History.
std::optional<Confirmation> confirmationFor(const QString &id, const QString &action);

// The About panel's lines: what a row is and where it comes from.
QList<QPair<QString, QString>> aboutFor(const Candidate &candidate, qint64 nowMs);
QString relativeTime(qint64 ms, qint64 nowMs);

// Flea's catalog over the candidates, for the root search.
class Index {
public:
    void load(const QList<Candidate> &candidates);
    // Hits by candidate id; empty when the query is too long for Flea, and
    // then `usable` is false and the fuzzy ranker works alone.
    QHash<QString, Flea::Hit> hits(const QString &query, const QString &sensitivity) const;
    static bool usable(const QString &query);

private:
    Flea::Catalog m_catalog;
    QStringList m_ids;
};

} // namespace RootSearch
