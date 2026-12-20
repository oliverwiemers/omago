#include "ipc.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QStandardPaths>

#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

Ipc::Ipc(const QString &path, QObject *parent) : QObject(parent), m_path(path) {}

QString Ipc::defaultPath() {
    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    return runtime + "/bonito.sock";
}

bool Ipc::listen(Handler handler) {
    return serve([handler = std::move(handler)](const QStringList &words, const Respond &respond) { respond(handler(words)); });
}

bool Ipc::serve(Deferred handler) {
    m_handler = std::move(handler);
    // Only this user may talk to it: what it is asked to run, it runs.
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    // A socket left behind by a Bonito that crashed is in the way otherwise.
    QLocalServer::removeServer(m_path);
    if (!m_server.listen(m_path))
        return false;
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
                if (!socket->canReadLine())
                    return;
                QStringList words;
                for (const QJsonValue &word : QJsonDocument::fromJson(socket->readLine()).array())
                    words << word.toString();
                // The asker may have given up by the time the answer comes.
                m_handler(words, [socket = QPointer<QLocalSocket>(socket)](const Reply &reply) {
                    if (!socket)
                        return;
                    socket->write(QJsonDocument(QJsonObject{{"ok", reply.ok}, {"message", reply.message}}).toJson(QJsonDocument::Compact)
                                  + '\n');
                    socket->flush();
                    socket->disconnectFromServer();
                });
            });
        }
    });
    return true;
}

bool Ipc::send(const QString &path, const QStringList &words, Reply *reply, int timeoutMs) {
    const QByteArray name = path.toLocal8Bit();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (name.size() >= int(sizeof(address.sun_path)))
        return false;
    std::memcpy(address.sun_path, name.constData(), name.size());

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    if (::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        ::close(fd);
        return false;
    }
    const QByteArray line = QJsonDocument(QJsonArray::fromStringList(words)).toJson(QJsonDocument::Compact) + '\n';
    qsizetype written = 0;
    while (written < line.size()) {
        const ssize_t count = ::send(fd, line.constData() + written, line.size() - written, MSG_NOSIGNAL);
        if (count <= 0) {
            ::close(fd);
            return false;
        }
        written += count;
    }
    QByteArray answer;
    pollfd waiting{fd, POLLIN, 0};
    while (!answer.contains('\n') && ::poll(&waiting, 1, timeoutMs) > 0) {
        char buffer[4096];
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count <= 0)
            break;
        answer.append(buffer, count);
    }
    ::close(fd);
    // Connected, so one is running, whatever became of the answer.
    const QJsonObject object = QJsonDocument::fromJson(answer).object();
    reply->ok = object.value("ok").toBool(!answer.isEmpty());
    reply->message = answer.isEmpty() ? QStringLiteral("Bonito did not answer") : object.value("message").toString();
    if (answer.isEmpty())
        reply->ok = false;
    return true;
}
