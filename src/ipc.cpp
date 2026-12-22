// Adapted from the Tuna-style Omago's ipc.cpp.
#include "ipc.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>

Ipc::Ipc(const QString &path, QObject *parent) : QObject(parent), m_path(path) {}

bool Ipc::serve(Handler handler) {
    m_handler = std::move(handler);
    // Only this user may talk to it: what it is asked to run, it runs.
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    // A socket left behind by a daemon that crashed is in the way otherwise;
    // the lock the caller holds says no live one is behind it.
    QLocalServer::removeServer(m_path);
    if (!m_server.listen(m_path))
        return false;
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
                if (!socket->canReadLine())
                    return;
                const QJsonObject object = QJsonDocument::fromJson(socket->readLine()).object();
                Request request;
                for (const QJsonValue &word : object.value("words").toArray())
                    request.words << word.toString();
                request.clock = object.value("clock").toString().toLongLong();
                request.asker = socket;
                // The asker may have given up by the time the answer comes.
                m_handler(request, [socket = QPointer<QLocalSocket>(socket)](const Reply &reply) {
                    if (!socket)
                        return;
                    socket->write(QJsonDocument(QJsonObject{{"ok", reply.ok}, {"message", reply.message}})
                                      .toJson(QJsonDocument::Compact)
                                  + '\n');
                    socket->flush();
                    socket->disconnectFromServer();
                });
            });
        }
    });
    return true;
}
