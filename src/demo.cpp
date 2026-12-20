#include "demo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "sources.h"

namespace {

void write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(contents);
}

struct App {
    const char *id;
    const char *name;
    const char *generic;
    const char *icon;
};

const App apps[] = {
    {"chromium", "Chromium", "Web Browser", "chromium"},
    {"folio", "Folio", "File Manager", "folio"},
    {"foot", "Foot", "Terminal", "foot"},
    {"omawrite", "Omawrite", "Writing", "omawrite"},
    {"omacalc", "Omacalc", "Calculator", "omacalc"},
    {"omacut", "Omacut", "Video Trimmer", "omacut"},
    {"omasnap", "Omasnap", "Screenshots", "omasnap"},
    {"hype", "Hype", "Presentations", "hype"},
    {"signed", "Signed", "PDF Signing", "signed"},
    {"monologue", "Monologue", "Webcam Recorder", "monologue"},
    {"mpv", "mpv", "Media Player", "mpv"},
    {"libreoffice-writer", "LibreOffice Writer", "Word Processor", "libreoffice-writer"},
    {"libreoffice-calc", "LibreOffice Calc", "Spreadsheet", "libreoffice-calc"},
    {"btop", "btop", "System Monitor", "btop"},
};

const char *files[] = {
    "Documents/Trip to Lisbon.md",       "Documents/Budget 2027.ods",      "Documents/Reading List.txt",
    "Documents/Garden Plan.pdf",         "Documents/Recipes/Focaccia.md",  "Documents/Recipes/Miso Soup.md",
    "Documents/Recipes/Plum Cake.md",    "Downloads/boarding-pass.pdf",    "Downloads/dunes-wallpaper.jpg",
    "Downloads/tide-tables-2027.csv",    "Pictures/Harbour at Dawn.jpg",   "Pictures/Lighthouse.jpg",
    "Projects/tide-tables/README.md",    "Projects/tide-tables/tides.py",  "Projects/sourdough-log/notes.md",
    "Music/Low Tide.flac",               "Videos/Kite Festival.mp4",
};

} // namespace

Catalogs::Paths Demo::populate(const QString &directory) {
    for (const App &app : apps) {
        write(directory + "/share/applications/" + app.id + ".desktop",
              QByteArray("[Desktop Entry]\nType=Application\nName=") + app.name + "\nGenericName=" + app.generic + "\nIcon="
                  + app.icon + "\nExec=" + app.id + "\n");
    }
    for (const char *file : files)
        write(directory + "/home/" + file, "made up\n");

    QJsonArray clipboard;
    for (const char *text : {"Gate B14, boarding 09:40", "https://example.com/tide-tables", "flour 500 g · water 400 g · salt 10 g",
                             "git log --oneline --graph"})
        clipboard << QJsonObject{{"type", "text"}, {"text", text}};
    write(directory + "/clipboard.json", QJsonDocument(clipboard).toJson());

    // Omarchy's menu and emoji are the same for everyone, so the real ones do.
    Catalogs::Paths paths = Catalogs::Paths::system();
    paths.dataDirectories = {directory + "/share"};
    paths.hides.clear();
    paths.userMenu.clear();
    paths.clipboard = directory + "/clipboard.json";
    paths.downloads = directory + "/home/Downloads";
    // Omarchy's own themes, with one of them made the demo's.
    paths.themes = {qEnvironmentVariable("OMARCHY_PATH", "/usr/share/omarchy") + "/themes"};
    paths.themeName = directory + "/theme.name";
    // Nothing of the demo's is kept with the user's own.
    paths.rates = directory + "/rates.xml";
    paths.workspaces = directory + "/workspaces";
    write(directory + "/theme.name", "tokyo-night\n");
    // Its files read as "~/Documents", as anyone's would.
    Sources::setHome(directory + "/home");
    return paths;
}

Config Demo::config(const QString &directory) {
    Config config = Config::defaults();
    // The folders in the home rather than the home itself, which would be
    // listed too, as a folder in whatever temp directory holds it.
    config.folders.clear();
    for (const char *folder : {"Documents", "Downloads", "Pictures", "Projects", "Music", "Videos"})
        config.folders << Config::Folder{directory + "/home/" + folder, 2};
    config.scriptDirectories.clear();
    return config;
}

bool Demo::Stage::start(const QString &, const QStringList &, const QString &) { return true; }

void Demo::Stage::run(const QString &program, const QStringList &arguments, const QByteArray &, Done done) {
    if (program == "hyprctl" && arguments.value(0) == "clients") {
        done(0, R"([{"address":"0x1","class":"chromium","initialClass":"chromium","title":"Tide tables — Chromium","workspace":{"name":"1"},"mapped":true,"hidden":false,"focusHistoryID":0},
                    {"address":"0x2","class":"omawrite","initialClass":"omawrite","title":"Trip to Lisbon","workspace":{"name":"2"},"mapped":true,"hidden":false,"focusHistoryID":1}])",
             QByteArray());
        return;
    }
    // Rates as the bank writes them, so a conversion works without asking it.
    if (program == "curl") {
        done(0,
             "<gesmes:Envelope xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
             "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\"><Cube><Cube time=\"2026-12-18\"><Cube currency=\"USD\" rate=\"1.0412\"/>"
             "<Cube currency=\"DKK\" rate=\"7.4609\"/><Cube currency=\"GBP\" rate=\"0.8291\"/>"
             "<Cube currency=\"SEK\" rate=\"11.452\"/><Cube currency=\"JPY\" rate=\"161.2\"/></Cube></Cube></gesmes:Envelope>",
             QByteArray());
        return;
    }
    if (program == "omarchy" && arguments == QStringList{"theme", "list", "--folders"}) {
        done(0, "catppuccin\ncatppuccin-latte\neverforest\ngruvbox\nkanagawa\nnord\nrose-pine\ntokyo-night\n", QByteArray());
        return;
    }
    // Nothing else is asked of the machine: no menu conditions, no clipboard.
    done(-1, QByteArray(), QByteArray());
}

void Demo::Stage::later(int, std::function<void()>) {}
