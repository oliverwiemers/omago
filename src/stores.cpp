#include "stores.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <QTimer>

CommandStore::CommandStore(const QString &root, QObject *parent)
    : QObject(parent), m_store(root, root + "/commands.json", 1) {
    read();
    // A hand edit, a checkout or a sync replaces the file; Omago's own
    // writes come back the same way and change nothing.
    auto reread = [this] {
        const auto before = m_commands;
        m_store.reload();
        read();
        bool same = before.size() == m_commands.size();
        for (auto it = before.constBegin(); same && it != before.constEnd(); ++it) {
            const RootSearch::Settings now = m_commands.value(it.key());
            same = m_commands.contains(it.key()) && now.alias == it->alias && now.favoriteOrder == it->favoriteOrder
                   && now.enabled == it->enabled;
        }
        if (!same)
            emit changed();
    };
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, reread);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this, reread] {
        watch();
        reread();
    });
    watch();
}

QJsonObject CommandStore::toJson(const RootSearch::Settings &settings) {
    QJsonObject object;
    if (!settings.alias.isEmpty())
        object.insert("alias", settings.alias);
    if (settings.favoriteOrder)
        object.insert("favoriteOrder", *settings.favoriteOrder);
    if (!settings.enabled)
        object.insert("enabled", false);
    return object;
}

RootSearch::Settings CommandStore::fromJson(const QJsonObject &object) {
    RootSearch::Settings settings;
    settings.alias = object.value("alias").toString().trimmed().toLower();
    if (object.value("favoriteOrder").isDouble())
        settings.favoriteOrder = object.value("favoriteOrder").toInt();
    settings.enabled = object.value("enabled").toBool(true);
    return settings;
}

void CommandStore::read() {
    m_commands.clear();
    const QJsonObject commands = m_store.data().value("commands").toObject();
    for (auto it = commands.constBegin(); it != commands.constEnd(); ++it)
        m_commands.insert(it.key(), fromJson(it.value().toObject()));
}

void CommandStore::update(const QString &id, const std::function<void(RootSearch::Settings &)> &change) {
    RootSearch::Settings settings = m_commands.value(id);
    change(settings);
    if (toJson(settings).isEmpty())
        m_commands.remove(id);
    else
        m_commands.insert(id, settings);
    write();
}

void CommandStore::setFavoriteOrders(const QHash<QString, std::optional<int>> &orders) {
    for (auto it = orders.constBegin(); it != orders.constEnd(); ++it) {
        RootSearch::Settings settings = m_commands.value(it.key());
        settings.favoriteOrder = it.value();
        if (toJson(settings).isEmpty())
            m_commands.remove(it.key());
        else
            m_commands.insert(it.key(), settings);
    }
    write();
}

int CommandStore::merge(const QHash<QString, RootSearch::Settings> &other) {
    QSet<QString> aliases;
    int order = -1;
    for (const RootSearch::Settings &settings : std::as_const(m_commands)) {
        if (!settings.alias.isEmpty())
            aliases.insert(settings.alias);
        if (settings.favoriteOrder)
            order = std::max(order, *settings.favoriteOrder);
    }
    // In the other's order, so its favourites keep theirs.
    QStringList ids = other.keys();
    std::sort(ids.begin(), ids.end(), [&](const QString &a, const QString &b) {
        const auto oa = other.value(a).favoriteOrder, ob = other.value(b).favoriteOrder;
        if (oa.has_value() != ob.has_value())
            return oa.has_value();
        return oa != ob ? oa.value_or(0) < ob.value_or(0) : a < b;
    });
    int changed = 0;
    for (const QString &id : ids) {
        const RootSearch::Settings &theirs = other[id];
        RootSearch::Settings settings = m_commands.value(id);
        bool touched = false;
        const QString alias = theirs.alias.trimmed().toLower();
        if (settings.alias.isEmpty() && !alias.isEmpty() && !aliases.contains(alias)) {
            settings.alias = alias;
            aliases.insert(alias);
            touched = true;
        }
        if (!settings.favoriteOrder && theirs.favoriteOrder) {
            settings.favoriteOrder = ++order;
            touched = true;
        }
        if (settings.enabled && !theirs.enabled) {
            settings.enabled = false;
            touched = true;
        }
        if (touched) {
            m_commands.insert(id, settings);
            ++changed;
        }
    }
    if (changed)
        write();
    return changed;
}

void CommandStore::write() {
    QJsonObject data = m_store.data();
    QJsonObject commands;
    for (auto it = m_commands.constBegin(); it != m_commands.constEnd(); ++it)
        commands.insert(it.key(), toJson(*it));
    data.insert("commands", commands);
    m_store.setData(data);
    // The first write makes the folder and the file, which are then watched.
    QTimer::singleShot(JsonStore::writeDelayMs + 50, this, &CommandStore::watch);
    emit changed();
}

void CommandStore::watch() {
    const QString folder = QFileInfo(m_store.path()).absolutePath();
    if (QFileInfo(folder).isDir() && !m_watcher.directories().contains(folder))
        m_watcher.addPath(folder);
    if (QFileInfo::exists(m_store.path()) && !m_watcher.files().contains(m_store.path()))
        m_watcher.addPath(m_store.path());
}

FrecencyStore::FrecencyStore(const QString &root, QObject *parent)
    : QObject(parent), m_store(root, root + "/db/frecency.json", 1) {
    const QJsonObject data = m_store.data();
    const QJsonObject items = data.value("items").toObject();
    for (auto it = items.constBegin(); it != items.constEnd(); ++it)
        m_items.insert(it.key(), fromJson(it.value().toObject()));
    for (const QJsonValue &query : data.value("searchHistory").toArray())
        if (query.isString() && !query.toString().trimmed().isEmpty())
            m_history << query.toString();
    m_history = m_history.mid(0, SearchHistoryLimit);
}

QStringList FrecencyStore::pushSearchHistory(const QStringList &history, const QString &query) {
    const QString q = query.trimmed();
    if (q.isEmpty())
        return history;
    QStringList list = history;
    list.removeAll(q);
    list.prepend(q);
    return list.mid(0, SearchHistoryLimit);
}

QJsonObject FrecencyStore::toJson(const Frecency::Entry &entry) {
    QJsonObject object;
    if (entry.anchor)
        object.insert("anchor", *entry.anchor);
    object.insert("openedAt", double(entry.openedAt));
    QJsonArray terms;
    for (const Ranker::SearchTerm &term : entry.searchTerms)
        terms << QJsonObject{{"term", term.term}, {"at", double(term.at)}};
    object.insert("searchTerms", terms);
    return object;
}

Frecency::Entry FrecencyStore::fromJson(const QJsonObject &object) {
    Frecency::Entry entry;
    if (object.value("anchor").isDouble())
        entry.anchor = object.value("anchor").toDouble();
    entry.openedAt = qint64(object.value("openedAt").toDouble());
    for (const QJsonValue &value : object.value("searchTerms").toArray()) {
        const QJsonObject term = value.toObject();
        if (term.value("term").isString())
            entry.searchTerms << Ranker::SearchTerm{term.value("term").toString(), qint64(term.value("at").toDouble())};
    }
    return entry;
}

void FrecencyStore::recordVisit(const QString &id, const QString &query, qint64 nowMs) {
    const auto prior = m_items.constFind(id);
    m_items.insert(id, Frecency::recordVisit(prior == m_items.constEnd() ? std::nullopt : std::optional(*prior), nowMs,
                                             query.trimmed()));
    m_history = pushSearchHistory(m_history, query);
    write();
}

Frecency::Entry FrecencyStore::mergeEntry(const Frecency::Entry &mine, const Frecency::Entry &other) {
    Frecency::Entry merged = mine;
    if (other.anchor && (!mine.anchor || *other.anchor > *mine.anchor))
        merged.anchor = other.anchor;
    merged.openedAt = std::max(mine.openedAt, other.openedAt);
    for (const Ranker::SearchTerm &term : other.searchTerms) {
        const bool known = std::any_of(merged.searchTerms.cbegin(), merged.searchTerms.cend(),
                                       [&](const Ranker::SearchTerm &t) { return t.term == term.term; });
        if (!known)
            merged.searchTerms << term;
    }
    std::sort(merged.searchTerms.begin(), merged.searchTerms.end(),
              [](const Ranker::SearchTerm &a, const Ranker::SearchTerm &b) { return a.at > b.at; });
    merged.searchTerms = merged.searchTerms.mid(0, Frecency::MaxSearchTerms);
    return merged;
}

int FrecencyStore::merge(const QHash<QString, Frecency::Entry> &items, const QStringList &searchHistory) {
    int changed = 0;
    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        const auto mine = m_items.constFind(it.key());
        if (mine == m_items.constEnd()) {
            m_items.insert(it.key(), *it);
            ++changed;
        } else if (it->anchor && (!mine->anchor || *it->anchor > *mine->anchor)) {
            m_items.insert(it.key(), mergeEntry(*mine, *it));
            ++changed;
        }
    }
    QStringList history = m_history;
    for (const QString &query : searchHistory)
        if (!query.trimmed().isEmpty() && !history.contains(query.trimmed()))
            history << query.trimmed();
    m_history = history.mid(0, SearchHistoryLimit);
    write();
    return changed;
}

void FrecencyStore::reset(const QString &id) {
    if (m_items.remove(id))
        write();
}

void FrecencyStore::write() {
    QJsonObject data = m_store.data();
    QJsonObject items;
    for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it)
        items.insert(it.key(), toJson(*it));
    data.insert("items", items);
    data.insert("searchHistory", QJsonArray::fromStringList(m_history));
    m_store.setData(data);
    emit changed();
}

CalculatorStore::CalculatorStore(const QString &root, QObject *parent)
    : QObject(parent), m_store(root, root + "/db/calculator.json", 1) {
    for (const QJsonValue &value : m_store.data().value("history").toArray())
        if (const auto entry = fromJson(value.toObject()))
            m_history << *entry;
}

std::optional<Calculator::HistoryEntry> CalculatorStore::entry(const QString &id) const {
    for (const Calculator::HistoryEntry &entry : m_history)
        if (entry.id == id)
            return entry;
    return std::nullopt;
}

void CalculatorStore::save(const Calculator::HistoryEntry &entry, qint64 nowMs) {
    Calculator::HistoryEntry saved = entry;
    if (saved.id.isEmpty())
        saved.id = QString::number(nowMs);
    // Ids are the time saved, as omacast's; two in one millisecond differ.
    while (this->entry(saved.id) && this->entry(saved.id)->query != saved.query)
        saved.id = QString::number(saved.id.toLongLong() + 1);
    m_history = Calculator::pushHistory(m_history, saved, nowMs);
    write();
}

bool CalculatorStore::remove(const QString &id) {
    const auto before = m_history.size();
    m_history.removeIf([&](const Calculator::HistoryEntry &entry) { return entry.id == id; });
    if (m_history.size() == before)
        return false;
    write();
    return true;
}

int CalculatorStore::merge(const QList<Calculator::HistoryEntry> &entries, qint64 nowMs) {
    QSet<QString> queries, ids;
    for (const Calculator::HistoryEntry &entry : std::as_const(m_history)) {
        queries.insert(entry.query);
        ids.insert(entry.id);
    }
    QList<Calculator::HistoryEntry> next = m_history;
    int added = 0;
    for (Calculator::HistoryEntry entry : entries) {
        if (queries.contains(entry.query) || nowMs - entry.createdAt >= Calculator::HistoryMaxAgeMs)
            continue;
        while (entry.id.isEmpty() || ids.contains(entry.id))
            entry.id = QString::number(std::max(entry.createdAt, entry.id.toLongLong()) + 1);
        queries.insert(entry.query);
        ids.insert(entry.id);
        next << entry;
        ++added;
    }
    std::stable_sort(next.begin(), next.end(), [](const Calculator::HistoryEntry &a, const Calculator::HistoryEntry &b) {
        return a.createdAt > b.createdAt;
    });
    m_history = next.mid(0, Calculator::HistoryLimit);
    write();
    return added;
}

void CalculatorStore::clear() {
    m_history.clear();
    write();
}

QJsonObject CalculatorStore::toJson(const Calculator::HistoryEntry &entry) {
    return QJsonObject{{"id", entry.id},     {"query", entry.query}, {"result", entry.result},
                       {"copy", entry.copy}, {"kind", entry.kind},   {"createdAt", double(entry.createdAt)}};
}

std::optional<Calculator::HistoryEntry> CalculatorStore::fromJson(const QJsonObject &object) {
    if (!object.value("id").isString() || !object.value("query").isString() || !object.value("result").isString())
        return std::nullopt;
    Calculator::HistoryEntry entry;
    entry.id = object.value("id").toString();
    entry.query = object.value("query").toString();
    entry.result = object.value("result").toString();
    entry.copy = object.value("copy").isString() ? object.value("copy").toString() : entry.result;
    entry.kind = object.value("kind").toString();
    entry.createdAt = qint64(object.value("createdAt").toDouble());
    return entry;
}

void CalculatorStore::write() {
    QJsonObject data = m_store.data();
    QJsonArray history;
    for (const Calculator::HistoryEntry &entry : m_history)
        history << toJson(entry);
    data.insert("history", history);
    m_store.setData(data);
    emit changed();
}
