#pragma once

#include <QObject>
#include <QString>

class Hyprland;
class QEvent;

// Hyprland handles its own Super binds before any window sees them, so
// Super+J/K reach Omago only inside a submap of its own (omacast's lesson
// 18). Inside it every other binding is dead too, the Print key and the
// volume keys included, so Omago enters it only while it is shown and Super
// is held, and resets it when Super comes up, the window loses the keyboard
// or hides. The submap comes from the user's config; while it defines no
// binds (Hyprland's sign that it exists), Omago never enters it.
class Submap : public QObject {
    Q_OBJECT

public:
    explicit Submap(Hyprland *hyprland, const QString &name = QStringLiteral("omago"), QObject *parent = nullptr);
    ~Submap() override;

    // The user's config has binds in the submap.
    bool available() const { return m_available; }
    bool entered() const { return m_entered; }

    // Follows Super going down and up in `window` (the launcher's).
    void watch(QObject *window);
    // The launcher shows or hides: hidden, the submap is left.
    void setShown(bool shown);

    void enter();
    void leave();

    // Super, or Meta where the keyboard map calls it that.
    static bool isSuper(int key);

signals:
    void availableChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // Asks Hyprland which binds there are, again after every reload.
    void check();

    Hyprland *m_hyprland;
    QString m_name;
    bool m_available = false;
    bool m_entered = false;
    bool m_shown = false;
};
