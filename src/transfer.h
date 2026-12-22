#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include "quicklinks.h"
#include "snippets.h"

// Snippets and quicklinks in and out of Omago: Raycast's JSON, whose
// placeholders are Omago's own, and espanso's match files, whose cursor,
// clipboard, dates and choices are written in Omago's placeholders. Files
// are only read; what comes in is added beside what is there, and what is
// there already is left alone.
namespace Transfer {

// The snippets an import found, and what in it Omago can't use, each as
// a sentence.
struct Found {
    QList<Snippets::Snippet> snippets;
    QStringList problems;
};

// Raycast's snippets export: [{"name", "text", "keyword"}].
Found fromRaycastSnippets(const QByteArray &json);
QByteArray toRaycastSnippets(const QList<Snippets::Snippet> &snippets);
// Raycast's quicklinks export: [{"name", "link", "openWith"}]. Its
// openWith names a Mac app, so the default browser opens them here.
QList<Quicklinks::Link> fromRaycastQuicklinks(const QByteArray &json, QString *error);
QByteArray toRaycastQuicklinks(const QList<Quicklinks::Link> &links);

// One espanso match file (`file` names it in the problems).
Found fromEspanso(const QString &yaml, const QString &file);
// Snippets with a keyword, as an espanso match file; the others can't be
// triggered there, and a comment at the top names them.
QString toEspanso(const QList<Snippets::Snippet> &snippets);

// strftime's date format (espanso's) as Unicode's pattern (Omago's), and back.
QString fromStrftime(const QString &format);
QString toStrftime(const QString &pattern);

struct Report {
    bool read = false; // the file was there and could be read
    int added = 0;
    int existing = 0; // here already, and left alone
    QStringList problems;
};

// `omago import snippets <path>`: Raycast's JSON, an espanso match file,
// or espanso's match folder.
Report importSnippets(const QString &path, SnippetSource *source);
// `omago import quicklinks <path>`: Raycast's JSON.
Report importQuicklinks(const QString &path, QuicklinkStore *store);
// What it did, for the terminal.
QString summary(const Report &report, const QString &what, const QString &path);

} // namespace Transfer
