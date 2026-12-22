#pragma once

#include <QObject>
#include <memory>

class QWindow;

// Hyprland's focus grab (hyprland_focus_grab_v1), the one Omarchy's popups
// use: while it is held, input goes to the window alone, and a click
// anywhere else ends it and says so. The launcher covers only the monitor it
// is on, so a click on another one would otherwise never reach it, and the
// keyboard would stay with it while the user types into what they clicked.
//
// Inert where the compositor doesn't offer the protocol (another compositor,
// offscreen): nothing is grabbed and `cleared` never comes.
class FocusGrab : public QObject {
    Q_OBJECT

public:
    explicit FocusGrab(QWindow *window, QObject *parent = nullptr);
    ~FocusGrab() override;

    // Whether the compositor offers the protocol.
    bool available() const;
    // Starts a grab on the window's surface, or ends the one held. Call it
    // once the window is shown, since a surface made again (a move to another
    // monitor) is not the one grabbed.
    void setActive(bool active);
    bool active() const;

signals:
    // The compositor ended the grab: a click outside the window, or another
    // grab taking over.
    void cleared();

private:
    struct Private;
    std::unique_ptr<Private> d;
};
