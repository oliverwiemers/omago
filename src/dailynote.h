#pragma once

#include <QDate>
#include <QLocale>
#include <QString>
#include <QTime>
#include <optional>

// Quick capture to a daily note: a Markdown file a day, in a folder of the
// user's (~/Notes by default), each entry a list item with its time. The
// file is the user's own; Omago only ever adds to its end.
namespace DailyNote {

// The folder and the file name's date pattern, as [notes] says.
struct Settings {
    QString folder = QStringLiteral("~/Notes");
    QString file = QStringLiteral("yyyy-MM-dd"); // a Unicode date pattern; .md is added
};

// Today's note (or `date`'s): ~ is `home`, and a folder that isn't
// absolute is under it.
QString path(const Settings &settings, const QDate &date, const QString &home);

// "note buy milk": what is after the word "note". Nothing for anything else.
std::optional<QString> parse(const QString &query);

// An entry: "- 14:05 Buy milk", with further lines indented under it.
QString entry(const QString &text, const QTime &time, const QLocale &locale);

// The file's content with the entry added at its end; a new file starts
// with the day as its heading.
QByteArray append(const QByteArray &existing, const QString &entry, const QString &heading);

// Adds an entry to the note at `path`, made private when Omago makes it: the
// folder 0700, the file 0600. Says why not in `error`.
bool add(const QString &path, const QString &entry, const QString &heading, QString *error);

} // namespace DailyNote
