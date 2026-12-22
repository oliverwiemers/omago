#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

#include "rootsearch.h"

// The placeholders snippets and quicklinks share, in Raycast's grammar:
//
//   {clipboard}  {clipboard offset=2}  {selection}  {cursor}  {uuid}
//   {date}  {time}  {datetime}  {day}  with format="yyyy-MM-dd" (Unicode's
//                                     date patterns), offset="+2d -3h" and locale="de"
//   {argument}  {argument name="Tone" default="friendly" options="friendly, short"}
//   {query}      an unnamed argument, as older quicklinks write it
//   {snippet name="Signature"}
//
// each with modifiers after a bar: {clipboard | trim | uppercase}, from
// uppercase, lowercase, trim, percent-encode, json-stringify and raw. A
// quicklink percent-encodes every value unless it says raw. Braces that are
// none of these stay as written, so code and JSON in a snippet are safe.
namespace Placeholders {

// A template, cut into text and placeholders.
struct Token {
    QString text;                    // plain text, or the placeholder as written
    QString name = {};               // empty for plain text
    QHash<QString, QString> options = {};
    QStringList modifiers = {};
};
QList<Token> parse(const QString &text);

// Raycast's limit: a fourth argument with a new name is left at its default.
constexpr int MaxArguments = 3;
// How deep {snippet} may nest, against a snippet that includes itself.
constexpr int MaxDepth = 4;

// The arguments a template asks for, in order, by name. `snippet` finds
// another snippet's text, for the arguments of one it includes.
using SnippetLookup = std::function<std::optional<QString>(const QString &name)>;
QList<RootSearch::Argument> arguments(const QString &text, const SnippetLookup &snippet = {});

// Whether a template reads the clipboard or the selection, so they are only
// fetched for one that does.
bool uses(const QString &text, const QString &name, const SnippetLookup &snippet = {});

enum class Use { Snippet, Link };

struct Env {
    // The text copied `offset` copies ago: 0 is the clipboard now.
    std::function<QString(int offset)> clipboard = {};
    QString selection = {};
    QDateTime now = {};
    QLocale locale = {};
    SnippetLookup snippet = {};
    std::function<QString()> uuid = {}; // QUuid's, unless a test says
};

struct Expansion {
    QString text;
    int cursor = -1;       // where {cursor} was, in `text`; -1 for none
    bool userText = false; // a value came from what the user typed, copied or selected
    QString error = {};    // an argument left empty that has no default
    int missing = -1;      // and its place among the arguments
};

// `values` are the arguments typed, by name.
Expansion expand(const QString &text, const QHash<QString, QString> &values, const Env &env, Use use);

// Unicode's date pattern (yyyy-MM-dd, EEEE, h:mm a) for `when` in `locale`.
QString formatDate(const QDateTime &when, const QString &pattern, const QLocale &locale);
// `when` moved by an offset such as "+2d", "-1M" or "+1y -2h 30m"; nothing
// for one that isn't.
std::optional<QDateTime> shift(const QDateTime &when, const QString &offset);

} // namespace Placeholders
