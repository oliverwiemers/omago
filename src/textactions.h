#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

// What can be done to a piece of text: change its case, tidy its lines,
// encode or decode it, hash it, format JSON or count it. They act on the
// selection (`omago selection`), a Clipboard History entry, or what was
// typed, and each says whether it means anything for a text, so a text
// that isn't JSON or Base64 lists no action that would fail on it. Ported
// and extended from the Tuna-style Omago's actions.
namespace TextActions {

struct Transform {
    QString id;      // upper, snake, json…: a row's id is text:<id>
    QString title;   // translated
    QString english; // the title in English, a keyword where they differ
    QStringList keywords;
    QString glyph;
    // Its result describes the text rather than replacing it (Count).
    bool report = false;
};

// Every transform, in the order they are offered.
QList<Transform> transforms();
std::optional<Transform> transform(const QString &id);

// Whether `id` changes `text` into something worth having: Trim only when
// there is something to trim, Decode Base64 only for Base64 of UTF-8.
bool applies(const QString &id, const QString &text);
// `text` changed by `id`; the text as it was for an unknown id.
QString apply(const QString &id, const QString &text);

// The words of a name or a phrase, for the programmers' cases: split at
// spaces and punctuation, and where "camelCase" or "HTTPServer" change
// case.
QStringList words(const QString &text);

struct Counts {
    int characters = 0; // as the eye counts them: "é" is one, so is "👍🏽"
    int words = 0;
    int lines = 0;
};
Counts count(const QString &text);
// "12 words · 64 characters · 3 lines", in the user's language.
QString countSummary(const QString &text);

// What a selection is: one link (link), a list of files (files, from
// text/uri-list), or text.
QString kindOf(const QString &text, const QString &mime = QString());
// A file list's paths, from text/uri-list.
QStringList paths(const QString &uriList);

// A result on one line, shortened, for a row's subtitle.
QString preview(const QString &text, int length = 80);

} // namespace TextActions
