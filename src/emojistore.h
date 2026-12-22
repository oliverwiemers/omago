#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

#include "emoji.h"
#include "jsonstore.h"
#include "ranker.h"
#include "rootsearch.h"

// Emoji & Symbols: the bundled list with Omarchy's keywords, read the first
// time it is needed, and what the user did with it in
// ~/.local/share/omago/db/emoji.json, in omacast's shape ({"items": {symbol:
// visits}, "pinned": [symbol], "skinTone": "none"}).
class EmojiStore : public QObject {
    Q_OBJECT

public:
    // Omarchy's keywords, read in place.
    static QString omarchyKeywords();

    // `root` is ~/.local/share/omago; `keywords` Omarchy's emojis.json.
    EmojiStore(const QString &root, const QString &keywords = omarchyKeywords(), QObject *parent = nullptr);
    ~EmojiStore() override;

    const Emoji::Data &data() const;
    const Emoji::Item *item(const QString &symbol) const;
    // Flea's hits for a query, by symbol; empty when the query is too long
    // for Flea, and then `matchScore` ranks.
    QHash<QString, Flea::Hit> hits(const QString &query) const;
    // What the grid shows: pinned, recently used (best first) and the tone.
    Emoji::State state(qint64 nowMs, const QString &filter = QStringLiteral("all")) const;

    QStringList pinned() const { return m_pinned; }
    QString tone() const { return m_tone; }
    QHash<QString, Frecency::Entry> items() const { return m_items; }
    // An emoji was pasted or copied, after typing `query`.
    void recordVisit(const QString &symbol, const QString &query, qint64 nowMs);
    void setPinned(const QString &symbol, bool pinned);
    bool removeRecent(const QString &symbol);
    void clearRecent();
    void setTone(const QString &tone);
    // Adds what another launcher learned (omago import omacast): an emoji
    // both know keeps the greater score, pins are added after these, and
    // its tone is taken while this one has none.
    void merge(const QHash<QString, Frecency::Entry> &items, const QStringList &pinned, const QString &tone);

    QString problem() const { return m_store.problem(); }
    bool readOnly() const { return m_store.readOnly(); }
    QString path() const { return m_store.path(); }
    bool flush() { return m_store.flush(); }

signals:
    void changed();

private:
    void write();

    QString m_keywords;
    JsonStore m_store;
    QHash<QString, Frecency::Entry> m_items;
    QStringList m_pinned;
    QString m_tone = QStringLiteral("none");
    mutable std::unique_ptr<Emoji::Data> m_data;
    mutable std::unique_ptr<RootSearch::Index> m_index;
};
