#pragma once

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>

#include "windowmanagement.h"

class Hyprland;

// Runs Window Management's commands on a window (omacast's
// services/WindowManager.qml): reads Hyprland's description of the window,
// the monitors and the options that draw around windows, plans the command
// (windowmanagement.h), sends the dispatches in order, and remembers each
// window's bounds for Restore and cycling. It also keeps the list of every
// window for Switch Windows, current while it is watched.
class WindowManager : public QObject {
    Q_OBJECT

public:
    using Done = std::function<void(const QString &error)>;

    // `workspacesFile` is Omarchy's ~/.local/state/omarchy/monitors/workspaces.
    WindowManager(Hyprland *hyprland, const QString &workspacesFile, QObject *parent = nullptr);

    static QString defaultWorkspacesFile();

    void setGaps(int screenGap, int windowGap);

    // Runs `name` on the window in front, or on the window at `address`.
    // `done` gets an empty error once Hyprland has taken every dispatch;
    // `failed` is emitted as well when it goes wrong.
    void run(const QString &name, const QString &address = QString(), Done done = {});
    // Closes a window, as its own close button would.
    void close(const QString &address, Done done = {});

    // Every window, as Hyprland's j/clients lists it, most recently focused
    // first; asked for again on refresh, and on every change while watched.
    const QJsonArray &clients() const { return m_clients; }
    // Whether Omarchy numbers workspaces in blocks of ten per monitor.
    bool blocks() const { return m_blocks; }
    bool hasClients() const { return m_loaded; }
    void refreshClients();
    void setWatching(bool watching);

    // How many windows Omago remembers bounds for; closed windows never
    // report back, so the oldest are let go.
    static constexpr int MemoryLimit = 200;
    int remembered() const { return int(m_order.size()); }
    std::optional<WindowManagement::Memory> memory(const QString &address) const;

signals:
    void failed(const QString &message);
    void clientsChanged();

private:
    void plan(const QString &name, const QJsonObject &window, const QJsonArray &monitors, const QHash<QString, QJsonObject> &options,
              Done done);
    void remember(const QString &address, const std::optional<WindowManagement::Memory> &memory);
    void send(QList<WindowManagement::Dispatch> dispatches, Done done);
    void fail(const QString &message, const Done &done);

    Hyprland *m_hyprland;
    QString m_workspacesFile;
    int m_screenGap = 0;
    int m_windowGap = 0;
    QHash<QString, WindowManagement::Memory> m_memory;
    QStringList m_order; // least recently placed first
    QJsonArray m_clients;
    bool m_loaded = false;
    bool m_blocks = false;
    bool m_watching = false;
    QTimer m_settle;
};
