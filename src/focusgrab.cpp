#include "focusgrab.h"

#include <QGuiApplication>
#include <QPointer>
#include <QWindow>
#include <QtWaylandClient/QWaylandClientExtensionTemplate>
#include <functional>
#include <qpa/qplatformwindow_p.h>

#include "qwayland-hyprland-focus-grab-v1.h"

namespace {

class Manager : public QWaylandClientExtensionTemplate<Manager, &QtWayland::hyprland_focus_grab_manager_v1::destroy>,
                public QtWayland::hyprland_focus_grab_manager_v1 {
public:
    Manager() : QWaylandClientExtensionTemplate(1) { initialize(); }
};

class Grab : public QtWayland::hyprland_focus_grab_v1 {
public:
    Grab(struct ::hyprland_focus_grab_v1 *object, std::function<void()> cleared)
        : QtWayland::hyprland_focus_grab_v1(object), m_cleared(std::move(cleared)) {}
    ~Grab() override { destroy(); }

protected:
    void hyprland_focus_grab_v1_cleared() override { m_cleared(); }

private:
    std::function<void()> m_cleared;
};

} // namespace

struct FocusGrab::Private {
    QPointer<QWindow> window;
    std::unique_ptr<Manager> manager;
    std::unique_ptr<Grab> grab;
    // Which grab a `cleared` was for, since it is handled a turn later.
    quint64 generation = 0;
};

FocusGrab::FocusGrab(QWindow *window, QObject *parent) : QObject(parent), d(std::make_unique<Private>()) {
    d->window = window;
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland")))
        d->manager = std::make_unique<Manager>();
}

FocusGrab::~FocusGrab() = default;

bool FocusGrab::available() const { return d->manager && d->manager->isActive(); }

bool FocusGrab::active() const { return d->grab != nullptr; }

void FocusGrab::setActive(bool active) {
    ++d->generation;
    d->grab.reset();
    if (!active || !available() || !d->window)
        return;
    auto *native = d->window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    wl_surface *surface = native ? native->surface() : nullptr;
    if (!surface)
        return;
    // The event comes in the middle of Wayland's dispatch; the grab is let go
    // and the news passed on once that is over.
    QPointer<FocusGrab> self(this);
    const quint64 generation = d->generation;
    d->grab = std::make_unique<Grab>(d->manager->create_grab(), [self, generation] {
        QMetaObject::invokeMethod(
            self,
            [self, generation] {
                if (!self || self->d->generation != generation)
                    return;
                ++self->d->generation;
                self->d->grab.reset();
                emit self->cleared();
            },
            Qt::QueuedConnection);
    });
    d->grab->add_surface(surface);
    d->grab->commit();
}
