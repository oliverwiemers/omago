#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

// Window Management: Raycast's command names and titles, with the geometry
// worked out from them. A port of omacast's core/WindowManagement.js (MIT,
// (c) 2026 typecraft and omacast contributors), down to its numbers, which
// the tests keep, with the Tuna-style Omago's moves to another monitor and
// workspace, and Minimize, Toggle Fullscreen and Always on Top. It is only
// arithmetic: the caller passes Hyprland's description of the window and the
// monitors and gets back the dispatches to send, so the tests cover every
// command without a desktop.
namespace WindowManagement {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool operator==(const Rect &other) const { return x == other.x && y == other.y && w == other.w && h == other.h; }
    bool operator!=(const Rect &other) const { return !(*this == other); }
};

struct Command {
    QString name;        // "leftHalf", as Raycast names it
    QString title;       // "Left Half", in English
    QStringList keywords; // English too
    QString shortcut;    // "window-left-half"
};

// omacast's 52 commands in its order, then Omago's own: the monitors,
// Minimize, Toggle Fullscreen, Always on Top and the ten workspaces.
const QList<Command> &commands();
// How many of them are omacast's, at the start.
constexpr int LayoutCount = 52;
std::optional<Command> command(const QString &name);
// The title in the user's language.
QString title(const QString &name);
// "First Two Thirds" -> "window-first-two-thirds".
QString shortcutName(const QString &title);
// "workspace3": the command that moves a window to workspace 3 of its
// monitor; 0 for any other name.
QString workspace(int slot);
int workspaceSlot(const QString &name);

// A monitor's usable rectangle in layout coordinates: its logical size (the
// mode's over the scale, turned for a rotated output), less what bars
// reserve and the screen gap.
Rect workArea(const QJsonObject &monitor, int screenGap);
// A monitor's rectangle in layout coordinates, at its logical size.
Rect monitorRect(const QJsonObject &monitor);

// What lies under a point of the layout.
struct Spot {
    QString monitor; // the monitor's name; empty off every monitor
    QString address; // the window's; empty over none
};
// The window under a point, as Hyprland stacks them on the monitor there: a
// window on its special workspace over the rest, a fullscreen one over
// floating and pinned ones, those over tiled ones, and a later one in
// `clients` over an earlier one. `clients` and `monitors` are hyprctl's.
Spot spotAt(const QJsonArray &clients, const QJsonArray &monitors, double x, double y);

// A part of the work area. Edges are rounded rather than sizes, so
// neighbours meet exactly; an edge inside the area gives up half the gap.
Rect fractionRect(const Rect &area, double x, double y, double w, double h, double windowGap);
// Within 2 px on every side.
bool sameRect(const Rect &a, const Rect &b);

// The blocks from Omarchy's ~/.local/state/omarchy/monitors/workspaces, one
// "block<TAB>connector<TAB>identity" a line: monitor name to block.
QHash<QString, int> blocks(const QByteArray &state);
// A number from `hyprctl getoption <name> -j`: its int, or its bool as 0/1.
int optionNumber(const QJsonObject &option);
// The height of hyprbars' title bar on a window with these tags, from the
// plugin's options; 0 when it draws none. With a workspace tag set it draws
// only on windows that carry it ("omarchy-titlebar*": * marks a dynamic tag).
int titlebar(const QJsonObject &enabled, const QJsonObject &height, const QJsonObject &tag, const QJsonArray &tags);

// What the desktop adds around a window.
struct Options {
    int screenGap = 0;
    int windowGap = 0;
    int titlebar = 0; // a title bar drawn above the window, outside its bounds
    int border = 0;   // drawn around the window and its bar
    // Omarchy gives each monitor workspaces 1-10 of its own from a block of
    // Hyprland's: block 1 is 11-20. None means Hyprland's own numbers.
    QHash<QString, int> blocks = {};
};

// What Omago remembers of a window it placed: where Restore takes it back
// to, and the last command, so the same half again cycles through its sizes.
struct Memory {
    Rect restore;
    bool floating = false;
    int fullscreen = 0; // Hyprland's mode before: 1 maximized, 2 fullscreen
    Rect applied;
    QString command;
    int step = 0;
};

// One dispatch in both spellings: Hyprland configured in Lua (0.56 and
// later) takes the first, an older one the second with its argument.
struct Dispatch {
    QString lua;
    QString classic;
    QString argument;

    QString classicLine() const { return argument.isEmpty() ? classic : classic + ' ' + argument; }
};

struct Plan {
    QString error;
    QString address;
    Rect rect;
    QList<Dispatch> dispatches;
    std::optional<Memory> memory = {}; // none: forget the window
};

// Plans one command for a window. `window` is `hyprctl activewindow -j` or
// an entry of `hyprctl clients -j`; `monitors` is `hyprctl monitors -j`;
// `memory` is what the window's last plan returned. A tiled window floats
// first, since Hyprland places only floating windows, and Restore tiles it
// again.
Plan plan(const QString &name, const QJsonObject &window, const QJsonArray &monitors, const std::optional<Memory> &memory,
          const Options &options);

} // namespace WindowManagement
