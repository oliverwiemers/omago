#pragma once

#include <QString>
#include <QStringList>
#include <functional>

// The command line. One Omago daemon stays running so the window is there
// the moment its key is pressed; every later `omago …` only passes its words
// to that one over a socket in the runtime directory and prints the answer.
//
// This half links QtCore and nothing else: a key binding runs it, and every
// key typed before it reaches the daemon still goes to the window underneath.
namespace Client {

struct Reply {
    bool ok = true;
    QString message;
};

// $XDG_RUNTIME_DIR/omago.sock, or omago-demo.sock for the made-up desktop,
// so a demo never answers for the real one.
QString socketPath(bool demo);
// Held by the running daemon for as long as it runs.
QString lockPath(bool demo);

// Nanoseconds on the wall clock, which the client stamps on what it sends so
// the daemon can tell how long the hotkey took to reach it.
qint64 now();

// Passes the words to the running daemon. False when none is listening. It
// uses the socket directly, with no event loop behind it. A negative timeout
// waits as long as it takes.
bool send(const QString &path, const QStringList &words, Reply *reply, int timeoutMs = 3000, qint64 clock = 0);

// The views a key binding opens by name (`omago toggle clipboard`): each
// name is the view's kind, opened by a builtin command.
QStringList viewNames();
// The builtin that opens the view, or nothing for a name that isn't one.
QString viewCommand(const QString &name);

// `omago pick`'s words for the daemon: pick, the prompt, files or text,
// multi or one, the folder relative paths are from, then the lines of
// `input`, one item a line. Blank lines are left out. Empty, with `error`
// set, for an option it doesn't take; empty alone when there is nothing to
// pick from.
QStringList pickWords(const QStringList &options, const QByteArray &input, const QString &folder, QString *error);

// The daemon program: beside this one in a build, or where it is installed.
QString daemonPath();
// And `omago`, seen from the daemon, for what a reminder's unit runs.
QString clientPath();
// A reminder's unit as Omago names it: omarchy-reminder-10m-1766580000.
bool reminderUnit(const QString &word);

struct Options {
    QString socket;      // defaults to socketPath()
    QString daemon;      // defaults to daemonPath()
    // Starts the daemon in the background; tests swap it.
    std::function<bool(const QString &daemon)> start;
};

// The whole command line, returning the exit status. May replace the process
// with the daemon (`omago daemon`, `--demo`, an offscreen look).
int main(int argc, char **argv, Options options = {});

} // namespace Client
