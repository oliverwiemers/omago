#pragma once

#include <QList>
#include <QString>
#include <memory>

#include "fakehyprland.h"
#include "launcher.h"
#include "platform.h"

// A made-up desktop for `omago --demo`: apps, windows and monitors that
// belong to nobody, a Hyprland of its own and a platform that starts
// nothing. Looks and screenshots use it, so nobody's own apps, windows or
// files are ever shown, and nothing it does reaches the real desktop.
namespace Demo {

// The rows the demo's window lists.
QList<Row> rows();

// The made-up Hyprland: two monitors, a few windows, listening in `directory`.
std::unique_ptr<FakeHyprland> hyprland(const QString &directory);

// Starts nothing and runs nothing.
class Stage : public Platform {
public:
    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override;
    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override;
    void later(int milliseconds, std::function<void()> then) override;
};

} // namespace Demo
