#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

// `omago setup hyprland`. What Omago needs from Hyprland (a key that opens
// it, its submap for Super+J/K, the daemon started at login) is looked for
// in the user's config, and what is missing is offered as a file of Omago's
// own, ~/.config/hypr/omago.lua, written only once the user has seen the
// plan and said yes. No other file is ever changed: the line that loads
// omago.lua is shown for the user to add to hyprland.lua.
//
// QtCore only, as it runs in the client; `omago doctor` reads the same scan.
namespace HyprSetup {

// A key binding in one of the config's Lua files.
struct Bind {
    QString keys;              // as written: "ALT + SPACE"
    QString description = {};  // its second argument, when that is text
    QString command = {};      // the omago command it runs ("omago toggle"), if any
    QString file = {};         // relative to the folder it was found in
    int line = 0;
    bool universal = false;    // submap_universal = true on its line
};

// Where something was found: a file relative to its folder, and a line.
struct Found {
    QString file;
    int line = 0;
};

struct Scan {
    QList<Bind> binds;              // the user's, in every file but omago.lua
    QList<Bind> defaults;           // Omarchy's own, in its default bindings
    QList<Bind> own;                // omago.lua's
    std::optional<Found> submap;    // hl.define_submap("omago" in the user's files
    std::optional<Found> autostart; // a line that starts omago daemon
    std::optional<Found> required;  // require("hypr.omago")
    std::optional<Found> omacast;   // a line that still runs omacast
    bool ownSubmap = false;
    bool ownAutostart = false;
    bool ownExists = false;
    QString ownText; // omago.lua as it is
};

// Reads every Lua file in `folder` and its subfolders (backups, *.bak.*,
// left out) and Omarchy's default bindings under `omarchy`/default/hypr.
// Comments are left out, so a line kept for going back counts for nothing.
Scan scan(const QString &folder, const QString &omarchy);

// "alt + space", "SPACE+ALT" and "ALT + SPACE" are the same keys:
// "ALT+SPACE", modifiers first in a fixed order.
QString normalKeys(const QString &keys);

// The binding that opens Omago: the user's first that runs `omago toggle`
// (or `omago` alone), else omago.lua's when hyprland.lua loads it.
std::optional<Bind> opener(const Scan &scan);

struct Plan {
    QString text;        // what omago.lua would hold
    QStringList adds;    // what it brings that the config lacks
    QStringList kept;    // what the config has already, and where
    QStringList notes;   // a key it takes from another binding
    bool needed = false; // something is missing
};
// What omago.lua would bring, given what the config has.
Plan plan(const Scan &scan);

struct Options {
    QString folder;  // ~/.config/hypr
    QString omarchy; // $OMARCHY_PATH, or /usr/share/omarchy
    bool yes = false;   // write without asking
    bool print = false; // show the plan and the file, write nothing
    bool hyprland = false; // Hyprland runs, so it can reload
    // Asks on the terminal; false unless the answer is yes.
    std::function<bool(const QString &question)> ask;
    // Runs hyprctl; its exit status, with what it printed.
    std::function<int(const QStringList &arguments, QByteArray *output)> hyprctl;
    std::function<void(const QString &text)> out;
    // The time a replaced omago.lua's backup is named after.
    qint64 now = 0;
};
// The whole command; its exit status.
int run(const Options &options);

} // namespace HyprSetup
