#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// What Bonito has picked up from use: which result a query came to mean, how
// often and how recently each item is used, and which action is usual for a
// kind of item. It is kept in one small file under the state directory and
// never leaves the machine.
class Learning {
public:
    // A command as it was run: the ids of its subjects, its action, and its
    // target's id, if it had an item for one.
    struct Sentence {
        QStringList subjects;
        QString action;
        QString target;
        bool operator==(const Sentence &other) const {
            return subjects == other.subjects && action == other.action && target == other.target;
        }
    };

    // An empty path keeps everything in memory, for tests.
    explicit Learning(const QString &path = QString());

    // The user ran `itemId` after typing `query`.
    void recordChoice(const QString &query, const QString &itemId, const QDateTime &when = QDateTime::currentDateTime());
    // The user ran `actionId` on an item of this kind ("App", "File", …).
    void recordAction(const QString &kind, const QString &actionId);
    // The user ran this command. One already there moves to the front.
    void recordSentence(const Sentence &sentence);

    // How strongly earlier choices say that `query` means `itemId`. A choice
    // made with exactly this query counts in full; one made with a shorter
    // query this one starts with counts in part ("fc" teaches "fcp" too). A
    // one-letter choice stays with that one letter, so broad shortcuts don't
    // leak into everything that starts with them.
    int queryBoost(const QString &query, const QString &itemId) const;
    // A small nudge for items used often and lately.
    int usageBoost(const QString &itemId, const QDateTime &now = QDateTime::currentDateTime()) const;
    // The action last used on this kind of item, or an empty string.
    QString preferredAction(const QString &kind) const;
    // The most used items, most used first.
    QStringList favorites(int limit, const QDateTime &now = QDateTime::currentDateTime()) const;
    // The commands run lately, the last one first.
    QList<Sentence> sentences() const { return m_sentences; }

    void clear();

private:
    struct Use {
        int count = 0;
        qint64 last = 0; // seconds since the epoch
    };

    void load();
    void save() const;

    QString m_path;
    QHash<QString, QHash<QString, Use>> m_queries; // query -> item -> use
    QHash<QString, Use> m_items;
    QHash<QString, QString> m_actions;
    QList<Sentence> m_sentences;
};
