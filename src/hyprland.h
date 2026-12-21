#pragma once

#include <QByteArray>
#include <QList>
#include <QLocalSocket>
#include <QObject>
#include <QSizeF>
#include <QString>
#include <QTimer>
#include <functional>

// Hyprland through its two sockets rather than by starting hyprctl: requests
// on .socket.sock ("j/monitors", "/dispatch …"), one per connection, and the
// event stream on .socket2.sock, which keeps what Omago needs to know
// current without asking: the focused monitor, the active window, reloads.
class Hyprland : public QObject {
    Q_OBJECT

public:
    struct Monitor {
        QString name;
        QSizeF size; // in logical pixels, as the layer surface gets it
        double scale = 1;
        bool focused = false;
    };
    using Answer = std::function<void(bool ok, const QByteArray &reply)>;

    // `directory` holds the two sockets; empty when not on Hyprland, and then
    // nothing is asked and every request fails.
    explicit Hyprland(const QString &directory, QObject *parent = nullptr);
    ~Hyprland() override;

    // $XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE, or empty.
    static QString defaultDirectory();

    bool available() const { return !m_directory.isEmpty(); }
    bool connected() const { return m_events.state() == QLocalSocket::ConnectedState; }

    // One request as hyprctl writes it: flags, a slash, the command
    // ("j/monitors", "/dispatch …"). The answer comes on the event loop.
    void request(const QByteArray &command, Answer answer);
    // A dispatcher in the Lua form Hyprland 0.56 and later take, and the
    // classic form when that one isn't understood.
    void dispatch(const QString &lua, const QString &classic, std::function<void(bool ok)> done = {});
    // Sends a request and waits, at most `timeoutMs` for each step, until
    // Hyprland has answered: for the last word on the way out, when no
    // event loop is left to wait on.
    bool requestNow(const QByteArray &command, int timeoutMs = 200);

    QString focusedMonitor() const { return m_focusedMonitor; }
    QList<Monitor> monitors() const { return m_monitors; }
    Monitor monitor(const QString &name) const;
    // The address of the window in front ("0x…"), or empty.
    QString activeWindow() const { return m_activeWindow; }

    static constexpr int requestTimeoutMs = 1000;

signals:
    // Every line of the event stream, as name and data.
    void event(const QString &name, const QString &data);
    void focusedMonitorChanged();
    void monitorsChanged();
    void activeWindowChanged();
    void configReloaded();
    void connectedChanged();

private:
    void handle(const QString &name, const QString &data);
    void refreshMonitors();
    void refreshActiveWindow();
    void setFocusedMonitor(const QString &name);

    QString m_directory;
    QLocalSocket m_events;
    QTimer m_reconnect;
    QString m_focusedMonitor;
    QList<Monitor> m_monitors;
    QString m_activeWindow;
    // Requests still out, so they end with this object.
    QList<QLocalSocket *> m_pending;
};
