#include "windowmanager.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <algorithm>
#include <climits>
#include <memory>

#include "hyprland.h"

namespace {

// What a run asks Hyprland for besides the window: the monitors, the border
// width, and hyprbars' options, which Omarchy turns on for floating
// workspaces. A plugin that isn't loaded answers "no such option", which
// reads as nothing.
const QList<QPair<QString, QByteArray>> optionRequests{
    {"monitors", "j/monitors"},
    {"border", "j/getoption general:border_size"},
    {"bars", "j/getoption plugin:hyprbars:enabled"},
    {"barHeight", "j/getoption plugin:hyprbars:bar_height"},
    {"barTag", "j/getoption plugin:hyprbars:workspace_tag"},
};

// The events after which the list of windows may have changed.
const QStringList clientEvents{"openwindow",  "closewindow",        "movewindowv2", "windowtitlev2", "activewindowv2",
                               "changefloatingmode", "fullscreen", "pin",          "minimized"};

} // namespace

WindowManager::WindowManager(Hyprland *hyprland, const QString &workspacesFile, QObject *parent)
    : QObject(parent), m_hyprland(hyprland), m_workspacesFile(workspacesFile) {
    // A burst of events (a window opening sends several) asks once.
    m_settle.setSingleShot(true);
    m_settle.setInterval(40);
    connect(&m_settle, &QTimer::timeout, this, &WindowManager::refreshClients);
    if (m_hyprland) {
        connect(m_hyprland, &Hyprland::event, this, [this](const QString &name, const QString &) {
            if (m_watching && clientEvents.contains(name))
                m_settle.start();
        });
    }
}

QString WindowManager::defaultWorkspacesFile() {
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (!state.startsWith('/'))
        state = QDir::homePath() + "/.local/state";
    return state + "/omarchy/monitors/workspaces";
}

void WindowManager::setGaps(int screenGap, int windowGap) {
    m_screenGap = std::max(0, screenGap);
    m_windowGap = std::max(0, windowGap);
}

std::optional<WindowManagement::Memory> WindowManager::memory(const QString &address) const {
    const auto found = m_memory.constFind(address);
    if (found == m_memory.constEnd())
        return std::nullopt;
    return *found;
}

void WindowManager::fail(const QString &message, const Done &done) {
    emit failed(message);
    if (done)
        done(message);
}

void WindowManager::run(const QString &name, const QString &address, Done done) {
    if (!WindowManagement::command(name)) {
        fail(tr("Unknown window command %1").arg(name), done);
        return;
    }
    if (!m_hyprland || !m_hyprland->available()) {
        fail(tr("Hyprland can't be reached"), done);
        return;
    }
    // The answers come in any order; the plan is made once all are in.
    struct Gathered {
        QJsonObject window;
        bool windowOk = false;
        bool gone = false; // the window asked for by address has closed
        QHash<QString, QByteArray> replies;
        int waiting = 0;
    };
    auto gathered = std::make_shared<Gathered>();
    gathered->waiting = int(optionRequests.size()) + 1;
    QPointer<WindowManager> self(this);
    auto arrived = [self, gathered, name, done] {
        if (--gathered->waiting > 0 || !self)
            return;
        if (!gathered->windowOk) {
            self->fail(gathered->gone ? tr("The window has closed") : tr("No focused window"), done);
            return;
        }
        QHash<QString, QJsonObject> options;
        for (auto it = gathered->replies.cbegin(); it != gathered->replies.cend(); ++it)
            options[it.key()] = QJsonDocument::fromJson(it.value()).object();
        const QJsonArray monitors = QJsonDocument::fromJson(gathered->replies.value("monitors")).array();
        self->plan(name, gathered->window, monitors, options, done);
    };
    // Hyprland goes on calling the window under Omago's layer the active one
    // while the launcher is open, so it can be asked for at once.
    if (address.isEmpty()) {
        m_hyprland->request("j/activewindow", [gathered, arrived](bool ok, const QByteArray &reply) {
            gathered->window = QJsonDocument::fromJson(reply).object();
            gathered->windowOk = ok && !gathered->window.isEmpty();
            arrived();
        });
    } else {
        m_hyprland->request("j/clients", [gathered, arrived, address](bool ok, const QByteArray &reply) {
            for (const QJsonValue &value : QJsonDocument::fromJson(reply).array())
                if (value.toObject().value("address").toString() == address)
                    gathered->window = value.toObject();
            gathered->windowOk = ok && !gathered->window.isEmpty();
            gathered->gone = ok && gathered->window.isEmpty();
            arrived();
        });
    }
    for (const auto &[key, command] : optionRequests) {
        m_hyprland->request(command, [gathered, arrived, key = key](bool ok, const QByteArray &reply) {
            if (ok)
                gathered->replies[key] = reply;
            arrived();
        });
    }
}

void WindowManager::plan(const QString &name, const QJsonObject &window, const QJsonArray &monitors,
                         const QHash<QString, QJsonObject> &options, Done done) {
    WindowManagement::Options settings;
    settings.screenGap = m_screenGap;
    settings.windowGap = m_windowGap;
    settings.border = std::max(0, WindowManagement::optionNumber(options.value("border")));
    settings.titlebar = WindowManagement::titlebar(options.value("bars"), options.value("barHeight"), options.value("barTag"),
                                                   window.value("tags").toArray());
    // Read when it counts, as Omarchy rewrites it when a monitor comes or goes.
    if (WindowManagement::workspaceSlot(name)) {
        QFile file(m_workspacesFile);
        if (file.open(QIODevice::ReadOnly))
            settings.blocks = WindowManagement::blocks(file.read(64 * 1024));
    }
    const QString address = window.value("address").toString();
    const WindowManagement::Plan plan = WindowManagement::plan(name, window, monitors, memory(address), settings);
    if (!plan.error.isEmpty()) {
        fail(plan.error, done);
        return;
    }
    remember(plan.address, plan.memory);
    send(plan.dispatches, done);
}

void WindowManager::remember(const QString &address, const std::optional<WindowManagement::Memory> &memory) {
    m_order.removeOne(address);
    if (!memory) {
        m_memory.remove(address);
        return;
    }
    m_memory[address] = *memory;
    m_order << address;
    while (m_order.size() > MemoryLimit)
        m_memory.remove(m_order.takeFirst());
}

// One after another, as each depends on the last: a window floats before it
// can be sized, and is sized before it is moved.
void WindowManager::send(QList<WindowManagement::Dispatch> dispatches, Done done) {
    if (dispatches.isEmpty()) {
        if (done)
            done(QString());
        return;
    }
    const WindowManagement::Dispatch first = dispatches.takeFirst();
    QPointer<WindowManager> self(this);
    m_hyprland->dispatch(first.lua, first.classicLine(), [self, dispatches, done, first](bool ok) {
        if (!self)
            return;
        if (!ok) {
            self->fail(tr("Hyprland refused %1").arg(first.classic), done);
            return;
        }
        self->send(dispatches, done);
    });
}

void WindowManager::close(const QString &address, Done done) {
    static const QRegularExpression pattern("^0x[0-9a-fA-F]+$");
    if (!pattern.match(address).hasMatch()) {
        fail(tr("No focused window"), done);
        return;
    }
    if (!m_hyprland || !m_hyprland->available()) {
        fail(tr("Hyprland can't be reached"), done);
        return;
    }
    send({{QStringLiteral("hl.dsp.window.close({ window = \"address:%1\" })").arg(address), "closewindow", "address:" + address}},
         done);
}

void WindowManager::refreshClients() {
    if (!m_hyprland || !m_hyprland->available())
        return;
    QFile file(m_workspacesFile);
    m_blocks = file.open(QIODevice::ReadOnly) && !WindowManagement::blocks(file.read(64 * 1024)).isEmpty();
    QPointer<WindowManager> self(this);
    m_hyprland->request("j/clients", [self](bool ok, const QByteArray &reply) {
        if (!self || !ok)
            return;
        const QJsonDocument document = QJsonDocument::fromJson(reply);
        if (!document.isArray())
            return;
        QList<QJsonObject> windows;
        for (const QJsonValue &value : document.array()) {
            const QJsonObject window = value.toObject();
            // An unmapped window is one Hyprland keeps but doesn't show.
            if (window.value("mapped").toBool(true) && !window.value("address").toString().isEmpty())
                windows << window;
        }
        // 0 is the window in front, higher was focused longer ago.
        std::stable_sort(windows.begin(), windows.end(), [](const QJsonObject &a, const QJsonObject &b) {
            const int left = a.value("focusHistoryID").toInt(INT_MAX), right = b.value("focusHistoryID").toInt(INT_MAX);
            return left < right;
        });
        QJsonArray clients;
        for (const QJsonObject &window : windows)
            clients << window;
        if (self->m_loaded && clients == self->m_clients)
            return;
        self->m_clients = clients;
        self->m_loaded = true;
        emit self->clientsChanged();
    });
}

void WindowManager::setWatching(bool watching) {
    m_watching = watching;
    if (!watching)
        m_settle.stop();
}
