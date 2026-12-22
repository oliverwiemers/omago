#include "clipboardstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QSet>
#include <algorithm>

#include "paths.h"

ClipboardStore::ClipboardStore(const QString &root, QObject *parent)
    : QObject(parent), m_store(root, root + "/db/clipboard.json", 1), m_directory(root + "/clipboard") {
    Private::makeDirectory(root, m_directory);
    for (const QJsonValue &value : m_store.data().value("entries").toArray())
        if (const auto entry = ClipboardHistory::fromJson(value.toObject()))
            m_entries << *entry;
}

std::optional<ClipboardHistory::Entry> ClipboardStore::entry(const QString &id) const {
    for (const ClipboardHistory::Entry &e : m_entries)
        if (e.id == id)
            return e;
    return std::nullopt;
}

bool ClipboardStore::owns(const QString &path) const {
    if (path.isEmpty() || path.contains("/.."))
        return false;
    const QFileInfo info(path);
    return info.isAbsolute() && QDir::cleanPath(info.absolutePath()) == QDir::cleanPath(m_directory);
}

bool ClipboardStore::record(const ClipboardHistory::Observation &observation, qint64 nowMs, const QStringList &ignored) {
    auto known = [&] {
        return std::any_of(m_entries.begin(), m_entries.end(),
                           [&](const ClipboardHistory::Entry &e) { return e.hash == observation.hash; });
    };
    auto dropFile = [&] {
        if (!known())
            deleteFiles({observation.path});
    };
    if (m_store.readOnly()) {
        dropFile();
        return false;
    }
    if (observation.initial && known())
        return false;
    if (ClipboardHistory::isIgnoredSource(observation.source, ignored)) {
        dropFile();
        return false;
    }
    const bool self = observation.hash == m_selfHash && nowMs - m_selfAt < SelfCopyMs;
    const ClipboardHistory::Added added = ClipboardHistory::add(m_entries, observation, nowMs, newId(nowMs), self);
    if (!added.entry)
        return false;
    update(added.entries, nowMs);
    return true;
}

void ClipboardStore::markSelf(const QString &hash, qint64 nowMs) {
    m_selfHash = hash;
    m_selfAt = nowMs;
}

void ClipboardStore::setPinned(const QString &id, bool pin, qint64 nowMs) {
    update(ClipboardHistory::setPinned(m_entries, id, pin), nowMs);
}

bool ClipboardStore::remove(const QString &id, qint64 nowMs) {
    QList<ClipboardHistory::Entry> next = m_entries;
    if (!next.removeIf([&](const ClipboardHistory::Entry &e) { return e.id == id; }))
        return false;
    update(next, nowMs);
    return true;
}

int ClipboardStore::clearUnpinned(qint64 nowMs) {
    QList<ClipboardHistory::Entry> next = m_entries;
    const int removed = int(next.removeIf([](const ClipboardHistory::Entry &e) { return !e.pinned; }));
    update(next, nowMs);
    return removed;
}

void ClipboardStore::prune(qint64 nowMs) {
    if (!ClipboardHistory::prune(m_entries, nowMs, m_retention).removed.isEmpty())
        update(m_entries, nowMs);
}

int ClipboardStore::merge(const QList<ClipboardHistory::Entry> &entries, qint64 nowMs) {
    QSet<QString> hashes, ids;
    for (const ClipboardHistory::Entry &e : m_entries) {
        hashes.insert(e.hash);
        ids.insert(e.id);
    }
    QList<ClipboardHistory::Entry> next = m_entries;
    int added = 0;
    for (ClipboardHistory::Entry e : entries) {
        if (hashes.contains(e.hash))
            continue;
        while (ids.contains(e.id))
            e.id = newId(nowMs);
        hashes.insert(e.hash);
        ids.insert(e.id);
        next << e;
        ++added;
    }
    std::stable_sort(next.begin(), next.end(), [](const ClipboardHistory::Entry &a, const ClipboardHistory::Entry &b) {
        return a.updatedAt > b.updatedAt;
    });
    update(next, nowMs);
    return added;
}

void ClipboardStore::update(const QList<ClipboardHistory::Entry> &next, qint64 nowMs) {
    if (m_store.readOnly())
        return;
    const ClipboardHistory::Pruned pruned = ClipboardHistory::prune(next, nowMs, m_retention);
    QSet<QString> kept;
    for (const ClipboardHistory::Entry &e : pruned.entries)
        kept.insert(e.id);
    QList<ClipboardHistory::Entry> gone = pruned.removed;
    for (const ClipboardHistory::Entry &e : m_entries)
        if (!kept.contains(e.id))
            gone << e;
    m_entries = pruned.entries;
    QJsonArray array;
    for (const ClipboardHistory::Entry &e : m_entries)
        array << ClipboardHistory::toJson(e);
    QJsonObject data = m_store.data();
    data.insert("entries", array);
    m_store.setData(data);
    deleteFiles(ClipboardHistory::orphanedPaths(gone, m_entries));
    emit changed();
}

void ClipboardStore::deleteFiles(const QStringList &paths) {
    for (const QString &path : paths)
        if (owns(path))
            QFile::remove(path);
}

QString ClipboardStore::newId(qint64 nowMs) const {
    // As omacast's: the time in base 36 and a random tail.
    for (;;) {
        const QString id = QString::number(nowMs, 36) + QString::number(QRandomGenerator::global()->bounded(1000000), 36);
        if (!entry(id))
            return id;
    }
}
