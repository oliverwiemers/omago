#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include "flea.h"

// Emoji & Symbols (omacast's core/Emoji.js): the bundled list, Omarchy's
// keywords merged in, search, the sections a grid shows, and skin tones.
// Pure: no files and no state of its own.
namespace Emoji {

constexpr int Columns = 8;
// Two grid lines of recently used emoji.
constexpr int RecentLimit = 16;

// Raycast's skin tones; `modifier` goes after an emoji's first code point.
struct Tone {
    QString id;
    const char *title; // marked for translation
    QString modifier;
};
const QList<Tone> &tones();
bool isTone(const QString &id);

struct Item {
    QString symbol;
    QString name;  // lower case, as Unicode names it
    QString title; // in title case
    QString group; // one of the groups, in English
    bool toneable = false;
    // The name and Omarchy's keywords, lower case: what search reads.
    QString words;
};

struct Data {
    QStringList groups;
    QList<Item> list;
    QHash<QString, int> bySymbol;
};

// `data` is src/emoji.json ({"groups", "emoji": [[symbol, name, group,
// toneable]]}); `keywords` Omarchy's emojis.json ([{"e", "k"}]), merged in
// when it is there.
Data parse(const QByteArray &data, const QByteArray &keywords);

QString titleCase(const QString &name);
QString applyTone(const QString &symbol, const QString &tone);
QStringList codePoints(const QString &symbol);
// The keywords Omarchy adds beyond the name.
QStringList keywords(const Item &item);
// A group's name in the language in use.
QString groupTitle(const QString &group);

// 0 for no match; higher is better. Every word of the query must start a
// word of the name or the keywords. Whole words beat prefixes ("lol" finds 😂
// before 🍭), the name beats the keywords, and the exact name wins.
int matchScore(const Item &item, const QStringList &words);

struct State {
    QStringList pinned;
    QStringList recent; // by frecency, best first
    QString tone = QStringLiteral("none");
    QString filter = QStringLiteral("all"); // all or a group
    // Flea's hits by symbol, for the query; without them matchScore ranks.
    const QHash<QString, Flea::Hit> *hits = nullptr;
};

struct Section {
    QString id;    // pinned, recent, results, group-<n>
    QString title; // in English; translated where shown
    QList<const Item *> items;
};

// With a query, one Results section, best first; without one, Pinned and
// Recently Used, then every group in Unicode's order. A filter shows one
// group and leaves Pinned and Recently Used out.
QList<Section> sections(const Data &data, const QString &query, const State &state);

} // namespace Emoji
