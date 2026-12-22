#pragma once

#include <QString>

// Where Omago keeps things. What the user writes lives under config, what
// Omago learns or records under data, and nothing of the second kind ever
// lands in the first.
struct Paths {
    QString config; // ~/.config/omago: config.toml, commands.json, scripts…
    QString data;   // ~/.local/share/omago: db/*.json, clipboard blobs
    QString cache;  // ~/.cache/omago: exchange rates, thumbnails, the file index

    QString configFile() const { return config + "/config.toml"; }
    QString database() const { return data + "/db"; }
    QString scripts() const { return config + "/scripts"; }
    QString snippets() const { return config + "/snippets"; }

    // From the XDG variables, each counted only when it is absolute, as the
    // base directory spec says; ~/.config and the rest otherwise.
    static Paths standard();
    // Everything under one folder: the demo's, a test's.
    static Paths under(const QString &root);
};

// Omago's folders are 0700 and its files 0600, made so before anything is
// written into them, whatever the umask. A mode is only ever tightened: a
// folder the user made stricter stays so.
namespace Private {

// Makes `path` and every missing folder between `root` and it, `root`
// included, private; folders above `root` are made as usual. `path` must be
// `root` or inside it. False, with the reason, when it can't.
bool makeDirectory(const QString &root, const QString &path, QString *error = nullptr);
// Makes an empty private file at `path` if there is none, or tightens the
// one there.
bool makeFile(const QString &path, QString *error = nullptr);
// Takes the group's and others' permissions away; never adds any.
bool tighten(const QString &path, QString *error = nullptr);

} // namespace Private
