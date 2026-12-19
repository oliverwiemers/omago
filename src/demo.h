#pragma once

#include <QString>

#include "catalogs.h"
#include "config.h"
#include "platform.h"

// A made-up desktop for `bonito --demo`: a handful of apps, files, windows and
// clipboard entries in a temp directory, and a platform that starts nothing.
// It is what the README's screenshot shows, so nobody's own files ever have to.
namespace Demo {

// Writes the made-up desktop under `directory` and says where its parts are.
Catalogs::Paths populate(const QString &directory);
// The defaults, with the folders pointed at the made-up ones.
Config config(const QString &directory);

class Stage : public Platform {
public:
    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override;
    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override;
    void later(int milliseconds, std::function<void()> then) override;
};

} // namespace Demo
