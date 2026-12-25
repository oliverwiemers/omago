#pragma once

#include "paths.h"

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

// `omago doctor`: whether everything Omago needs is installed and wired up.
// The client asks the running daemon what only it knows (config.toml's
// mistakes, Hyprland's answer, the clipboard watcher, the file index, the
// programs on the session's PATH) and looks at the rest itself, so it still
// says something useful when no daemon runs. QtCore only, like the client.
namespace Doctor {

enum class State { Ok, Note, Warning, Failure };

struct Check {
    QString group;
    State state = State::Ok;
    QString text;
    QString hint = {}; // what to do about it
};

// What the running daemon says of itself, as `omago call doctor` answers.
struct Daemon {
    QString version;
    qint64 pid = 0;
    bool configFile = false;  // config.toml is there
    QStringList problems;     // its mistakes, with their lines
    bool hyprland = false;    // Hyprland answered
    bool submap = false;      // Hyprland has a submap named omago
    bool clipboard = false;   // Clipboard History is on
    bool recording = false;   // and its watcher runs
    bool index = false;       // Search Files' index is on
    qint64 indexBuilt = 0;    // ms since the epoch; 0 while it is first built
    int indexed = 0;
    QHash<QString, bool> programs; // found on the daemon's PATH
};
QJsonObject toJson(const Daemon &daemon);
std::optional<Daemon> fromJson(const QByteArray &json);

// A program Omago runs: what for, and the package it comes in.
struct Program {
    QString name;
    QString use;
    QString package;
    bool needed = false; // Omago is no use without it
};
QList<Program> programs();
// Every program the checks ask about: those above, Omarchy's commands and
// the password managers' tools.
QStringList programNames();

struct Environment {
    QString home;
    QString omarchy;      // $OMARCHY_PATH, or /usr/share/omarchy
    QString runtime;      // $XDG_RUNTIME_DIR
    Paths paths;          // Omago's own folders
    QStringList dataDirs; // the XDG data folders, the user's first
    QString version;      // this client's
    QString passwordStore; // pass's, $PASSWORD_STORE_DIR or ~/.password-store
    bool hyprland = false; // this is a Hyprland session
    bool answered = false; // something listens on Omago's socket
    qint64 now = 0;        // ms since the epoch
    // Looks a program up when no daemon can.
    std::function<bool(const QString &name)> hasProgram;
};

QList<Check> check(const Environment &environment, const std::optional<Daemon> &daemon);

// For the terminal: each group, then its checks with ✓, i, ! or ✗.
QString text(const QList<Check> &checks);
// For agents: [{group, state, text, hint}].
QByteArray json(const QList<Check> &checks);
bool failed(const QList<Check> &checks);

} // namespace Doctor
