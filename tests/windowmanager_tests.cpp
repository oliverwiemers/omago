#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "fakehyprland.h"
#include "hyprland.h"
#include "rootsearch.h"
#include "support.h"
#include "themes.h"
#include "windowmanager.h"

namespace {

QByteArray json(const QJsonValue &value) {
    return value.isArray() ? QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
                           : QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
}

// omacast's first test monitor: 2560×1440 with a 40 px bar on top.
const QJsonArray monitors{QJsonObject{{"id", 0}, {"name", "DP-1"}, {"x", 0}, {"y", 0}, {"width", 2560}, {"height", 1440},
                                      {"scale", 1}, {"transform", 0}, {"reserved", QJsonArray{0, 40, 0, 0}},
                                      {"focused", true}, {"activeWorkspace", QJsonObject{{"id", 11}}}}};

QJsonObject tiled(const QString &address = "0xabc", int focus = 0) {
    return QJsonObject{{"address", address}, {"at", QJsonArray{100, 140}}, {"size", QJsonArray{800, 600}},
                       {"floating", false},  {"fullscreen", 0},          {"monitor", 0},
                       {"mapped", true},     {"class", "foot"},          {"title", "Made up"},
                       {"workspace", QJsonObject{{"id", 11}, {"name", "11"}}}, {"focusHistoryID", focus}};
}

// A Hyprland with one monitor and a window in front, and the manager on it.
struct Desk {
    QTemporaryDir dir;
    std::unique_ptr<FakeHyprland> fake;
    std::unique_ptr<Hyprland> hyprland;
    std::unique_ptr<WindowManager> windows;

    Desk() {
        QDir().mkpath(dir.path() + "/hypr");
        fake = std::make_unique<FakeHyprland>(dir.path() + "/hypr");
        fake->answers["monitors"] = json(monitors);
        fake->answers["activewindow"] = json(tiled());
        fake->answers["clients"] = json(QJsonArray{tiled("0xabc", 1), tiled("0xdef", 0)});
        fake->answers["getoption general:border_size"] = R"({"option": "general:border_size", "int": 2, "set": true})";
        // hyprbars isn't loaded.
        fake->answers["getoption plugin:hyprbars:enabled"] = "no such option";
        hyprland = std::make_unique<Hyprland>(dir.path() + "/hypr");
        windows = std::make_unique<WindowManager>(hyprland.get(), dir.path() + "/workspaces");
    }

    QStringList dispatches() const {
        QStringList out;
        for (const QString &request : fake->received)
            if (request.startsWith("/dispatch "))
                out << request.mid(QStringLiteral("/dispatch ").size());
        return out;
    }

    // Runs a command and waits for its end; the error, or empty.
    QString run(const QString &name, const QString &address = QString()) {
        // An event loop of its own rather than qWaitFor, which sleeps
        // between turns and makes each dispatch take ten milliseconds.
        bool finished = false;
        QString error;
        QEventLoop loop;
        windows->run(name, address, [&](const QString &e) {
            finished = true;
            error = e;
            loop.quit();
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        if (!finished)
            loop.exec();
        return finished ? error : QStringLiteral("timed out");
    }
};

} // namespace

class WindowManagerTests : public QObject {
    Q_OBJECT

private slots:
    void aCommandSendsItsDispatchesInOrderWithTheBorderCounted() {
        Desk desk;
        QCOMPARE(desk.run("maximize"), QString());
        // Tiled: floated, then sized and moved twice; the 2 px border stays
        // inside the work area.
        QCOMPARE(desk.dispatches(), QStringList({
                                        "hl.dsp.window.float({ action = \"on\", window = \"address:0xabc\" })",
                                        "hl.dsp.window.resize({ x = 2556, y = 1396, window = \"address:0xabc\" })",
                                        "hl.dsp.window.move({ x = 2, y = 42, window = \"address:0xabc\" })",
                                        "hl.dsp.window.resize({ x = 2556, y = 1396, window = \"address:0xabc\" })",
                                        "hl.dsp.window.move({ x = 2, y = 42, window = \"address:0xabc\" })",
                                    }));
        // It asked for the window, the monitors and the options, nothing else.
        QVERIFY(desk.fake->received.contains("j/activewindow"));
        QVERIFY(desk.fake->received.contains("j/getoption plugin:hyprbars:workspace_tag"));
        QVERIFY(desk.windows->memory("0xabc"));
    }

    void anOlderHyprlandGetsTheClassicForm() {
        Desk desk;
        desk.fake->refused << "hl.dsp.";
        QCOMPARE(desk.run("toggleFullscreen"), QString());
        QCOMPARE(desk.dispatches(),
                 QStringList({"hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"set\", window = \"address:0xabc\" })",
                              "fullscreenstate 2 2"}));
    }

    void aRefusedDispatchStopsTheRestAndSaysWhich() {
        Desk desk;
        desk.fake->refused << "float" << "setfloating";
        QSignalSpy failed(desk.windows.get(), &WindowManager::failed);
        QCOMPARE(desk.run("leftHalf"), QString("Hyprland refused setfloating"));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(desk.dispatches().size(), 2);
    }

    void withoutAWindowNothingIsSentAndTheReasonGoesOut() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{}";
        QSignalSpy failed(desk.windows.get(), &WindowManager::failed);
        QCOMPARE(desk.run("leftHalf"), QString("No focused window"));
        QCOMPARE(failed.value(0).value(0).toString(), QString("No focused window"));
        QCOMPARE(desk.run("restore"), QString("No focused window"));
        desk.fake->answers["activewindow"] = json(tiled());
        QCOMPARE(desk.run("restore"), QString("Nothing to restore"));
        QCOMPARE(desk.run("sideways"), QString("Unknown window command sideways"));
        QVERIFY(desk.dispatches().isEmpty());
        // Without Hyprland at all.
        WindowManager nowhere(nullptr, QString());
        QString error;
        nowhere.run("leftHalf", QString(), [&](const QString &e) { error = e; });
        QCOMPARE(error, QString("Hyprland can't be reached"));
    }

    void restoreUsesWhatTheLastCommandRemembered() {
        Desk desk;
        QCOMPARE(desk.run("leftHalf"), QString());
        desk.fake->received.clear();
        // Placed where leftHalf put it, as Hyprland would now report.
        QJsonObject placed = tiled();
        placed["floating"] = true;
        placed["at"] = QJsonArray{2, 42};
        placed["size"] = QJsonArray{1276, 1396};
        desk.fake->answers["activewindow"] = json(placed);
        QCOMPARE(desk.run("restore"), QString());
        QCOMPARE(desk.dispatches(), QStringList({"hl.dsp.window.float({ action = \"off\", window = \"address:0xabc\" })"}));
        QVERIFY(!desk.windows->memory("0xabc"));
    }

    void theMemoryKeepsTheLatestTwoHundredWindows() {
        Desk desk;
        for (int i = 0; i < WindowManager::MemoryLimit + 5; ++i) {
            QJsonObject window = tiled(QStringLiteral("0x%1").arg(i + 1, 0, 16));
            desk.fake->answers["activewindow"] = json(window);
            QCOMPARE(desk.run("center"), QString());
        }
        QCOMPARE(desk.windows->remembered(), WindowManager::MemoryLimit);
        QVERIFY(!desk.windows->memory("0x1"));
        QVERIFY(desk.windows->memory(QStringLiteral("0x%1").arg(WindowManager::MemoryLimit + 5, 0, 16)));
    }

    void aWindowByAddressIsFoundAmongTheClients() {
        Desk desk;
        QCOMPARE(desk.run("alwaysOnTop", "0xdef"), QString());
        QCOMPARE(desk.dispatches().value(0), QString("hl.dsp.window.float({ action = \"on\", window = \"address:0xdef\" })"));
        QCOMPARE(desk.run("alwaysOnTop", "0x999"), QString("The window has closed"));
    }

    void aWorkspaceIsOmarchysForTheMonitor() {
        Desk desk;
        Support::write(desk.dir.path() + "/workspaces", "1\tDP-1\tMade-up Display\n");
        QCOMPARE(desk.run("workspace4"), QString());
        QCOMPARE(desk.dispatches(), QStringList({"hl.dsp.window.move({ workspace = \"14\", window = \"address:0xabc\" })"}));
    }

    void closingAWindowGoesByItsAddress() {
        Desk desk;
        QString error = "unset";
        desk.windows->close("0xdef", [&](const QString &e) { error = e; });
        QTRY_COMPARE(error, QString());
        QCOMPARE(desk.dispatches(), QStringList({"hl.dsp.window.close({ window = \"address:0xdef\" })"}));
        desk.windows->close("0xdef\" })", [&](const QString &e) { error = e; });
        QCOMPARE(error, QString("No focused window"));
    }

    void theClientsComeMostRecentFirstAndFollowEventsOnlyWhileWatched() {
        Desk desk;
        QSignalSpy changed(desk.windows.get(), &WindowManager::clientsChanged);
        desk.windows->refreshClients();
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(desk.windows->clients().size(), 2);
        QCOMPARE(desk.windows->clients().at(0).toObject().value("address").toString(), QString("0xdef"));

        QTRY_VERIFY(desk.fake->listeners() > 0);
        desk.fake->answers["clients"] = json(QJsonArray{tiled("0xabc", 0)});
        desk.fake->emitEvent("closewindow", "def");
        QTest::qWait(150);
        QCOMPARE(changed.size(), 1);
        desk.windows->setWatching(true);
        desk.fake->emitEvent("closewindow", "def");
        QTRY_COMPARE(changed.size(), 2);
        QCOMPARE(desk.windows->clients().size(), 1);
    }

    void themeRowsAreParsedAsOmacastParsesThem() {
        const QByteArray rows = "/c/previews/tokyo-night.png\t/c/thumbs/a.jpg\n"
                                "/c/previews/catppuccin-latte.png\t/c/thumbs/b.jpg\n"
                                "/c/previews/last-horizon.mp4\t/c/thumbs/c.jpg\n"
                                "\n"
                                "/c/previews/tokyo-night.jpg\t/c/thumbs/d.jpg";
        const QList<Themes::Theme> themes = Themes::parseRows(rows);
        QStringList names;
        for (const Themes::Theme &theme : themes)
            names << theme.name;
        QCOMPARE(names, QStringList({"Catppuccin Latte", "Last Horizon", "Tokyo Night"}));
        QCOMPARE(themes[1].image, QString("/c/thumbs/c.jpg"));
        QCOMPARE(themes[2].image, QString("/c/previews/tokyo-night.png"));
        QCOMPARE(Themes::displayName("rose-pine"), QString("Rose Pine"));

        QList<RootSearch::Candidate> list = RootSearch::themeSections(themes, "tokyo-night", QString()).value(0).rows;
        QStringList checked;
        for (const RootSearch::Candidate &c : list)
            if (c.checked)
                checked << c.id;
        QCOMPARE(checked, QStringList({"theme:tokyo-night"}));
        QCOMPARE(RootSearch::themeSections(themes, QString(), "latte").value(0).rows.value(0).title, QString("Catppuccin Latte"));
        QVERIFY(RootSearch::themeSections(themes, QString(), "zzz").isEmpty());
        QCOMPARE(RootSearch::actionsFor(RootSearch::themeCandidate(themes[2], "tokyo-night")).value(0).title, QString("Reapply Theme"));
        QCOMPARE(RootSearch::actionsFor(RootSearch::themeCandidate(themes[0], "tokyo-night")).value(0).title, QString("Apply Theme"));
    }

    void theThemeSourceListsFollowsAndApplies() {
        QTemporaryDir dir;
        Support::FakePlatform platform;
        platform.answers["omarchy-theme-switcher"] = {0, "/p/nord.png\t/p/nord.png\n/p/gruvbox.png\t/p/gruvbox.png\n", {}};
        const QString current = dir.path() + "/current/theme.name";
        Support::write(current, "nord\n");
        ThemeSource themes(&platform, current);
        QCOMPARE(themes.current(), QString("nord"));
        QVERIFY(!themes.loaded());
        themes.refresh();
        QCOMPARE(platform.ran.value(0).arguments, QStringList({"--print-rows"}));
        QCOMPARE(themes.themes().size(), 2);

        // A switch elsewhere (Omarchy's menu) shows here.
        QSignalSpy changed(&themes, &ThemeSource::changed);
        Support::write(current, "gruvbox\n");
        QTRY_COMPARE(themes.current(), QString("gruvbox"));

        QVERIFY(themes.apply("nord"));
        QCOMPARE(platform.started.value(0).program, QString("omarchy-theme-set"));
        QCOMPARE(platform.started.value(0).arguments, QStringList({"nord"}));
        // Only a theme from the list.
        QVERIFY(!themes.apply("../../etc"));

        // Omarchy's picker missing is said.
        platform.missing << "omarchy-theme-switcher";
        QSignalSpy failed(&themes, &ThemeSource::failed);
        themes.refresh();
        QCOMPARE(failed.size(), 1);
        QCOMPARE(themes.themes().size(), 2);
    }
};

QTEST_GUILESS_MAIN(WindowManagerTests)
#include "windowmanager_tests.moc"
