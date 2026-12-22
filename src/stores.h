#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

#include "calculator.h"
#include "jsonstore.h"
#include "ranker.h"
#include "rootsearch.h"

// What the user set for each command: ~/.config/omago/commands.json, in
// omacast's shape ({"commands": {"app:firefox": {"alias": "ff",
// "favoriteOrder": 0, "enabled": false}}}), so it can be versioned with the
// rest of the config. Edited by hand, it is read again.
class CommandStore : public QObject {
    Q_OBJECT

public:
    // `root` is ~/.config/omago.
    CommandStore(const QString &root, QObject *parent = nullptr);

    QHash<QString, RootSearch::Settings> commands() const { return m_commands; }
    RootSearch::Settings settings(const QString &id) const { return m_commands.value(id); }
    // Changes one command's settings; one left with nothing set is dropped.
    void update(const QString &id, const std::function<void(RootSearch::Settings &)> &change);
    // New favourite places, from RootSearch::reorderFavorites.
    void setFavoriteOrders(const QHash<QString, std::optional<int>> &orders);
    // Adds what another launcher's settings say (omago import omacast)
    // where these say nothing: an alias no other command has, a favourite
    // after these in its own order, a command turned off. The number of
    // commands changed.
    int merge(const QHash<QString, RootSearch::Settings> &other);
    QString problem() const { return m_store.problem(); }
    bool readOnly() const { return m_store.readOnly(); }
    QString path() const { return m_store.path(); }
    bool flush() { return m_store.flush(); }

    static QJsonObject toJson(const RootSearch::Settings &settings);
    static RootSearch::Settings fromJson(const QJsonObject &object);

signals:
    void changed();

private:
    void read();
    void write();
    void watch();

    JsonStore m_store;
    QHash<QString, RootSearch::Settings> m_commands;
    QFileSystemWatcher m_watcher;
};

// What Omago learned from use: ~/.local/share/omago/db/frecency.json, with
// each command's visits ({"anchor", "openedAt", "searchTerms"}) and the last
// 20 queries something was opened with.
class FrecencyStore : public QObject {
    Q_OBJECT

public:
    // `root` is ~/.local/share/omago; the file is in its db folder.
    FrecencyStore(const QString &root, QObject *parent = nullptr);

    QHash<QString, Frecency::Entry> items() const { return m_items; }
    QStringList searchHistory() const { return m_history; }
    // Something was opened, after typing `query`.
    void recordVisit(const QString &id, const QString &query, qint64 nowMs);
    // Forgets what was learned about one command.
    void reset(const QString &id);
    // Adds what another launcher learned; a command both know keeps the
    // greater score. The number of commands added or raised.
    int merge(const QHash<QString, Frecency::Entry> &items, const QStringList &searchHistory);
    // The two records of one command as one: the greater score, the later
    // visit, the search terms of both.
    static Frecency::Entry mergeEntry(const Frecency::Entry &mine, const Frecency::Entry &other);
    QString problem() const { return m_store.problem(); }
    bool readOnly() const { return m_store.readOnly(); }
    QString path() const { return m_store.path(); }
    bool flush() { return m_store.flush(); }

    static constexpr int SearchHistoryLimit = 20;
    // The query in front, once, and at most 20.
    static QStringList pushSearchHistory(const QStringList &history, const QString &query);
    static QJsonObject toJson(const Frecency::Entry &entry);
    static Frecency::Entry fromJson(const QJsonObject &object);

signals:
    void changed();

private:
    void write();

    JsonStore m_store;
    QHash<QString, Frecency::Entry> m_items;
    QStringList m_history;
};

// Calculator History: ~/.local/share/omago/db/calculator.json, in omacast's
// shape ({"history": [{"id", "query", "result", "copy", "kind",
// "createdAt"}]}), newest first.
class CalculatorStore : public QObject {
    Q_OBJECT

public:
    // `root` is ~/.local/share/omago; the file is in its db folder.
    CalculatorStore(const QString &root, QObject *parent = nullptr);

    QList<Calculator::HistoryEntry> history() const { return m_history; }
    std::optional<Calculator::HistoryEntry> entry(const QString &id) const;
    // A calculation was copied or pasted: it goes to the top.
    void save(const Calculator::HistoryEntry &entry, qint64 nowMs);
    bool remove(const QString &id);
    void clear();
    // Adds calculations not saved here yet, within the history's age and
    // length; the number added.
    int merge(const QList<Calculator::HistoryEntry> &entries, qint64 nowMs);
    QString problem() const { return m_store.problem(); }
    bool readOnly() const { return m_store.readOnly(); }
    QString path() const { return m_store.path(); }
    bool flush() { return m_store.flush(); }

    static QJsonObject toJson(const Calculator::HistoryEntry &entry);
    static std::optional<Calculator::HistoryEntry> fromJson(const QJsonObject &object);

signals:
    void changed();

private:
    void write();

    JsonStore m_store;
    QList<Calculator::HistoryEntry> m_history;
};
