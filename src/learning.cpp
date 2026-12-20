#include "learning.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <cmath>

namespace {

// A choice made with the very query being typed outranks any fit of letters.
constexpr int ExactChoice = 400;
constexpr int InheritedChoice = 160;
constexpr int MaxRepeats = 5;
// Enough to find last week's command, few enough to step through.
constexpr int RecentSentences = 50;

// How much a use still counts after this many days.
double freshness(qint64 seconds) {
    const double days = seconds / 86400.0;
    if (days < 1)
        return 1.0;
    if (days < 7)
        return 0.8;
    if (days < 30)
        return 0.5;
    return 0.25;
}

} // namespace

Learning::Learning(const QString &path) : m_path(path) { load(); }

void Learning::recordChoice(const QString &query, const QString &itemId, const QDateTime &when) {
    if (itemId.isEmpty())
        return;
    const qint64 now = when.toSecsSinceEpoch();
    Use &item = m_items[itemId];
    ++item.count;
    item.last = now;
    const QString key = query.trimmed().toLower();
    if (!key.isEmpty()) {
        Use &use = m_queries[key][itemId];
        ++use.count;
        use.last = now;
    }
    save();
}

void Learning::recordAction(const QString &kind, const QString &actionId) {
    if (m_actions.value(kind) == actionId)
        return;
    m_actions[kind] = actionId;
    save();
}

void Learning::recordSentence(const Sentence &sentence) {
    if (sentence.subjects.isEmpty() || sentence.action.isEmpty())
        return;
    m_sentences.removeAll(sentence);
    m_sentences.prepend(sentence);
    while (m_sentences.size() > RecentSentences)
        m_sentences.removeLast();
    save();
}

int Learning::queryBoost(const QString &query, const QString &itemId) const {
    const QString key = query.trimmed().toLower();
    if (key.isEmpty())
        return 0;
    int boost = 0;
    if (const auto exact = m_queries.constFind(key); exact != m_queries.constEnd()) {
        if (const auto use = exact->constFind(itemId); use != exact->constEnd())
            boost = ExactChoice + 40 * qMin(use->count, MaxRepeats);
    }
    // The longest shorter query this one starts with speaks for it too.
    for (int length = key.size() - 1; length >= 2 && boost == 0; --length) {
        const auto shorter = m_queries.constFind(key.left(length));
        if (shorter == m_queries.constEnd())
            continue;
        if (const auto use = shorter->constFind(itemId); use != shorter->constEnd())
            boost = InheritedChoice + 16 * qMin(use->count, MaxRepeats);
    }
    return boost;
}

int Learning::usageBoost(const QString &itemId, const QDateTime &now) const {
    const auto use = m_items.constFind(itemId);
    if (use == m_items.constEnd())
        return 0;
    const double weight = std::log2(1.0 + use->count) * freshness(now.toSecsSinceEpoch() - use->last);
    return qMin(40, int(weight * 10));
}

QString Learning::preferredAction(const QString &kind) const { return m_actions.value(kind); }

QStringList Learning::favorites(int limit, const QDateTime &now) const {
    QStringList ids = m_items.keys();
    std::sort(ids.begin(), ids.end(), [&](const QString &a, const QString &b) {
        const int left = usageBoost(a, now), right = usageBoost(b, now);
        if (left != right)
            return left > right;
        if (m_items[a].last != m_items[b].last)
            return m_items[a].last > m_items[b].last;
        return a < b;
    });
    return ids.mid(0, limit);
}

void Learning::clear() {
    m_queries.clear();
    m_items.clear();
    m_actions.clear();
    m_sentences.clear();
    save();
}

void Learning::load() {
    QFile file(m_path);
    if (m_path.isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    auto readUse = [](const QJsonValue &value) {
        Use use;
        use.count = value.toObject().value("n").toInt();
        use.last = qint64(value.toObject().value("t").toDouble());
        return use;
    };
    const QJsonObject queries = root.value("queries").toObject();
    for (auto query = queries.begin(); query != queries.end(); ++query) {
        const QJsonObject items = query.value().toObject();
        for (auto item = items.begin(); item != items.end(); ++item)
            m_queries[query.key()][item.key()] = readUse(item.value());
    }
    const QJsonObject items = root.value("items").toObject();
    for (auto item = items.begin(); item != items.end(); ++item)
        m_items[item.key()] = readUse(item.value());
    const QJsonObject actions = root.value("actions").toObject();
    for (auto action = actions.begin(); action != actions.end(); ++action)
        m_actions[action.key()] = action.value().toString();
    for (const QJsonValue &value : root.value("sentences").toArray()) {
        const QJsonObject object = value.toObject();
        Sentence sentence;
        for (const QJsonValue &subject : object.value("s").toArray())
            sentence.subjects << subject.toString();
        sentence.action = object.value("a").toString();
        sentence.target = object.value("t").toString();
        if (!sentence.subjects.isEmpty() && !sentence.action.isEmpty() && m_sentences.size() < RecentSentences)
            m_sentences << sentence;
    }
}

void Learning::save() const {
    if (m_path.isEmpty())
        return;
    auto writeUse = [](const Use &use) { return QJsonObject{{"n", use.count}, {"t", double(use.last)}}; };
    QJsonObject queries;
    for (auto query = m_queries.begin(); query != m_queries.end(); ++query) {
        QJsonObject items;
        for (auto item = query->begin(); item != query->end(); ++item)
            items[item.key()] = writeUse(item.value());
        queries[query.key()] = items;
    }
    QJsonObject items;
    for (auto item = m_items.begin(); item != m_items.end(); ++item)
        items[item.key()] = writeUse(item.value());
    QJsonObject actions;
    for (auto action = m_actions.begin(); action != m_actions.end(); ++action)
        actions[action.key()] = action.value();
    QJsonArray sentences;
    for (const Sentence &sentence : m_sentences) {
        QJsonObject object{{"s", QJsonArray::fromStringList(sentence.subjects)}, {"a", sentence.action}};
        if (!sentence.target.isEmpty())
            object["t"] = sentence.target;
        sentences << object;
    }

    // What was typed and run is nobody else's business: the directory is the
    // user's alone, and the file is replaced whole or not at all.
    const QString folder = QFileInfo(m_path).absolutePath();
    if (!QDir(folder).exists()) {
        QDir().mkpath(folder);
        QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    QSaveFile file(m_path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{"queries", queries}, {"items", items}, {"actions", actions}, {"sentences", sentences}}).toJson(QJsonDocument::Compact));
    file.commit();
}
