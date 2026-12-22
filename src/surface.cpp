#include "surface.h"

#include <QGuiApplication>
#include <QJsonObject>
#include <QQuickItem>
#include <QScreen>
#include <QTimer>
#include <cmath>
#include <memory>

#include <LayerShellQt/Window>

#include "client.h"
#include "hyprland.h"

namespace {

double milliseconds(qint64 from, qint64 to) { return from > 0 && to > 0 ? double(to - from) / 1e6 : -1; }

} // namespace

Surface::Surface(QQuickWindow *window, Role *role, Hyprland *hyprland, Mode mode, QObject *parent)
    : QObject(parent), m_window(window), m_role(role), m_hyprland(hyprland), m_mode(mode) {
    // Transparent until shown; the window is drawn but nothing in it is.
    window->contentItem()->setOpacity(0);

    connect(window, &QWindow::activeChanged, this, [this] {
        const bool active = m_window->isActive();
        if (active && m_shown && !m_timings.isEmpty() && m_timings.last().keyboard == 0)
            m_timings.last().keyboard = Client::now();
        // Hyprland ends any grab when a layer takes the keyboard, so the grab
        // starts once the keyboard has come.
        if (active && m_shown && m_role && !m_grabbed) {
            m_grabbed = true;
            m_role->setGrab(true);
        }
        emit keyboardChanged(active);
    });
    for (auto signal : {&QWindow::widthChanged, &QWindow::heightChanged})
        connect(window, signal, this, &Surface::updateContent);
    connect(window, &QWindow::screenChanged, this, &Surface::updateContent);
    connect(window, &QQuickWindow::devicePixelRatioChanged, this, &Surface::updateContent);
    if (hyprland)
        connect(hyprland, &Hyprland::monitorsChanged, this, &Surface::updateContent);

    // The frame that first carries the card: marked while the GUI thread
    // waits for the render thread to take the scene, timed as it goes out.
    connect(
        window, &QQuickWindow::afterSynchronizing, this, [this] { m_frameCarriesCard = m_contentVisible; },
        Qt::DirectConnection);
    connect(
        window, &QQuickWindow::frameSwapped, this,
        [this] {
            if (!m_frameCarriesCard || !m_awaitingFrame.exchange(false))
                return;
            const qint64 at = Client::now();
            QMetaObject::invokeMethod(this, [this, at] {
                if (!m_timings.isEmpty() && m_timings.last().frame == 0)
                    m_timings.last().frame = at;
            });
        },
        Qt::DirectConnection);

    m_revealAnyway.setSingleShot(true);
    m_revealAnyway.setInterval(revealAnywayMs);
    connect(&m_revealAnyway, &QTimer::timeout, this, [this] {
        if (!m_shown || m_contentVisible)
            return;
        qWarning("omago: the window never matched its monitor's size and scale (%gx%g at %g); showing it anyway",
                 double(m_window->width()), double(m_window->height()), m_window->devicePixelRatio());
        m_contentVisible = true;
        m_awaitingFrame = true;
        m_window->contentItem()->setOpacity(1);
        emit contentVisibleChanged();
    });

    // While hidden, the surface follows the focused monitor, so a show on
    // another monitor is as quick as one on the same.
    m_follow.setSingleShot(true);
    m_follow.setInterval(followDelayMs);
    connect(&m_follow, &QTimer::timeout, this, [this] {
        QScreen *target = focusedScreen();
        if (!m_shown && m_window->isVisible() && target && target != m_window->screen()) {
            m_window->hide();
            map(target);
        }
    });
    if (hyprland && mode == Mode::KeepMapped)
        connect(hyprland, &Hyprland::focusedMonitorChanged, &m_follow, qOverload<>(&QTimer::start));

    if (role)
        role->grabCleared = [this] {
            m_grabbed = false;
            if (m_shown)
                emit clickedElsewhere();
        };
}

Surface::~Surface() {
    // The role can outlive the surface.
    if (m_role)
        m_role->grabCleared = nullptr;
}

void Surface::prepare() {
    if (m_mode == Mode::KeepMapped && !m_window->isVisible())
        map(focusedScreen());
}

void Surface::show(qint64 clientClock) {
    if (m_shown)
        return;
    Timing timing;
    timing.client = clientClock;
    timing.request = Client::now();
    m_shown = true;

    QScreen *target = focusedScreen();
    if (m_mode == Mode::Remap || !m_window->isVisible()) {
        timing.remapped = true;
        map(target);
    } else if (target && target != m_window->screen()) {
        timing.remapped = true;
        m_window->hide();
        map(target);
    } else {
        // One commit: the input region comes back with the keyboard.
        m_window->setFlag(Qt::WindowTransparentForInput, false);
        if (m_role)
            m_role->setKeyboard(true);
    }
    if (!m_role)
        m_window->requestActivate();
    if (m_window->isActive())
        timing.keyboard = timing.request;
    m_timings << timing;
    while (m_timings.size() > maxTimings)
        m_timings.removeFirst();

    m_revealAnyway.start();

    emit shownChanged();
    updateContent();
}

void Surface::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_revealAnyway.stop();
    if (m_grabbed) {
        m_grabbed = false;
        m_role->setGrab(false);
    }
    updateContent();
    if (m_mode == Mode::Remap) {
        m_window->hide();
    } else {
        m_window->setFlag(Qt::WindowTransparentForInput, true);
        if (m_role)
            m_role->setKeyboard(false);
        // The focus may have moved on while it was shown.
        if (m_hyprland)
            m_follow.start();
    }
    emit shownChanged();
}

void Surface::map(QScreen *screen) {
    if (m_role) {
        if (screen)
            m_role->setScreen(screen);
        // Said before the surface exists, so its first commit has it.
        m_role->setKeyboard(m_shown);
    }
    m_window->setFlag(Qt::WindowTransparentForInput, !m_shown);
    m_window->show();
}

QScreen *Surface::focusedScreen() const {
    if (!m_hyprland || m_hyprland->focusedMonitor().isEmpty())
        return nullptr;
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *screen : screens)
        if (screen->name() == m_hyprland->focusedMonitor())
            return screen;
    return nullptr;
}

QString Surface::monitor() const {
    QScreen *screen = m_window ? m_window->screen() : nullptr;
    return screen ? screen->name() : QString();
}

bool Surface::sized() const {
    if (!m_role || !m_role->fillsScreen())
        return true;
    QScreen *screen = m_window->screen();
    if (!screen)
        return false;
    QSizeF size = screen->size();
    double scale = screen->devicePixelRatio();
    // Hyprland's word on the scale, when it has said: Qt can still have the
    // one from before the surface entered the output.
    if (m_hyprland) {
        const Hyprland::Monitor monitor = m_hyprland->monitor(screen->name());
        if (!monitor.name.isEmpty()) {
            size = monitor.size;
            scale = monitor.scale;
        }
    }
    return std::abs(m_window->width() - size.width()) <= 1 && std::abs(m_window->height() - size.height()) <= 1
           && std::abs(m_window->devicePixelRatio() - scale) < 0.01;
}

void Surface::updateContent() {
    // Once shown, it stays shown until hidden, even if a late resize comes.
    const bool visible = m_shown && (m_contentVisible || sized());
    if (visible == m_contentVisible)
        return;
    m_contentVisible = visible;
    if (visible)
        m_awaitingFrame = true;
    m_window->contentItem()->setOpacity(visible ? 1 : 0);
    emit contentVisibleChanged();
}

QJsonArray Surface::timingsJson() const {
    QJsonArray all;
    for (const Timing &timing : m_timings) {
        all << QJsonObject{
            {"client", QString::number(timing.client)},
            {"request", QString::number(timing.request)},
            {"keyboard", QString::number(timing.keyboard)},
            {"frame", QString::number(timing.frame)},
            {"remapped", timing.remapped},
            {"clientToRequestMs", milliseconds(timing.client, timing.request)},
            {"requestToKeyboardMs", milliseconds(timing.request, timing.keyboard)},
            {"requestToFrameMs", milliseconds(timing.request, timing.frame)},
            {"clientToFrameMs", milliseconds(timing.client, timing.frame)},
        };
    }
    return all;
}

LayerRole::LayerRole(QWindow *window) : m_window(window), m_grab(window) {
    QObject::connect(&m_grab, &FocusGrab::cleared, &m_grab, [this] {
        if (grabCleared)
            grabCleared();
    });
    // All of this has to be said before the window is first shown.
    auto *layer = LayerShellQt::Window::get(window);
    layer->setLayer(LayerShellQt::Window::LayerOverlay);
    layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom
                                                     | LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight));
    // Over the bar as well, rather than squeezed beside it.
    layer->setExclusiveZone(-1);
    layer->setScope(QStringLiteral("omago"));
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    layer->setWantsToBeOnActiveScreen(true);
}

void LayerRole::setKeyboard(bool exclusive) {
    LayerShellQt::Window::get(m_window)->setKeyboardInteractivity(exclusive ? LayerShellQt::Window::KeyboardInteractivityExclusive
                                                                            : LayerShellQt::Window::KeyboardInteractivityNone);
}

void LayerRole::setScreen(QScreen *screen) {
    auto *layer = LayerShellQt::Window::get(m_window);
    if (screen) {
        // The window's own screen too, so its first buffer has that scale.
        m_window->setScreen(screen);
        layer->setScreen(screen);
    } else
        layer->setWantsToBeOnActiveScreen(true);
}

void Surface::whenKeyboardReleased(std::function<void()> then, int timeoutMs) {
    if (!m_window || !m_window->isActive()) {
        then();
        return;
    }
    // Whichever comes first runs `then`; the other finds it gone.
    auto pending = std::make_shared<std::function<void()>>(std::move(then));
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    auto finish = [pending, timer] {
        timer->deleteLater();
        if (*pending) {
            auto run = std::move(*pending);
            *pending = nullptr;
            run();
        }
    };
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(m_window, &QWindow::activeChanged, this, [this, finish, connection] {
        if (m_window && m_window->isActive())
            return;
        disconnect(*connection);
        finish();
    });
    connect(timer, &QTimer::timeout, this, [finish, connection] {
        QObject::disconnect(*connection);
        finish();
    });
    timer->start(timeoutMs);
}
