#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

#include "rootsearch.h"

// Script Commands: executables in ~/.config/omago/scripts whose comment
// headers (`# @raycast.title …`) make them commands. A port of omacast's
// core/ScriptCommands.js (MIT, (c) 2026 typecraft and omacast contributors),
// which reads Raycast's format, with Omago's own `@omago.*` headers beside
// it: the same keys, and `input`, `output` and `placeholder`, so a script
// can take text on its standard input and give text or rows back. Pure
// logic; ScriptSource scans the folder and the Backend runs them.
namespace Scripts {

// Only the first lines are read; headers live at the top.
constexpr int HeaderLines = 60;
constexpr qint64 MaxBytes = 2 * 1024 * 1024;
// An inline script runs again after its refreshTime, at the least this.
constexpr int MinRefreshSeconds = 10;
// The argument whose text goes to a script's standard input
// (`@omago.input stdin`), never into its arguments.
extern const QString InputArgument;
// nf-fa-terminal, for a script without an icon of its own.
extern const QString TerminalGlyph;
extern const QString Prefix; // "script:"

struct Command {
    QString path;
    QString title;
    QString mode;        // silent, compact, fullOutput or inline
    QString packageName; // shown as the subtitle
    QString description;
    QString icon;
    QString cwd; // where it runs
    bool needsConfirmation = false;
    int refreshSeconds = 0; // inline's
    QList<RootSearch::Argument> arguments;
    bool stdinInput = false; // the InputArgument's text goes on stdin
    QString output;          // "" (a message), "text" (to paste or copy) or "items" (rows: a script filter)
    QString placeholder = {}; // @omago.placeholder: the input's, or a filter's search field's
};

struct Parsed {
    std::optional<Command> command;
    QString error;
};

// One script's text, read from its first lines.
Parsed parse(const QString &text, const QString &path);

struct Scan {
    QList<Command> commands;
    QStringList problems; // "name: what is wrong"
};
// The folder's scripts: executable regular files of 1 byte to 2 MB, not a
// `.template.`, sorted by name; not its subfolders.
Scan scan(const QString &directory);

struct Run {
    QStringList arguments; // $1..$3
    QByteArray input;      // standard input
    QString error;
    int index = -1; // the argument that is wrong
};
// What a run gets from the values typed into the pills, or the first one
// that is missing or not one of a dropdown's options. An optional argument
// left empty still holds its place as "".
Run prepare(const Command &command, const QHash<QString, QString> &values);
// The program and arguments that run it: from its folder, under a login
// shell for the user's PATH, its errors with its output.
QStringList commandLine(const Command &command, const QStringList &arguments);

QString stripAnsi(const QString &text);

// A script filter's rows. Alfred's Script Filter JSON, `{"items": [...]}`
// (or the list alone), with each item's title, subtitle, arg, uid, valid,
// icon.path, text.copy and quicklookurl, and Omago's `url` and `icon` as
// characters beside them; or, when the output is not JSON, one row a line,
// which Omago ranks against the query itself.
struct Item {
    QString title;
    QString subtitle;
    QString arg;   // ↵ runs the script again with it as $1
    QString uid;
    QString icon;  // a picture file
    QString glyph; // characters, an emoji say
    QString copy;  // what Copy copies, when not the arg or the title
    QString url;   // ↵ opens it instead (http or https)
    bool valid = true;
};
struct Items {
    QList<Item> items;
    bool lines = false;
    QString error;
};
constexpr int MaxItems = 500;
extern const QString ItemPrefix; // "script-item:"
// Relative icon paths are from `folder`, the script's.
Items parseItems(const QByteArray &output, const QString &folder);
RootSearch::Candidate itemCandidate(const Item &item, int index, const Command &command);
// The last non-empty line, without colours.
QString lastLine(const QString &output);

struct Result {
    bool failure = false;
    QString title;
};
// The toast or HUD a finished run shows.
Result outcome(const Command &command, int exitCode, const QString &output);

// A dropdown's option `step` places on from `value`, wrapping; the first or
// last when `value` is none of them.
QString cycleOption(const RootSearch::Argument &argument, const QString &value, int step);
QString optionTitle(const RootSearch::Argument &argument, const QString &value);

// An emoji or other short text stands as it is; anything else (an image
// path, a URL) as the terminal glyph.
QString glyphFor(const QString &icon);
RootSearch::Candidate candidate(const Command &command);

} // namespace Scripts
