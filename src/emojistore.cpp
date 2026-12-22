#include "emojistore.h"

#include <QFile>
#include <QJsonArray>
#include <algorithm>

#include "stores.h"

namespace {

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

QString EmojiStore::omarchyKeywords() {
    return QStringLiteral("/usr/share/omarchy/shell/plugins/emojis/emojis.json");
}

EmojiStore::EmojiStore(const QString &root, const QString &keywords, QObject *parent)
    : QObject(parent), m_keywords(keywords), m_store(root, root + "/db/emoji.json", 1) {
    const QJsonObject data = m_store.data();
    const QJsonObject items = data.value("items").toObject();
    for (auto it = items.constBegin(); it != items.constEnd(); ++it)
        m_items.insert(it.key(), FrecencyStore::fromJson(it.value().toObject()));
    for (const QJsonValue &symbol : data.value("pinned").toArray())
        if (symbol.isString() && !m_pinned.contains(symbol.toString()))
            m_pinned << symbol.toString();
    const QString tone = data.value("skinTone").toString();
    m_tone = Emoji::isTone(tone) ? tone : QStringLiteral("none");
}

EmojiStore::~EmojiStore() = default;

const Emoji::Data &EmojiStore::data() const {
    if (!m_data) {
        m_data = std::make_unique<Emoji::Data>(Emoji::parse(readAll(":/emoji.json"), readAll(m_keywords)));
        QList<RootSearch::Candidate> candidates;
        candidates.reserve(m_data->list.size());
        for (const Emoji::Item &item : m_data->list) {
            RootSearch::Candidate c;
            c.id = item.symbol;
            c.title = item.name;
            c.keywords = Emoji::keywords(item);
            candidates << c;
        }
        m_index = std::make_unique<RootSearch::Index>();
        m_index->load(candidates);
    }
    return *m_data;
}

const Emoji::Item *EmojiStore::item(const QString &symbol) const {
    const Emoji::Data &all = data();
    const auto at = all.bySymbol.constFind(symbol);
    return at == all.bySymbol.constEnd() ? nullptr : &all.list[*at];
}

QHash<QString, Flea::Hit> EmojiStore::hits(const QString &query) const {
    data();
    return m_index->hits(query, QStringLiteral("medium"));
}

Emoji::State EmojiStore::state(qint64 nowMs, const QString &filter) const {
    Emoji::State state;
    state.pinned = m_pinned;
    state.tone = m_tone;
    state.filter = filter;
    const double nowSec = double(nowMs) / 1000;
    state.recent = m_items.keys();
    std::sort(state.recent.begin(), state.recent.end(), [&](const QString &a, const QString &b) {
        const double sa = Frecency::score(m_items.value(a).anchor, nowSec);
        const double sb = Frecency::score(m_items.value(b).anchor, nowSec);
        return sa != sb ? sa > sb : a < b;
    });
    return state;
}

void EmojiStore::recordVisit(const QString &symbol, const QString &query, qint64 nowMs) {
    const auto prior = m_items.constFind(symbol);
    m_items.insert(symbol, Frecency::recordVisit(prior == m_items.constEnd() ? std::nullopt : std::optional(*prior),
                                                 nowMs, query.trimmed()));
    write();
}

void EmojiStore::setPinned(const QString &symbol, bool pinned) {
    m_pinned.removeAll(symbol);
    if (pinned)
        m_pinned << symbol;
    write();
}

bool EmojiStore::removeRecent(const QString &symbol) {
    if (!m_items.remove(symbol))
        return false;
    write();
    return true;
}

void EmojiStore::clearRecent() {
    m_items.clear();
    write();
}

void EmojiStore::setTone(const QString &tone) {
    if (!Emoji::isTone(tone) || tone == m_tone)
        return;
    m_tone = tone;
    write();
}

void EmojiStore::merge(const QHash<QString, Frecency::Entry> &items, const QStringList &pinned, const QString &tone) {
    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        const auto mine = m_items.constFind(it.key());
        m_items.insert(it.key(), mine == m_items.constEnd() ? *it : FrecencyStore::mergeEntry(*mine, *it));
    }
    for (const QString &symbol : pinned)
        if (!m_pinned.contains(symbol))
            m_pinned << symbol;
    if (m_tone == "none" && Emoji::isTone(tone))
        m_tone = tone;
    write();
}

void EmojiStore::write() {
    QJsonObject data = m_store.data();
    QJsonObject items;
    for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it)
        items.insert(it.key(), FrecencyStore::toJson(*it));
    data.insert("items", items);
    data.insert("pinned", QJsonArray::fromStringList(m_pinned));
    data.insert("skinTone", m_tone);
    m_store.setData(data);
    emit changed();
}
