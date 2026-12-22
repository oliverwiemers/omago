// Adapted from the Tuna-style Omago's demo.cpp.
#include "demo.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

#include "calculator.h"
#include "omarchymenu.h"
#include "stores.h"

namespace {

// Made-up euro rates in the ECB's format, dated today, so conversions work
// in the demo without the network.
QByteArray rates() {
    QByteArray xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gesmes:Envelope "
                     "xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
                     "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\">\n<Cube><Cube time=\"";
    xml += QDate::currentDate().toString(Qt::ISODate).toLatin1() + "\">\n";
    const struct {
        const char *code;
        const char *rate;
    } table[] = {{"USD", "1.0825"}, {"JPY", "162.40"}, {"GBP", "0.8412"}, {"DKK", "7.4610"}, {"SEK", "11.215"},
                 {"NOK", "11.640"}, {"CHF", "0.9405"}, {"PLN", "4.3125"}, {"CAD", "1.4730"}, {"AUD", "1.6420"}};
    for (const auto &row : table)
        xml += QByteArray("<Cube currency=\"") + row.code + "\" rate=\"" + row.rate + "\"/>\n";
    return xml + "</Cube></Cube>\n</gesmes:Envelope>\n";
}

struct App {
    const char *id;
    const char *name;
    const char *generic;
    const char *genericDe;
    const char *genericDa;
    const char *icon;
    const char *exec;
    const char *extra;
};

// Omarchy's own apps and a few everyone has, all made-up entries.
const App apps[] = {
    {"chromium", "Chromium", "Web Browser", "Webbrowser", "Webbrowser", "chromium", "chromium %U",
     "StartupWMClass=chromium\nActions=new-window;new-private-window;\n\n"
     "[Desktop Action new-window]\nName=New Window\nName[de]=Neues Fenster\nName[da]=Nyt vindue\nExec=chromium\n\n"
     "[Desktop Action new-private-window]\nName=New Incognito Window\nName[de]=Neues Inkognito-Fenster\n"
     "Name[da]=Nyt inkognitovindue\nExec=chromium --incognito\n"},
    {"folio", "Folio", "File Manager", "Dateimanager", "Filhåndtering", "folio", "folio %U", ""},
    {"foot", "Foot", "Terminal", "Terminal", "Terminal", "foot", "foot", ""},
    {"omawrite", "Omawrite", "Writing", "Schreiben", "Skrivning", "omawrite", "omawrite %F", ""},
    {"omacalc", "Omacalc", "Calculator", "Rechner", "Lommeregner", "omacalc", "omacalc", ""},
    {"omacut", "Omacut", "Video Trimmer", "Videoschnitt", "Videoklipper", "omacut", "omacut %F", ""},
    {"omasnap", "Omasnap", "Screenshots", "Bildschirmfotos", "Skærmbilleder", "omasnap", "omasnap", ""},
    {"hype", "Hype", "Presentations", "Präsentationen", "Præsentationer", "hype", "hype open %F", ""},
    {"signed", "Signed", "PDF Signing", "PDF signieren", "PDF-signering", "signed", "signed %F", ""},
    {"monologue", "Monologue", "Webcam Recorder", "Webcam-Rekorder", "Webcam-optager", "monologue", "monologue", ""},
    {"mpv", "mpv", "Media Player", "Medienwiedergabe", "Medieafspiller", "mpv", "mpv --player-operation-mode=pseudo-gui -- %U", ""},
    {"btop", "btop", "System Monitor", "Systemmonitor", "Systemovervågning", "btop", "btop", "Terminal=true\n"},
};

// A small Omarchy menu with the ids of the real one, so Omarchy's own
// catalogs translate it where they are installed. Guards are either `true`
// or `false`, which the demo's stage answers without running anything.
const char *menu = R"jsonc({
  "appearance": {"icon":"󰏘","label":"Appearance","aliases":["style"]},
  "trigger": {"icon":"󱓞","label":"Trigger"},
  "setup": {"icon":"","label":"Setup","aliases":["settings"]},
  "install": {"icon":"󰉉","label":"Install"},
  "update": {"icon":"","label":"Update","aliases":["restart","refresh"]},
  "system": {"icon":"","label":"System","aliases":["power-menu"]},
  "system.lock": {"icon":"","label":"Lock","action":"omarchy-system-lock"},
  "system.suspend": {"icon":"󰒲","label":"Suspend","when":"true","action":"systemctl suspend"},
  "system.logout": {"icon":"󰍃","label":"Logout","action":"omarchy-system logout"},
  "system.reboot": {"icon":"󰜉","label":"Reboot","action":"omarchy-system reboot"},
  "system.shutdown": {"icon":"󰐥","label":"Shutdown","action":"omarchy-system shutdown"},
  "appearance.theme": {"icon":"󰸌","label":"Theme","aliases":["theme","themes"],"action":"omarchy-shell shell summon omarchy.image-picker '{}'"},
  "appearance.background": {"icon":"","label":"Background","aliases":["background","wallpaper"],"action":"omarchy-shell shell summon omarchy.image-picker '{}'"},
  "appearance.font": {"icon":"","label":"Font","provider":"fonts"},
  "trigger.toggle": {"icon":"󰔎","label":"Toggle","aliases":["toggle","toggles"]},
  "trigger.toggle.nightlight": {"icon":"󰔎","label":"Nightlight","checked":"true","action":"omarchy-toggle-nightlight"},
  "trigger.toggle.idle": {"icon":"󱫖","label":"Idle Lock","checked":"false","action":"omarchy-toggle-idle"},
  "trigger.toggle.top-bar": {"icon":"󰍜","label":"Top Bar","checked":"true","action":"omarchy-toggle-top-bar"},
  "setup.wifi": {"icon":"󰖩","label":"Wi-Fi","action":"omarchy-launch-wifi"},
  "setup.bluetooth": {"icon":"󰂯","label":"Bluetooth","action":"omarchy-launch-bluetooth"},
  "install.package": {"icon":"󰣇","label":"Package","action":"omarchy-pkg-install"},
  "update.omarchy": {"icon":"","iconFont":"omarchy","label":"Omarchy","action":"omarchy-update"}
}
)jsonc";

bool write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}

} // namespace

Demo::Files Demo::populate(const QString &root, const Paths &paths) {
    Files files;
    files.applications = {root + "/applications"};
    files.hides = root + "/omarchy/launcher.hides";
    files.menu = {root + "/omarchy/omarchy-menu.jsonc", root + "/omarchy/extensions/omarchy-menu.jsonc",
                  qEnvironmentVariable("OMARCHY_PATH", "/usr/share/omarchy") + "/default/i18n", QString()};

    for (const App &app : apps) {
        const QString entry = QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nGenericName=%2\n"
                                             "GenericName[de]=%3\nGenericName[da]=%4\nIcon=%5\nExec=%6\n%7")
                                  .arg(QString::fromUtf8(app.name), QString::fromUtf8(app.generic),
                                       QString::fromUtf8(app.genericDe), QString::fromUtf8(app.genericDa),
                                       QString::fromUtf8(app.icon), QString::fromUtf8(app.exec),
                                       QString::fromUtf8(app.extra));
        write(files.applications.constFirst() + "/" + app.id + ".desktop", entry.toUtf8());
    }
    write(files.hides, QByteArray());
    write(files.menu.defaults, QByteArray(menu));

    // What a few weeks of use would have taught it: two favourites, an
    // alias, and the commands opened most.
    CommandStore commands(paths.config);
    commands.update("omarchy:system.lock", [](RootSearch::Settings &s) { s.favoriteOrder = 0; });
    commands.update("app:omawrite", [](RootSearch::Settings &s) { s.favoriteOrder = 1; });
    commands.update("omarchy:appearance.theme", [](RootSearch::Settings &s) { s.alias = "th"; });
    commands.flush();
    FrecencyStore frecency(paths.data);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const struct {
        const char *id;
        const char *query;
        int times;
    } visits[] = {
        {"app:chromium", "ch", 9}, {"app:foot", "te", 6}, {"app:folio", "fo", 4},
        {"omarchy:appearance.theme", "theme", 3}, {"app:omacalc", "calc", 2},
    };
    for (const auto &visit : visits)
        for (int i = 0; i < visit.times; ++i)
            frecency.recordVisit(visit.id, visit.query, now - qint64(i + 1) * 3 * 3600 * 1000);
    frecency.flush();

    // Rates fetched a moment ago, and a few calculations copied before.
    if (Private::makeDirectory(paths.cache, paths.cache) && Private::makeFile(paths.cache + "/rates.xml")) {
        QSaveFile file(paths.cache + "/rates.xml");
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly) && file.write(rates()) >= 0)
            file.commit();
    }
    Calculator::Env env;
    env.nowMs = now;
    env.rates = Calculator::readEcbRates(rates());
    CalculatorStore calculator(paths.data);
    const struct {
        const char *query;
        qint64 ago; // minutes
    } calculations[] = {
        {"2560 / 1440 * 1080", 9 * 24 * 60}, {"72 f to c", 3 * 24 * 60}, {"€249 in dkk", 26 * 60},
        {"5 ft 11 in to cm", 4 * 60},        {"#7aa2f7", 95},           {"45 min * 3", 12},
    };
    for (const auto &c : calculations)
        if (const auto r = Calculator::evaluate(QString::fromUtf8(c.query), env))
            calculator.save({{}, r->input, r->result, r->copy, r->kind, 0}, now - c.ago * 60 * 1000);
    calculator.flush();
    return files;
}

std::unique_ptr<FakeHyprland> Demo::hyprland(const QString &directory) {
    auto hyprland = std::make_unique<FakeHyprland>(directory);
    hyprland->answers["monitors"] = QJsonDocument(QJsonArray{
        QJsonObject{{"id", 0}, {"name", "DP-1"}, {"width", 2560}, {"height", 1440}, {"x", 0}, {"y", 0},
                    {"scale", 1.25}, {"transform", 0}, {"focused", true}},
        QJsonObject{{"id", 1}, {"name", "HDMI-A-1"}, {"width", 1920}, {"height", 1080}, {"x", 2048}, {"y", 0},
                    {"scale", 1.0}, {"transform", 0}, {"focused", false}},
    }).toJson(QJsonDocument::Compact);
    const QJsonArray clients{
        QJsonObject{{"address", "0xdeadbeef01"}, {"class", "chromium"}, {"title", "Tide tables — Chromium"},
                    {"workspace", QJsonObject{{"id", 1}, {"name", "1"}}}, {"monitor", 0}, {"mapped", true},
                    {"hidden", false}, {"focusHistoryID", 0}},
        QJsonObject{{"address", "0xdeadbeef02"}, {"class", "omawrite"}, {"title", "Trip to Lisbon"},
                    {"workspace", QJsonObject{{"id", 2}, {"name", "2"}}}, {"monitor", 0}, {"mapped", true},
                    {"hidden", false}, {"focusHistoryID", 1}},
        QJsonObject{{"address", "0xdeadbeef03"}, {"class", "foot"}, {"title", "~/Projects/tide-tables"},
                    {"workspace", QJsonObject{{"id", 3}, {"name", "3"}}}, {"monitor", 1}, {"mapped", true},
                    {"hidden", false}, {"focusHistoryID", 2}},
    };
    hyprland->answers["clients"] = QJsonDocument(clients).toJson(QJsonDocument::Compact);
    hyprland->answers["activewindow"] = QJsonDocument(clients.first().toObject()).toJson(QJsonDocument::Compact);
    return hyprland;
}

bool Demo::Stage::start(const QString &, const QStringList &, const QString &) { return true; }

QByteArray Demo::output(const QString &program, const QStringList &arguments) {
    if (program == "curl")
        return rates();
    QByteArray output;
    const QString script = program == "bash" ? arguments.value(1) : QString();
    // The menu's guards, each `true` or `false`, answered as the shell would.
    static const QRegularExpression guard("if \\{ (true|false)\\n\\} >/dev/null 2>&1; then echo '([^']+):1'");
    for (auto it = guard.globalMatch(script); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        output += (m.captured(2) + (m.captured(1) == "true" ? ":1\n" : ":0\n")).toUtf8();
    }
    // Made-up fonts for the font menu.
    if (const OmarchyMenu::Provider *fonts = OmarchyMenu::provider("fonts"); fonts && script == fonts->script) {
        for (const char *font : {"Cascadia Mono", "Fira Code", "JetBrainsMono Nerd Font", "Iosevka"})
            output += QByteArray(font) + '\t' + font + "\tJetBrainsMono Nerd Font\n";
    }
    return output;
}

void Demo::Stage::run(const QString &program, const QStringList &arguments, const QByteArray &, Done done) {
    // Answered on the event loop, as a real program would be.
    QTimer::singleShot(0, [done, output = output(program, arguments)] { done(0, output, QByteArray()); });
}

void Demo::Stage::later(int milliseconds, std::function<void()> then) { QTimer::singleShot(milliseconds, then); }
