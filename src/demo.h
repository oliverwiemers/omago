#pragma once

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

#include "fakehyprland.h"
#include "media.h"
#include "omarchymenu.h"
#include "paths.h"
#include "platform.h"

// A made-up desktop for `omago --demo`: apps, windows and monitors that
// belong to nobody, a Hyprland of its own and a platform that starts
// nothing. Looks and screenshots use it, so nobody's own apps, windows or
// files are ever shown, and nothing it does reaches the real desktop.
namespace Demo {

// Where the made-up desktop's apps and menu are.
struct Files {
    QStringList applications;
    QString hides;
    MenuSource::Files menu;
    QString workspaces = {}; // Omarchy's monitor blocks
    QString themeName = {};  // Omarchy's current theme.name
    QString programs = {};   // a $PATH of made-up programs, for `>`
    QString home = {};       // where the made-up browsers keep their profiles, and the files
    QString configHome = {};
    QString recentFile = {}; // GTK's recently-used.xbel
    QString mimeapps = {};   // which app opens what
    QString processes = {};  // a made-up /proc
};

// The made-up reminders: one with a message, kept in the runtime folder
// as Omarchy keeps it, and a timer.
inline const QString ReminderUnit = QStringLiteral("omarchy-reminder-25m-1766570000");
inline const QString TimerUnit = QStringLiteral("omarchy-reminder-60m-1766571200");

// A made-up browser profile's bookmark, and the site's icon as the browser
// keeps it.
struct Site {
    QString title;
    QString url;
    QStringList folders = {}; // outermost first, below the bookmarks bar
    QByteArray icon = {};     // PNG; none when empty
    int iconWidth = 32;
    bool bookmarked = true; // false: only the icon is kept, as for a visited site
};
// Writes a Chromium profile's Bookmarks and Favicons into `profile`.
void writeChromium(const QString &profile, const QList<Site> &sites);
// Writes a Firefox profile's places.sqlite and favicons.sqlite into
// `profile`, with a tag that is no bookmark.
void writeFirefox(const QString &profile, const QList<Site> &sites);
// A made-up site icon: a rounded square in `color`.
QByteArray siteIcon(const QColor &color, int size = 32);

// Writes the made-up desktop under `root`: a dozen apps as desktop entries,
// a small Omarchy menu, themes with previews drawn from their colours, and
// what use would have taught Omago (favourites, an alias, frecency,
// exchange rates, Calculator History) into `paths`.
Files populate(const QString &root, const Paths &paths);

// The made-up Hyprland: two monitors, a few windows, listening in `directory`.
std::unique_ptr<FakeHyprland> hyprland(const QString &directory);

// What the made-up desktop's programs print: the menu's guards, the font
// list, the bank's rates, the themes populate() drew, and the scripts.
QByteArray output(const QString &program, const QStringList &arguments, const QByteArray &input = QByteArray());

// The made-up desktop's media players: a radio playing, a paused podcast.
QList<MediaPlayers::Player> players();

// What a look at `omago pick` picks from: made-up branch names, or with
// `files`, made-up paths relative to PickFolder, which doesn't exist.
QByteArray pickInput(bool files);
inline const QString PickFolder = QStringLiteral("/home/ada/Projects");

// Starts nothing and runs nothing.
class Stage : public Platform {
public:
    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override;
    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override;
    void later(int milliseconds, std::function<void()> then) override;
    // Prints what output() has for it, a line at a time, and ends.
    int stream(const QString &program, const QStringList &arguments, const QByteArray &input, Output output,
               Finished done) override;
    void stop(int job) override;
    // Shows nothing.
    bool shell(const QStringList &call) override;
    // Shows nothing either.
    bool notify(const QString &title, const QString &body, const QString &glyph) override;

    static constexpr int StreamLineMs = 10;
};

} // namespace Demo
