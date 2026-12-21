#pragma once

#include <QObject>
#include <QString>

class Hyprland;

// Hyprland handles its own Super binds before any window sees them, so
// Super+J/K reach Omago only inside a submap of its own (omacast's lesson
// 18): entered on show, reset on hide. The submap comes from the user's
// config; while it defines no binds (Hyprland's sign that it exists),
// Omago never enters it, or every other key binding would go dead.
class Submap : public QObject {
    Q_OBJECT

public:
    explicit Submap(Hyprland *hyprland, const QString &name = QStringLiteral("omago"), QObject *parent = nullptr);
    ~Submap() override;

    // The user's config has binds in the submap.
    bool available() const { return m_available; }
    bool entered() const { return m_entered; }

    void enter();
    void leave();

signals:
    void availableChanged();

private:
    // Asks Hyprland which binds there are, again after every reload.
    void check();

    Hyprland *m_hyprland;
    QString m_name;
    bool m_available = false;
    bool m_entered = false;
};
