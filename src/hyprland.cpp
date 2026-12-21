#include "hyprland.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <memory>

Hyprland::Hyprland(const QString &directory, QObject *parent) : QObject(parent), m_directory(directory) {
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        // Events arrive in pieces; only whole lines count.
        while (m_events.canReadLine()) {
            const QString line = QString::fromUtf8(m_events.readLine()).trimmed();
            const qsizetype split = line.indexOf(">>");
            if (split > 0)
                handle(line.left(split), line.mid(split + 2));
        }
    });
    // Asked afresh on every connection, since anything may have happened
    // while it was down.
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        m_reconnect.setInterval(250);
        refreshMonitors();
        refreshActiveWindow();
        emit connectedChanged();
    });
    // A socket that can't be reached or drops is tried again, less often
    // each time.
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(250);
    connect(&m_events, &QLocalSocket::disconnected, this, [this] {
        emit connectedChanged();
        m_reconnect.start();
    });
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_reconnect, &QTimer::timeout, this, [this] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 30000));
        m_events.abort();
        m_events.connectToServer(m_directory + "/.socket2.sock", QIODevice::ReadOnly);
    });
    if (available())
        m_events.connectToServer(m_directory + "/.socket2.sock", QIODevice::ReadOnly);
}

Hyprland::~Hyprland() {
    m_events.disconnect();
    // Nothing answers into a half-destroyed object.
    for (QLocalSocket *socket : std::as_const(m_pending)) {
        socket->disconnect();
        socket->abort();
        delete socket;
    }
}

QString Hyprland::defaultDirectory() {
    const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (signature.isEmpty() || !runtime.startsWith('/'))
        return {};
    return runtime + "/hypr/" + signature;
}

void Hyprland::request(const QByteArray &command, Answer answer) {
    if (!available()) {
        // Still on the event loop, as a real answer would be.
        QMetaObject::invokeMethod(this, [answer] { answer(false, QByteArray()); }, Qt::QueuedConnection);
        return;
    }
    auto *socket = new QLocalSocket;
    m_pending << socket;
    auto received = std::make_shared<QByteArray>();
    auto answered = std::make_shared<bool>(false);
    auto *timeout = new QTimer(socket);
    timeout->setSingleShot(true);
    auto finish = [this, socket, received, answered, answer, timeout](bool ok) {
        if (*answered)
            return;
        *answered = true;
        timeout->stop();
        m_pending.removeOne(socket);
        socket->disconnect();
        socket->deleteLater();
        answer(ok, *received);
    };
    connect(socket, &QLocalSocket::connected, socket, [socket, command] { socket->write(command); });
    connect(socket, &QLocalSocket::readyRead, socket, [socket, received] { received->append(socket->readAll()); });
    // Hyprland answers and hangs up.
    connect(socket, &QLocalSocket::disconnected, socket, [socket, received, finish] {
        received->append(socket->readAll());
        finish(true);
    });
    connect(socket, &QLocalSocket::errorOccurred, socket, [socket, received, finish](QLocalSocket::LocalSocketError error) {
        if (error != QLocalSocket::PeerClosedError) {
            finish(false);
        } else if (socket->state() == QLocalSocket::UnconnectedState) {
            received->append(socket->readAll());
            finish(true);
        }
    });
    connect(timeout, &QTimer::timeout, socket, [finish] { finish(false); });
    timeout->start(requestTimeoutMs);
    socket->connectToServer(m_directory + "/.socket.sock");
}

void Hyprland::dispatch(const QString &lua, const QString &classic, std::function<void(bool ok)> done) {
    // The slash keeps Hyprland from reading the start of the command as flags.
    request("/dispatch " + lua.toUtf8(), [this, classic, done](bool ok, const QByteArray &reply) {
        if (ok && reply.trimmed() == "ok") {
            if (done)
                done(true);
            return;
        }
        if (classic.isEmpty()) {
            if (done)
                done(false);
            return;
        }
        request("/dispatch " + classic.toUtf8(), [done](bool ok, const QByteArray &reply) {
            if (done)
                done(ok && reply.trimmed() == "ok");
        });
    });
}

bool Hyprland::requestNow(const QByteArray &command, int timeoutMs) {
    if (!available())
        return false;
    QLocalSocket socket;
    socket.connectToServer(m_directory + "/.socket.sock");
    if (!socket.waitForConnected(timeoutMs))
        return false;
    socket.write(command);
    if (!socket.waitForBytesWritten(timeoutMs))
        return false;
    // Hyprland has acted once it answers.
    return socket.waitForReadyRead(timeoutMs);
}

Hyprland::Monitor Hyprland::monitor(const QString &name) const {
    for (const Monitor &monitor : m_monitors)
        if (monitor.name == name)
            return monitor;
    return {};
}

void Hyprland::handle(const QString &name, const QString &data) {
    if (name == "focusedmon") {
        setFocusedMonitor(data.section(',', 0, 0));
    } else if (name == "activewindowv2") {
        const QString address = data.isEmpty() || data.startsWith("0x") ? data : "0x" + data;
        if (address != m_activeWindow) {
            m_activeWindow = address;
            emit activeWindowChanged();
        }
    } else if (name == "monitoradded" || name == "monitorremoved") {
        refreshMonitors();
    } else if (name == "configreloaded") {
        // A scale may have changed with it, and there is no event of its own.
        refreshMonitors();
        emit configReloaded();
    }
    emit event(name, data);
}

void Hyprland::refreshMonitors() {
    request("j/monitors", [this](bool ok, const QByteArray &reply) {
        if (!ok)
            return;
        const QJsonDocument document = QJsonDocument::fromJson(reply);
        if (!document.isArray())
            return;
        QList<Monitor> monitors;
        QString focused;
        for (const QJsonValue &value : document.array()) {
            const QJsonObject object = value.toObject();
            Monitor monitor;
            monitor.name = object.value("name").toString();
            monitor.scale = object.value("scale").toDouble(1);
            if (monitor.scale <= 0)
                monitor.scale = 1;
            QSizeF pixels(object.value("width").toDouble(), object.value("height").toDouble());
            // Turned a quarter (transforms 1, 3, 5 and 7), the screen is laid
            // out the other way round.
            if (object.value("transform").toInt() % 2 == 1)
                pixels.transpose();
            monitor.size = pixels / monitor.scale;
            monitor.focused = object.value("focused").toBool();
            if (monitor.focused)
                focused = monitor.name;
            monitors << monitor;
        }
        m_monitors = monitors;
        emit monitorsChanged();
        if (!focused.isEmpty())
            setFocusedMonitor(focused);
    });
}

void Hyprland::refreshActiveWindow() {
    request("j/activewindow", [this](bool ok, const QByteArray &reply) {
        if (!ok)
            return;
        const QString address = QJsonDocument::fromJson(reply).object().value("address").toString();
        if (address != m_activeWindow) {
            m_activeWindow = address;
            emit activeWindowChanged();
        }
    });
}

void Hyprland::setFocusedMonitor(const QString &name) {
    if (name.isEmpty() || name == m_focusedMonitor)
        return;
    m_focusedMonitor = name;
    for (Monitor &monitor : m_monitors)
        monitor.focused = monitor.name == name;
    emit focusedMonitorChanged();
}
