#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <optional>

// The apps Omarchy's launcher lists: desktop entries from the XDG data
// folders, the first of each id winning, minus the ones Omarchy hides
// (launcher.hides, Hidden, NoDisplay, OnlyShowIn and NotShowIn), as
// Omarchy's desktop-entries.sh and AppLibrary.qml read them.
namespace Apps {

// One [Desktop Action …] group: "New Incognito Window".
struct Action {
    QString id;
    QString name; // in the user's language where the entry has it
    QString icon;
    QString exec;
};

struct Entry {
    QString id;   // the desktop id: the file's path under applications/, '/' as '-', without .desktop
    QString path; // the file
    QString name; // in the user's language where the entry has it
    QString englishName;
    QString genericName;
    QStringList keywords;
    QString icon;
    QString exec;
    bool terminal = false;
    QString startupClass;
    QList<Action> actions;
    QStringList mimeTypes = {}; // what it opens, from MimeType
};

// Ids in Omarchy's launcher.hides: one per line, a .desktop suffix allowed.
QStringList hides(const QByteArray &contents);

// The folders entries are read from, in the order they count: the user's
// own (XDG_DATA_HOME), XDG_DATA_DIRS, then Nix's profile. Each ends in
// /applications.
QStringList directories();

// The desktops an entry's OnlyShowIn and NotShowIn are held against.
QStringList currentDesktops();

// One entry, or nothing when it isn't an app to list. `language` is an
// Omarchy language code (de, pt-BR).
std::optional<Entry> parse(const QByteArray &contents, const QString &id, const QString &path,
                           const QString &language, const QStringList &desktops);

// Every app in `directories`, by name.
QList<Entry> scan(const QStringList &directories, const QStringList &hidden, const QString &language,
                  const QStringList &desktops);

// An Exec line as the arguments it stands for, field codes still in it.
QStringList execArguments(const QString &exec);
// What a launcher runs for an Exec line: field codes filled in (%i, %c, %k),
// and the files or URLs (%f, %F, %u, %U) with `files`, or dropped.
QStringList command(const QString &exec, const Entry &entry, const QStringList &files = {});
// Whether its Exec line takes files or URLs.
bool takesFiles(const Entry &entry);

// The program and arguments that start an app: a terminal app through
// omarchy-launch-tui, any other through gtk-launch inside a uwsm scope, as
// Omarchy's AppLibrary does.
QStringList launch(const Entry &entry);
// The same for one of its desktop actions, which gtk-launch can't start.
QStringList launch(const Entry &entry, const Action &action);
// The same, opening a file (Open With).
QStringList launchWith(const Entry &entry, const QString &path);

// The mimeapps.list files that say which app opens a type, in the order
// they count (the user's own first), from the XDG variables.
QStringList mimeappsFiles();
// The desktop id (without .desktop) of the app set to open `mimeType`, by
// the first of `files` that names one, or empty.
QString defaultFor(const QString &mimeType, const QStringList &files);

// Keys a Hyprland window class can match for an entry: its desktop id, its
// StartupWMClass, and for a web app the URL in its Exec line (omacast's
// RootSearch.appWindowKeys).
QStringList windowKeys(const Entry &entry);
// The keys one window class stands for (RootSearch.windowClassKeys).
QStringList windowClassKeys(const QString &windowClass);
// The address of the most recently focused mapped window matching `keys`,
// from Hyprland's j/clients, or empty (RootSearch.findAppWindow).
QString findWindow(const QJsonArray &clients, const QStringList &keys);

} // namespace Apps

// The apps, read again when an applications folder or launcher.hides changes.
class AppSource : public QObject {
    Q_OBJECT

public:
    // `hidesFile` is Omarchy's launcher.hides.
    AppSource(const QStringList &directories, const QString &hidesFile, QObject *parent = nullptr);

    const QList<Apps::Entry> &entries() const { return m_entries; }
    const Apps::Entry *entry(const QString &id) const;
    void setLanguage(const QString &language);
    void reload();

    static constexpr int settleMs = 250;

signals:
    void changed();

private:
    void watch();

    QStringList m_directories;
    QString m_hidesFile;
    QString m_language;
    QList<Apps::Entry> m_entries;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
};
