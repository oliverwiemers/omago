#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <optional>

#include "config.h"
#include "rootsearch.h"

class AppSource;
class CommandStore;
class FrecencyStore;
class Hyprland;
class MenuSource;
class Platform;

// A list the launcher shows: the root search, an Omarchy submenu, or a field
// that asks for one text (an alias, a web search's query).
struct View {
    QString kind = QStringLiteral("root"); // root, menu or input
    QString title;
    QString menuId;
    // An input view's: the command it is for, what it asks and does.
    QString commandId;
    QString purpose; // alias or argument
    QString argument;
    QString placeholder;
    QString value;
};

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
};

// What an action did, for the window to follow up: close (with a message in
// Omarchy's OSD), show a new view, show a toast, or ask first.
struct Outcome {
    bool close = false;
    QString hud;
    std::optional<View> push = {};
    std::optional<Toast> toast = {};
    std::optional<RootSearch::Confirmation> confirm = {};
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
    QList<RootSearch::Action> actions(const QString &id) const;
    QList<QPair<QString, QString>> about(const QString &id) const;
    QStringList searchHistory() const;

    // Runs `action` on the row `id`. `query` is what was typed, learned as a
    // search term; `arguments` fill a command's inputs.
    Outcome perform(const QString &id, const QString &action, const QString &query,
                    const QHash<QString, QString> &arguments = {}, bool confirmed = false);
    // Saves an alias typed in the alias view.
    Outcome saveAlias(const QString &id, const QString &alias);
    // Puts text on the clipboard (wl-copy, the text on its input).
    void copy(const QString &text);
    // Shows a message in Omarchy's OSD.
    void hud(const QString &message);

    // Where the redirect pages for web searches are written.
    QString runtimeDirectory() const { return m_runtime; }
    static constexpr int redirectLifetimeMs = 60000;

signals:
    // The candidates or what decorates them changed: search again.
    void changed();
    // Something went wrong outside an action (an app that couldn't start).
    void failed(const QString &message);

private:
    RootSearch::Context context() const;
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
};
