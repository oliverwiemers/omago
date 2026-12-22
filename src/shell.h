#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

#include "rootsearch.h"

// `> command` in the root search: a shell command run in a terminal, or in
// the background with its output shown, and program names completed from
// $PATH. The command is the user's own text, so it never goes into another
// process's arguments: bash reads it from a private file that removes
// itself, as the rc file of an interactive shell in a terminal (which then
// stays, with the command in its history) or as a login shell's script.
namespace Shell {

extern const QString Prefix;     // ">"
extern const QString RunId;      // the row that runs what was typed
extern const QString ExecPrefix; // a program on $PATH, by name
constexpr int MaxCompletions = 8;

// What follows the prefix, trimmed, or nothing when the query isn't one.
std::optional<QString> command(const QString &query);
// The word being typed when it is still the program's name, or "".
QString programWord(const QString &command);

struct Executable {
    QString name;
    QString folder;
};
// Every executable on `path` (a $PATH), the first of a name winning.
QList<Executable> executables(const QString &path);
// The ones whose names start with `word`, shortest first, at most `most`.
QList<Executable> complete(const QList<Executable> &all, const QString &word, int most = MaxCompletions);

// `text` as one word for bash, in single quotes.
QString quoted(const QString &text);
// What bash reads from `file`: in a terminal, as the rc file of an
// interactive shell (the user's ~/.bashrc first, so aliases work); in the
// background, as a login shell's script from the home folder.
QByteArray terminalScript(const QString &file, const QString &command);
QByteArray backgroundScript(const QString &file, const QString &command);
QStringList terminalLine(const QString &file, const QString &home);
QStringList backgroundLine(const QString &file);

// The row that runs `command`; Tab on it completes the program's name to
// the first of `all` it may be.
RootSearch::Candidate runCandidate(const QString &command, const QList<Executable> &all);
RootSearch::Candidate executableCandidate(const Executable &executable);
QList<RootSearch::Action> actions(const RootSearch::Candidate &candidate);
// The section `> command` shows: the command, then the programs its first
// word may be.
QList<RootSearch::Section> sections(const QString &command, const QList<Executable> &all);

} // namespace Shell
