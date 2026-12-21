#include "fakehyprland.h"

#include <QLocalSocket>

FakeHyprland::FakeHyprland(const QString &directory, QObject *parent) : QObject(parent), m_directory(directory) {
    QLocalServer::removeServer(directory + "/.socket.sock");
    QLocalServer::removeServer(directory + "/.socket2.sock");
    m_requests.setSocketOptions(QLocalServer::UserAccessOption);
    m_events.setSocketOptions(QLocalServer::UserAccessOption);
    m_requests.listen(directory + "/.socket.sock");
    m_events.listen(directory + "/.socket2.sock");

    connect(&m_requests, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_requests.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
                const QString request = QString::fromUtf8(socket->readAll());
                received << request;
                // Flags, a slash, the command, as hyprctl writes it.
                const qsizetype slash = request.indexOf('/');
                const qsizetype space = request.indexOf(' ');
                const QString command = slash >= 0 && (space < 0 || slash < space) ? request.mid(slash + 1) : request;
                QByteArray answer = "unknown request";
                if (command.startsWith("dispatch ")) {
                    answer = dispatchAnswer;
                    for (const QString &form : std::as_const(refused))
                        if (command.contains(form))
                            answer = "Invalid dispatcher";
                } else if (answers.contains(command.trimmed())) {
                    answer = answers.value(command.trimmed());
                }
                socket->write(answer);
                socket->flush();
                socket->disconnectFromServer();
                emit requestReceived(request);
            });
        }
    });
    connect(&m_events, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_events.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            m_listeners << socket;
        }
    });
}

void FakeHyprland::emitEvent(const QString &name, const QString &data) {
    for (const QPointer<QLocalSocket> &socket : std::as_const(m_listeners)) {
        if (socket && socket->state() == QLocalSocket::ConnectedState) {
            socket->write((name + ">>" + data + "\n").toUtf8());
            socket->flush();
        }
    }
}

int FakeHyprland::listeners() const {
    int count = 0;
    for (const QPointer<QLocalSocket> &socket : m_listeners)
        count += socket && socket->state() == QLocalSocket::ConnectedState;
    return count;
}
