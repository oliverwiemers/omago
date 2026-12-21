// Adapted from the Tuna-style Omago's demo.cpp.
#include "demo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace {

struct App {
    const char *id;
    const char *name;
    const char *generic;
    const char *icon;
};

// Omarchy's own apps and a few everyone has, all made-up entries.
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
    {"btop", "btop", "System Monitor", "btop"},
};

} // namespace

QList<Row> Demo::rows() {
    QList<Row> rows{Row::section("applications")};
    for (const App &app : apps) {
        Row row;
        row.id = QStringLiteral("app:") + app.id;
        row.title = app.name;
        row.subtitle = app.generic;
        row.icon = app.icon;
        row.type = "application";
        row.action = "open-application";
        rows << row;
    }
    return rows;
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

void Demo::Stage::run(const QString &, const QStringList &, const QByteArray &, Done done) {
    // Answered on the event loop, as a real program would be.
    QTimer::singleShot(0, [done] { done(0, QByteArray(), QByteArray()); });
}

void Demo::Stage::later(int milliseconds, std::function<void()> then) { QTimer::singleShot(milliseconds, then); }
