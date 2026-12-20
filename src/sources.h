#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include "config.h"
#include "item.h"

// Where items come from. Each source is a function from what is on disk (or
// what a tool printed) to a list of items, so it can be tested with a temp
// directory and a string.
namespace Sources {

// Installed applications, from the .desktop files under each data
// directory's applications/ folder; an entry in an earlier directory hides
// one with the same id in a later one. `hidden` lists desktop ids to leave
// out, which is what Omarchy's launcher.hides does for its own launcher.
QList<Item> applications(const QStringList &dataDirectories, const QStringList &hidden = {}, const QString &language = "en");
// One .desktop file as an item, or an invalid item when it isn't an
// application meant to be shown.
Item desktopEntry(const QString &path, const QString &id, const QString &language = "en");
// The ids a hides file lists, one per line.
QStringList hides(const QByteArray &contents);

// The files and folders under the configured folders, each to its depth.
// Hidden entries and ignored names are left out, and links aren't followed.
QList<Item> files(const QList<Config::Folder> &folders, const QStringList &ignore, int limit = 20000);
// What is directly inside a folder, folders first.
QList<Item> folder(const QString &path, int limit = 2000);
// A file or folder as an item; invalid when nothing is there.
Item path(const QString &path);

// Every entry of Omarchy's menu, from its JSONC definition. `translations`
// is the menu's catalog for the current language, when there is one.
QList<Item> omarchyMenu(const QByteArray &jsonc, const QJsonObject &translations = {});
// A bash script that prints the id of every entry whose `when` condition
// holds, so entries that don't apply to this machine can be left out.
QByteArray menuConditions(const QList<Item> &menu);

QList<Item> links(const QList<Config::Link> &links);
QList<Item> custom(const QList<Config::Custom> &items);
// Omarchy's emoji list: [{"e": "😀", "k": "grinning face smile"}].
QList<Item> emoji(const QByteArray &json);
// Omarchy's clipboard history: [{"type": "text", "text": "…"}, {"type": "image", "path": "…"}].
QList<Item> clipboard(const QByteArray &json);
// The scripts in these directories, with what their header comments declare.
QList<Item> scripts(const QStringList &directories);
Item script(const QString &path);
// Open windows, from `hyprctl clients -j`, most recently focused first.
QList<Item> windows(const QByteArray &json);
// Placeholders for what is current: the selection, the clipboard, the last download.
QList<Item> context();
// What Bonito itself can do.
// Omarchy's themes, by the folder names `omarchy theme list --folders` gives,
// each with its preview from the first of `directories` that has the theme.
// `current` is the folder name of the theme in use.
QList<Item> themes(const QStringList &folders, const QStringList &directories, const QString &current);
// The window layouts by name, for the window the launcher is over.
QList<Item> layouts();
// Every Combo Mode key and group, to be found by name as well: id "keys:o s"
// for the keys pressed one after another.
QList<Item> combo(const QList<Config::Binding> &bindings);
QList<Item> commands();
// A source as something to enter.
Item catalog(const QString &source);

// "~/notes" for a path under the home directory.
QString shortened(const QString &path);
// What counts as the home directory when shortening. The demo and the tests
// have a made-up one; empty means the real one.
void setHome(const QString &path);

} // namespace Sources
