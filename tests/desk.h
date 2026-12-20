#pragma once

#include <QString>
#include <QTemporaryDir>

#include "catalogs.h"
#include "config.h"
#include "sources.h"
#include "support.h"

// A made-up desktop in a temp directory for the tests that need a whole one:
// three apps, a few files, an emoji list and a clipboard history, with the
// paths and the configuration that point at them.
struct Desk {
    QTemporaryDir directory;
    Support::FakePlatform platform;
    Catalogs::Paths paths;
    Config config = Config::defaults();
    QString home;

    Desk() {
        const QString root = directory.path();
        home = root + "/home";
        app("firefox", "Firefox", "Web Browser");
        app("files", "Files", "File Manager");
        app("editor", "Editor", "Text Editor");
        for (const char *file : {"Documents/notes.md", "Documents/report.pdf", "Documents/Recipes/soup.md", "Downloads/ticket.pdf",
                                 "Projects/tides/README.md"})
            Support::write(home + "/" + file, "made up\n");
        Support::write(root + "/emoji.json", "[{\"e\":\"🐟\",\"k\":\"fish\"},{\"e\":\"🌊\",\"k\":\"water wave\"}]");
        Support::write(root + "/clipboard.json", "[{\"type\":\"text\",\"text\":\"copied earlier\"}]");

        paths.dataDirectories = {root + "/share"};
        paths.emoji = root + "/emoji.json";
        paths.clipboard = root + "/clipboard.json";
        paths.downloads = home + "/Downloads";
        // Omarchy's workspace blocks, written by the tests that need them.
        paths.workspaces = root + "/workspaces";
        paths.rates = root + "/cache/rates.xml";
        config.folders = {{home, 3}};
        config.scriptDirectories = {root + "/scripts"};
        // So paths under the made-up home read as "~/Documents".
        Sources::setHome(home);
    }

    ~Desk() { Sources::setHome(QString()); }

    void app(const QString &id, const QString &name, const QString &generic) {
        Support::write(directory.path() + "/share/applications/" + id + ".desktop",
                       ("[Desktop Entry]\nType=Application\nName=" + name + "\nGenericName=" + generic + "\nExec=" + id + "\n").toUtf8());
    }

    // A script in the scripts folder, with these header lines.
    QString script(const QString &name, const QByteArray &header, bool executable = true) {
        const QString path = directory.path() + "/scripts/" + name;
        Support::write(path, "#!/bin/bash\n" + header + "echo done\n");
        if (executable)
            Support::makeExecutable(path);
        return path;
    }

    QString path(const QString &relative) const { return home + "/" + relative; }
    Item file(const QString &relative) const { return Sources::path(path(relative)); }

    // What `hyprctl clients -j` says when Firefox is open.
    static QByteArray firefoxWindow() {
        return "[{\"address\":\"0xabc\",\"class\":\"firefox\",\"initialClass\":\"firefox\",\"title\":\"Mozilla Firefox\","
               "\"workspace\":{\"name\":\"1\"},\"mapped\":true,\"hidden\":false,\"focusHistoryID\":0}]";
    }
};
