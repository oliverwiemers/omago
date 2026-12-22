#pragma once

#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <atomic>
#include <functional>

#include "focusgrab.h"

class Hyprland;
class QScreen;

// The launcher's window on the desktop: a layer-shell surface over the whole
// focused monitor, with the card drawn in it.
//
// Mapping a new layer surface costs about 130 ms before the card is on screen
// (omacast measured it), so after the first show the surface stays mapped:
// hidden means its content transparent, no input region and no keyboard.
// Showing flips those back in one commit. It is mapped again only to move to
// another monitor. The content stays transparent until the surface has the
// monitor's size and scale, so the first frame is never drawn at scale 1.
class Surface : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool contentVisible READ contentVisible NOTIFY contentVisibleChanged)

public:
    // What the desktop is told about the window. On Wayland the layer-shell
    // surface; offscreen nothing; in tests a fake that writes it down.
    class Role {
    public:
        virtual ~Role() = default;
        // Keyboard interactivity: exclusive while shown, none while hidden.
        virtual void setKeyboard(bool exclusive) = 0;
        // The output to map on next.
        virtual void setScreen(QScreen *screen) = 0;
        // Whether the window covers its screen, so its size is the screen's.
        virtual bool fillsScreen() const = 0;
        // Holds Hyprland's focus grab on the window, from when it has the
        // keyboard until it is hidden, or lets it go. The window covers only
        // its own monitor, so a click on another one reaches it only this way.
        virtual void setGrab(bool active) { (void)active; }
        // Set by the surface: called when the compositor ends the grab.
        std::function<void()> grabCleared;
    };

    // Hidden content waits for the monitor's size and scale at most this long; a
    // scale Qt rounds differently from Hyprland must not keep the card away.
    static constexpr int revealAnywayMs = 300;
    // Focus moving between monitors settles before the hidden surface follows.
    static constexpr int followDelayMs = 150;

    enum class Mode {
        KeepMapped, // the default: mapped once, hidden by transparency
        Remap,      // unmapped on every hide and mapped on every show, to compare
    };

    // When one show reached each stage, in nanoseconds on the wall clock
    // (Client::now), 0 for a stage not reached.
    struct Timing {
        qint64 client = 0;   // the client started (from its request)
        qint64 request = 0;  // the daemon began to show
        qint64 keyboard = 0; // the window had the keyboard
        qint64 frame = 0;    // the first frame with the card was handed over
        bool remapped = false;
    };

    // `role` may be null (an ordinary window). `hyprland` may be null too;
    // then the window stays on the screen it is on.
    Surface(QQuickWindow *window, Role *role, Hyprland *hyprland, Mode mode, QObject *parent = nullptr);
    ~Surface() override;

    bool shown() const { return m_shown; }
    bool contentVisible() const { return m_contentVisible; }
    Mode mode() const { return m_mode; }

    // Maps the window hidden, so the first show is as quick as the rest.
    void prepare();
    // `clientClock` is when the client that asked started, if it said.
    void show(qint64 clientClock = 0);
    void hide();

    // Calls `then` once the window has given the keyboard back after a hide,
    // or after `timeoutMs` if the compositor never says so; at once when it
    // doesn't have it.
    void whenKeyboardReleased(std::function<void()> then, int timeoutMs = 500);

    QList<Timing> timings() const { return m_timings; }
    QJsonArray timingsJson() const;
    // The screen Hyprland has focused, or null when that isn't known.
    QScreen *focusedScreen() const;
    // The name of the monitor the window is on.
    QString monitor() const;

    static constexpr int maxTimings = 100;

signals:
    void shownChanged();
    void contentVisibleChanged();
    // The window got or lost the keyboard.
    void keyboardChanged(bool has);
    // While shown, the user clicked outside the window: on another monitor,
    // since it covers its own.
    void clickedElsewhere();

private:
    void map(QScreen *screen);
    void updateContent();
    bool sized() const;
    void recordFrame();

    QPointer<QQuickWindow> m_window;
    Role *m_role;
    Hyprland *m_hyprland;
    Mode m_mode;
    bool m_shown = false;
    bool m_contentVisible = false;
    // Hyprland's focus grab is held (Role::setGrab).
    bool m_grabbed = false;
    QList<Timing> m_timings;
    QTimer m_revealAnyway;
    QTimer m_follow;
    // Written on the GUI thread while it holds the render thread in sync,
    // read on the render thread when the frame goes out.
    std::atomic<bool> m_awaitingFrame{false};
    std::atomic<bool> m_frameCarriesCard{false};
};

// The layer-shell surface through LayerShellQt, set up before the window is
// first shown: the overlay layer over the whole monitor, namespace "omago".
class LayerRole : public Surface::Role {
public:
    explicit LayerRole(QWindow *window);
    void setKeyboard(bool exclusive) override;
    void setScreen(QScreen *screen) override;
    bool fillsScreen() const override { return true; }
    void setGrab(bool active) override { m_grab.setActive(active); }

private:
    QWindow *m_window;
    FocusGrab m_grab;
};
