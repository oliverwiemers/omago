#pragma once

#include <QJsonObject>
#include <QMetaType>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

// Clipboard History: categories, one entry per content, retention, pins and
// the detail pane. A port of omacast's core/ClipboardHistory.js (MIT, (c)
// 2026 typecraft and omacast contributors); the watcher and the store are
// around it (clipboardwatcher.h, ClipboardStore below).
namespace ClipboardHistory {

// Text of this many bytes or more lives in a file under clipboard/.
constexpr int InlineTextLimit = 30720;
// Search and the detail pane read only this much of each entry.
constexpr int SearchLimit = 8192;
// Unpinned entries kept whatever their age, so a busy week can't grow the
// store without bound.
constexpr int MaxEntries = 1000;

// The app a copy came from: its window class and its name.
struct Source {
    QString appId;
    QString name;
};

struct Entry {
    QString id;
    QString type; // text or image
    QString text;
    QString path; // an image, or text too long to keep inline
    QString mime;
    QString hash;
    qint64 bytes = 0;
    QStringList categories; // text, link, email, image, file, color
    std::optional<Source> source = {};
    int copyCount = 1;
    qint64 createdAt = 0;
    qint64 updatedAt = 0;
    std::optional<int> pinned = {}; // the order among the pinned
};

// One copy, as the capture script reports it.
struct Observation {
    QString type;
    QString text;
    QString path;
    QString mime;
    QString hash;
    qint64 bytes = 0;
    std::optional<Source> source = {};
    // The selection already there when the watcher started.
    bool initial = false;
};

// The types the list can be narrowed to (Ctrl+P), in order.
QStringList filters();
QString filterTitle(const QString &filter);

// The paths in a text/uri-list of files; none when any line isn't one.
QStringList filePaths(const QString &text);
bool isImagePath(const QString &path);
// "#abc", "#a1b2c3", "#a1b2c3d4", "rgb(1, 2, 3)" and "rgba(…)" as
// "#rrggbb[aa]"; empty for anything else.
QString colorHex(const QString &text);
QStringList categorize(const Observation &observation);
// The most specific category: what the row is shown as.
QString primaryCategory(const Entry &entry);

struct Added {
    QList<Entry> entries;
    std::optional<Entry> entry;
    bool added = false;
};
// Adds a copy, or moves the entry with the same content to the top with one
// more copy and its new source. `self`: Omago's own copy from the history,
// which moves the entry up without counting it.
Added add(const QList<Entry> &entries, const Observation &observation, qint64 nowMs, const QString &id, bool self = false);

struct Pruned {
    QList<Entry> entries;
    QList<Entry> removed;
};
// Drops unpinned entries older than `duration` (P1D … P1Y, unlimited) and
// those past MaxEntries; pinned entries stay.
Pruned prune(const QList<Entry> &entries, qint64 nowMs, const QString &duration);
// The days a duration keeps; 0 for unlimited.
int durationDays(const QString &duration);
// Files of removed entries that no kept entry points at.
QStringList orphanedPaths(const QList<Entry> &removed, const QList<Entry> &kept);

QString title(const Entry &entry);
bool matches(const Entry &entry, const QString &needle, const QString &filter);
QList<Entry> setPinned(const QList<Entry> &entries, const QString &id, bool pin);
// Copies from these apps (window classes, any case) aren't recorded.
bool isIgnoredSource(const std::optional<Source> &source, const QStringList &ignored);

// A Nerd Font glyph for each category.
QString glyph(const QString &category);
QString typeLabel(const QString &category);

struct Detail {
    QString category;
    QString text;  // what the pane shows: the text, or the files one a line
    QString image; // a picture to show
    QString color; // a colour's "#rrggbb"
    QList<QPair<QString, QString>> info;
    QString icon = {}; // a file's type, shown large when there is nothing else
};
Detail detail(const Entry &entry);

QJsonObject toJson(const Entry &entry);
std::optional<Entry> fromJson(const QJsonObject &object);
// A line from the capture script.
std::optional<Observation> parseObservation(const QByteArray &line);

} // namespace ClipboardHistory

Q_DECLARE_METATYPE(ClipboardHistory::Observation)
