#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>

// One of Omago's JSON files (frecency.json, calculator.json…), in omacast's
// shape so its data imports as it is: an object with `schemaVersion`,
// `schemaHistory` and the store's own keys, pretty-printed with a trailing
// newline. Writes are atomic and gathered for a moment, and the file and its
// folders are private before the first byte is written.
//
// A file that can't be read, doesn't parse, or comes from a newer Omago makes
// the store read-only: it is never overwritten, and `problem` says why.
class JsonStore : public QObject {
    Q_OBJECT

public:
    // Brings data written by an older schema up to the current one.
    using Migration = std::function<QJsonObject(const QJsonObject &data, int fromVersion)>;

    // `root` is the Omago folder the file lives under: everything from there
    // down to the file is made private.
    JsonStore(const QString &root, const QString &path, int version, Migration migration = {},
              QObject *parent = nullptr);
    ~JsonStore() override;

    QString path() const { return m_path; }
    QJsonObject data() const { return m_data; }
    bool readOnly() const { return m_readOnly; }
    QString problem() const { return m_problem; }

    // Replaces the data and writes it a moment later.
    void setData(const QJsonObject &data);
    // Writes what is waiting now. False when it couldn't be written.
    bool flush();
    // Reads the file again, dropping anything not yet written.
    void reload();

    static constexpr int writeDelayMs = 250;

signals:
    void problemChanged();

private:
    bool write();
    void setProblem(const QString &problem);

    QString m_root;
    QString m_path;
    int m_version;
    Migration m_migration;
    QJsonObject m_data;
    QJsonObject m_history; // what the file said about its schema, kept as it was
    bool m_readOnly = false;
    bool m_dirty = false;
    QString m_problem;
    QTimer m_delay;
};
