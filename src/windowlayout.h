#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>

// Where a window layout command puts a window: Raycast's command names, with
// the geometry worked out from them. Ported from the Window Management of
// oma-cast (core/WindowManagement.js in github.com/oliverwiemers/oma-cast,
// MIT, copyright 2026 typecraft and omacast contributors), down to its
// numbers, which the tests keep. It is only arithmetic: the caller
// passes Hyprland's description of the window and the monitors, and gets back
// the dispatches to send, so the tests cover every command without a desktop.
namespace WindowLayout {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool operator==(const Rect &other) const { return x == other.x && y == other.y && w == other.w && h == other.h; }
};

struct Command {
    QString name;  // "leftHalf", as Raycast names it
    QString title; // "Left Half", in the user's language
};

// Every command, in the order they are offered.
QList<Command> commands();
bool exists(const QString &name);
// "workspace3": the command to move a window to workspace 3 of its monitor.
// These are not offered among the others, but picked by number.
QString workspace(int slot);
// The blocks from Omarchy's ~/.local/state/omarchy/monitors/workspaces, one
// "block<TAB>connector<TAB>identity" a line.
QHash<QString, int> blocks(const QByteArray &state);

// What the desktop adds around a window.
struct Options {
    int top = 0; // Hyprland's gaps_out, side by side
    int right = 0;
    int bottom = 0;
    int left = 0;
    int windowGap = 0; // between two windows: twice gaps_in, as tiling leaves
    int titlebar = 0;  // a title bar drawn above the window, outside its bounds
    int border = 0;    // drawn around the window and its bar
    // Omarchy gives each monitor workspaces 1-10 of its own, from a block of
    // Hyprland's: block 1 is 11-20. Monitor name to block; none means
    // Hyprland's own numbers.
    QHash<QString, int> blocks;
};

// The options from the answers of `hyprctl getoption <name> -j`, and the
// window's tags, which say whether hyprbars draws a bar on it.
Options options(const QJsonObject &gapsOut, const QJsonObject &gapsIn, const QJsonObject &border, const QJsonObject &barsEnabled,
                const QJsonObject &barHeight, const QJsonObject &barTag, const QJsonArray &tags);

// What Bonito remembers of a window it placed: where Restore takes it back to,
// and the last command, so the same half again cycles through its sizes.
struct Memory {
    Rect restore;
    bool floating = false;
    int fullscreen = 0; // Hyprland's fullscreen mode before: 1 maximized, 2 fullscreen
    Rect applied;
    QString command;
    int step = 0;
};

// One dispatch in both spellings: Hyprland configured in Lua takes the first,
// an older one the second with its argument.
struct Dispatch {
    QString lua;
    QString classic;
    QString argument;
};

struct Plan {
    QString error;
    QString address;
    Rect rect;
    QList<Dispatch> dispatches;
    std::optional<Memory> memory; // none: forget the window
};

// Plans one command for a window. `window` is one entry of `hyprctl clients
// -j`, or `hyprctl activewindow -j`; `monitors` is `hyprctl monitors -j`.
Plan plan(const QString &name, const QJsonObject &window, const QJsonArray &monitors, const std::optional<Memory> &memory,
          const Options &options);

} // namespace WindowLayout
