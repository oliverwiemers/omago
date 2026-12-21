#include "jsonstore.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include "paths.h"

JsonStore::JsonStore(const QString &root, const QString &path, int version, Migration migration, QObject *parent)
    : QObject(parent), m_root(root), m_path(path), m_version(version), m_migration(std::move(migration)) {
    m_delay.setSingleShot(true);
    m_delay.setInterval(writeDelayMs);
    connect(&m_delay, &QTimer::timeout, this, [this] { flush(); });
    reload();
}

JsonStore::~JsonStore() { flush(); }

void JsonStore::reload() {
    m_delay.stop();
    m_dirty = false;
    m_readOnly = false;
    m_data = {};
    m_history = {};
    QString problem;

    QFile file(m_path);
    const QString name = QFileInfo(m_path).fileName();
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            m_readOnly = true;
            problem = QStringLiteral("%1 can't be read (%2), so Omago leaves it alone").arg(name, file.errorString());
        } else if (const QByteArray contents = file.readAll(); !contents.trimmed().isEmpty()) {
            // Empty is what a file made ahead of its first write holds.
            QJsonParseError error{};
            const QJsonDocument document = QJsonDocument::fromJson(contents, &error);
            if (!document.isObject()) {
                m_readOnly = true;
                const int line = error.error == QJsonParseError::NoError
                                     ? 1
                                     : int(contents.left(error.offset).count('\n')) + 1;
                problem = QStringLiteral("%1 line %2: %3, so Omago leaves it alone")
                              .arg(name)
                              .arg(line)
                              .arg(error.error == QJsonParseError::NoError ? QStringLiteral("not a JSON object")
                                                                            : error.errorString());
            } else {
                QJsonObject object = document.object();
                const int version = object.value("schemaVersion").toInt(m_version);
                m_history.insert("schemaHistory", object.value("schemaHistory"));
                object.remove("schemaVersion");
                object.remove("schemaHistory");
                if (version > m_version) {
                    m_readOnly = true;
                    m_data = object;
                    problem = QStringLiteral("%1 was written by a newer Omago (schema %2), so this one only reads it")
                                  .arg(name)
                                  .arg(version);
                } else if (version < m_version && m_migration) {
                    m_data = m_migration(object, version);
                    QJsonArray history = m_history.value("schemaHistory").toArray();
                    history.append(QJsonObject{{"from", version},
                                               {"to", m_version},
                                               {"at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}});
                    m_history.insert("schemaHistory", history);
                    m_dirty = true;
                    m_delay.start();
                } else {
                    m_data = object;
                }
            }
        }
    }
    setProblem(problem);
}

void JsonStore::setData(const QJsonObject &data) {
    if (data == m_data)
        return;
    m_data = data;
    m_dirty = true;
    if (!m_readOnly)
        m_delay.start();
}

bool JsonStore::flush() {
    m_delay.stop();
    if (!m_dirty)
        return true;
    // Never over a file this Omago can't understand.
    if (m_readOnly)
        return false;
    if (!write())
        return false;
    m_dirty = false;
    return true;
}

bool JsonStore::write() {
    QString error;
    if (!Private::makeDirectory(m_root, QFileInfo(m_path).absolutePath(), &error) || !Private::makeFile(m_path, &error)) {
        setProblem(error);
        return false;
    }
    QJsonObject object = m_data;
    object.insert("schemaVersion", m_version);
    const QJsonValue history = m_history.value("schemaHistory");
    object.insert("schemaHistory", history.isArray() ? history : QJsonArray());

    // QSaveFile keeps the replaced file's permissions, so the 0600 file made
    // above stays 0600 however the umask is set.
    QSaveFile file(m_path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(object).toJson(QJsonDocument::Indented)) < 0
        || !file.commit()) {
        setProblem(QStringLiteral("%1 could not be saved: %2").arg(QFileInfo(m_path).fileName(), file.errorString()));
        return false;
    }
    setProblem({});
    return true;
}

void JsonStore::setProblem(const QString &problem) {
    if (problem == m_problem)
        return;
    m_problem = problem;
    emit problemChanged();
}
