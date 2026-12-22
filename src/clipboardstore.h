#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <optional>

#include "clipboardhistory.h"
#include "jsonstore.h"

// Clipboard History on disk: ~/.local/share/omago/db/clipboard.json in
// omacast's shape ({"entries": [...]}, newest first), with images and long
// text as files in ~/.local/share/omago/clipboard/. Both are private, and
// only files inside that folder are ever deleted, whatever the store says.
class ClipboardStore : public QObject {
    Q_OBJECT

public:
    // `root` is ~/.local/share/omago.
    explicit ClipboardStore(const QString &root, QObject *parent = nullptr);

    QList<ClipboardHistory::Entry> entries() const { return m_entries; }
    std::optional<ClipboardHistory::Entry> entry(const QString &id) const;
    // Where the capture script puts images and long text.
    QString directory() const { return m_directory; }
    bool owns(const QString &path) const;

    // How long unpinned entries are kept (P1D … P1Y, unlimited).
    void setRetention(const QString &duration) { m_retention = duration; }
    QString retention() const { return m_retention; }
    // A copy seen on the clipboard. False when it is left out: the
    // selection that was there when the watcher started and is listed
    // already, or a copy from an ignored app (whose file goes again).
    bool record(const ClipboardHistory::Observation &observation, qint64 nowMs, const QStringList &ignored = {});
    // Omago puts this content on the clipboard itself: when it comes back
    // within five seconds it moves up without counting as a copy.
    void markSelf(const QString &hash, qint64 nowMs);
    void setPinned(const QString &id, bool pin, qint64 nowMs);
    bool remove(const QString &id, qint64 nowMs);
    // Everything but the pinned entries; how many went.
    int clearUnpinned(qint64 nowMs);
    // Lets go of what the retention no longer keeps.
    void prune(qint64 nowMs);
    // Entries from elsewhere (an import): those whose content is new are
    // added, and the list is sorted by when each was last copied.
    int merge(const QList<ClipboardHistory::Entry> &entries, qint64 nowMs);

    QString problem() const { return m_store.problem(); }
    bool readOnly() const { return m_store.readOnly(); }
    QString path() const { return m_store.path(); }
    bool flush() { return m_store.flush(); }

    static constexpr int SelfCopyMs = 5000;

signals:
    void changed();

private:
    void update(const QList<ClipboardHistory::Entry> &next, qint64 nowMs);
    void deleteFiles(const QStringList &paths);
    QString newId(qint64 nowMs) const;

    JsonStore m_store;
    QString m_directory;
    QString m_retention = QStringLiteral("P1W");
    QList<ClipboardHistory::Entry> m_entries;
    QString m_selfHash;
    qint64 m_selfAt = 0;
};
