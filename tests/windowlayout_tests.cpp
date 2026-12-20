#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "windowlayout.h"

using WindowLayout::Rect;

Q_DECLARE_METATYPE(WindowLayout::Rect)

namespace WindowLayout {
// How QCOMPARE writes a rectangle that isn't the one expected.
char *toString(const Rect &rect) { return qstrdup(QString("%1,%2 %3x%4").arg(rect.x).arg(rect.y).arg(rect.w).arg(rect.h).toUtf8()); }
} // namespace WindowLayout

// The window layout arithmetic, with the cases oma-cast's Window Management
// checks (tests/window-management.test.js), on two monitors: a 2560×1440 one
// with a 40 px bar on top, and a 4K one at scale 2 to its right, turned on
// its side.
class WindowLayoutTests : public QObject {
    Q_OBJECT

private:
    static QJsonArray monitors() {
        return QJsonDocument::fromJson(R"([
            {"id": 0, "x": 0, "y": 0, "width": 2560, "height": 1440, "scale": 1, "transform": 0, "reserved": [0, 40, 0, 0], "focused": true},
            {"id": 1, "x": 2560, "y": 0, "width": 3840, "height": 2160, "scale": 2, "transform": 1, "reserved": [0, 0, 0, 30], "focused": false}
        ])")
            .array();
    }

    // A tiled window on the first monitor, with some of it changed.
    static QJsonObject tiled(const QJsonObject &changes = {}) {
        QJsonObject window{{"address", "0xabc"}, {"at", QJsonArray{100, 140}}, {"size", QJsonArray{800, 600}},
                           {"floating", false},  {"fullscreen", 0},          {"monitor", 0}};
        for (auto it = changes.begin(); it != changes.end(); ++it)
            window[it.key()] = it.value();
        return window;
    }

    static WindowLayout::Plan plan(const QString &name, const QJsonObject &window = tiled(),
                                   const std::optional<WindowLayout::Memory> &memory = std::nullopt,
                                   const WindowLayout::Options &options = {}) {
        return WindowLayout::plan(name, window, monitors(), memory, options);
    }

    static Rect rect(const QString &name, const QJsonObject &window = tiled()) {
        const WindowLayout::Plan placed = plan(name, window);
        if (!placed.error.isEmpty())
            qWarning("%s: %s", qPrintable(name), qPrintable(placed.error));
        return placed.rect;
    }

    // The same command or another on the window where the last plan put it.
    static WindowLayout::Plan follow(const QString &name, const WindowLayout::Plan &previous) {
        const Rect r = previous.rect;
        return plan(name, tiled({{"floating", true}, {"at", QJsonArray{r.x, r.y}}, {"size", QJsonArray{r.w, r.h}}}), previous.memory);
    }

    static QStringList lua(const WindowLayout::Plan &placed) {
        QStringList all;
        for (const auto &dispatch : placed.dispatches)
            all << dispatch.lua;
        return all;
    }

    static QStringList classic(const WindowLayout::Plan &placed) {
        QStringList all;
        for (const auto &dispatch : placed.dispatches)
            all << dispatch.classic + " " + dispatch.argument;
        return all;
    }

private slots:
    void everyCommandPlacesAWindow_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<Rect>("expected");
        // On the work area of 2560×1400 at y 40.
        QTest::newRow("maximize") << "maximize" << Rect{0, 40, 2560, 1400};
        QTest::newRow("maximizeAlmost") << "maximizeAlmost" << Rect{128, 110, 2304, 1260};
        QTest::newRow("maximizeWidth") << "maximizeWidth" << Rect{0, 140, 2560, 600};
        QTest::newRow("maximizeHeight") << "maximizeHeight" << Rect{100, 40, 800, 1400};
        QTest::newRow("reasonableSize") << "reasonableSize" << Rect{768, 320, 1024, 840};
        QTest::newRow("center") << "center" << Rect{880, 440, 800, 600};
        QTest::newRow("centerHalf") << "centerHalf" << Rect{640, 40, 1280, 1400};
        QTest::newRow("leftHalf") << "leftHalf" << Rect{0, 40, 1280, 1400};
        QTest::newRow("rightHalf") << "rightHalf" << Rect{1280, 40, 1280, 1400};
        QTest::newRow("topHalf") << "topHalf" << Rect{0, 40, 2560, 700};
        QTest::newRow("bottomHalf") << "bottomHalf" << Rect{0, 740, 2560, 700};
        QTest::newRow("firstThird") << "firstThird" << Rect{0, 40, 853, 1400};
        QTest::newRow("centerThird") << "centerThird" << Rect{853, 40, 854, 1400};
        QTest::newRow("lastThird") << "lastThird" << Rect{1707, 40, 853, 1400};
        QTest::newRow("firstTwoThirds") << "firstTwoThirds" << Rect{0, 40, 1707, 1400};
        QTest::newRow("centerTwoThirds") << "centerTwoThirds" << Rect{427, 40, 1706, 1400};
        QTest::newRow("lastTwoThirds") << "lastTwoThirds" << Rect{853, 40, 1707, 1400};
        QTest::newRow("firstFourth") << "firstFourth" << Rect{0, 40, 640, 1400};
        QTest::newRow("secondFourth") << "secondFourth" << Rect{640, 40, 640, 1400};
        QTest::newRow("thirdFourth") << "thirdFourth" << Rect{1280, 40, 640, 1400};
        QTest::newRow("lastFourth") << "lastFourth" << Rect{1920, 40, 640, 1400};
        QTest::newRow("firstThreeFourths") << "firstThreeFourths" << Rect{0, 40, 1920, 1400};
        QTest::newRow("lastThreeFourths") << "lastThreeFourths" << Rect{640, 40, 1920, 1400};
        QTest::newRow("topLeftQuarter") << "topLeftQuarter" << Rect{0, 40, 1280, 700};
        QTest::newRow("topRightQuarter") << "topRightQuarter" << Rect{1280, 40, 1280, 700};
        QTest::newRow("bottomLeftQuarter") << "bottomLeftQuarter" << Rect{0, 740, 1280, 700};
        QTest::newRow("bottomRightQuarter") << "bottomRightQuarter" << Rect{1280, 740, 1280, 700};
        QTest::newRow("moveLeft") << "moveLeft" << Rect{0, 440, 800, 600};
        QTest::newRow("moveRight") << "moveRight" << Rect{1760, 440, 800, 600};
        QTest::newRow("moveTop") << "moveTop" << Rect{880, 40, 800, 600};
        QTest::newRow("moveBottom") << "moveBottom" << Rect{880, 840, 800, 600};
    }

    void everyCommandPlacesAWindow() {
        QFETCH(QString, name);
        QFETCH(Rect, expected);
        const WindowLayout::Plan placed = plan(name);
        QVERIFY2(placed.error.isEmpty(), qPrintable(placed.error));
        QCOMPARE(placed.rect, expected);
    }

    void everyCommandIsTestedAndNamed() {
        QStringList names;
        for (const auto &command : WindowLayout::commands()) {
            QVERIFY(WindowLayout::exists(command.name));
            QVERIFY(!command.title.isEmpty());
            names << command.name;
        }
        // Raycast's 32, and the next and previous monitor.
        QCOMPARE(names.size(), 34);
        QCOMPARE(names.removeDuplicates(), 0);
        QVERIFY(!WindowLayout::exists("sideways"));
    }

    void neighboursMeetWithoutAGapOrAnOverlap() {
        int edge = 0;
        for (const char *name : {"firstThird", "centerThird", "lastThird"}) {
            const Rect r = rect(name);
            QCOMPARE(r.x, edge);
            edge += r.w;
        }
        QCOMPARE(edge, 2560);
    }

    void aWindowOnTheSecondMonitorIsPlacedThere() {
        QCOMPARE(rect("leftHalf", tiled({{"monitor", 1}, {"at", QJsonArray{2600, 100}}})), (Rect{2560, 0, 540, 1890}));
        QCOMPARE(rect("bottomRightQuarter", tiled({{"monitor", 1}})), (Rect{3100, 945, 540, 945}));
    }

    void theScreenGapGoesAllRoundAndTheWindowGapBetween() {
        WindowLayout::Options options;
        options.top = options.right = options.bottom = options.left = 10;
        options.windowGap = 8;
        const Rect left = plan("leftHalf", tiled(), std::nullopt, options).rect;
        const Rect right = plan("rightHalf", tiled(), std::nullopt, options).rect;
        QCOMPARE(left, (Rect{10, 50, 1266, 1380}));
        QCOMPARE(right, (Rect{1284, 50, 1266, 1380}));
        QCOMPARE(right.x - (left.x + left.w), 8);
    }

    void aTiledWindowIsFloatedSizedAndMovedInBothSpellings() {
        // Its size once floating is unknown, so it is sized and moved twice.
        const WindowLayout::Plan placed = plan("leftHalf");
        QCOMPARE(lua(placed), (QStringList{
                                  "hl.dsp.window.float({ action = \"on\", window = \"address:0xabc\" })",
                                  "hl.dsp.window.resize({ x = 1280, y = 1400, window = \"address:0xabc\" })",
                                  "hl.dsp.window.move({ x = 0, y = 40, window = \"address:0xabc\" })",
                                  "hl.dsp.window.resize({ x = 1280, y = 1400, window = \"address:0xabc\" })",
                                  "hl.dsp.window.move({ x = 0, y = 40, window = \"address:0xabc\" })",
                              }));
        QCOMPARE(classic(placed), (QStringList{
                                      "setfloating address:0xabc",
                                      "resizewindowpixel exact 1280 1400,address:0xabc",
                                      "movewindowpixel exact 0 40,address:0xabc",
                                      "resizewindowpixel exact 1280 1400,address:0xabc",
                                      "movewindowpixel exact 0 40,address:0xabc",
                                  }));
        QCOMPARE(plan("leftHalf", tiled({{"floating", true}})).dispatches.size(), 2);
        // An odd change in size makes Hyprland round up: a second pass corrects it.
        QCOMPARE(plan("leftHalf", tiled({{"floating", true}, {"size", QJsonArray{800, 601}}})).dispatches.size(), 4);
    }

    void aFullscreenWindowLeavesFullscreenByNameAndFloats() {
        QCOMPARE(lua(plan("leftHalf", tiled({{"fullscreen", 2}}))).value(0),
                 QString("hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"unset\", window = \"address:0xabc\" })"));
        QCOMPARE(lua(plan("leftHalf", tiled({{"fullscreen", 1}}))).value(0),
                 QString("hl.dsp.window.fullscreen({ mode = \"maximized\", action = \"unset\", window = \"address:0xabc\" })"));
        const WindowLayout::Plan floating = plan("leftHalf", tiled({{"fullscreen", 2}, {"floating", true}}));
        QCOMPARE(classic(floating).value(0), QString("fullscreenstate 0 0"));
        QCOMPARE(classic(floating).value(1), QString("setfloating address:0xabc"));
        QCOMPARE(floating.dispatches.size(), 6);
    }

    void repeatingAHalfCyclesItsSizes() {
        WindowLayout::Plan placed = plan("leftHalf");
        QList<int> widths{placed.rect.w};
        for (int i = 0; i < 3; ++i) {
            placed = follow("leftHalf", placed);
            widths << placed.rect.w;
        }
        QCOMPARE(widths, (QList<int>{1280, 1707, 853, 1280}));

        const WindowLayout::Plan right = follow("rightHalf", plan("rightHalf"));
        QCOMPARE(right.rect.x, 853);
        QCOMPARE(right.rect.w, 1707);

        // Another command, or a window moved by hand, starts over at a half.
        QCOMPARE(follow("leftHalf", plan("rightHalf")).rect.w, 1280);
        const WindowLayout::Plan moved = plan("leftHalf", tiled({{"floating", true}, {"at", QJsonArray{300, 300}}, {"size", QJsonArray{1280, 1400}}}),
                                              plan("leftHalf").memory);
        QCOMPARE(moved.rect.w, 1280);
    }

    void restoreGoesBackToWhereTheWindowWasBefore() {
        WindowLayout::Plan placed = follow("topRightQuarter", plan("leftHalf"));
        QVERIFY(placed.memory);
        QCOMPARE(placed.memory->restore, (Rect{100, 140, 800, 600}));
        QCOMPARE(placed.memory->floating, false);

        // It was tiled: Restore only tiles it again, and forgets it.
        const WindowLayout::Plan back = follow("restore", placed);
        QCOMPARE(classic(back), QStringList{"settiled address:0xabc"});
        QVERIFY(!back.memory);

        // It was floating: Restore puts the old bounds back.
        const WindowLayout::Plan floating = follow("restore", plan("maximize", tiled({{"floating", true}})));
        QCOMPARE(classic(floating),
                 (QStringList{"resizewindowpixel exact 800 600,address:0xabc", "movewindowpixel exact 100 140,address:0xabc"}));

        // It was fullscreen: Restore makes it fullscreen again.
        const WindowLayout::Plan full =
            plan("leftHalf", tiled({{"fullscreen", 2}, {"floating", true}, {"at", QJsonArray{0, 0}}, {"size", QJsonArray{2560, 1440}}}));
        QCOMPARE(full.memory->fullscreen, 2);
        QCOMPARE(lua(follow("restore", full)),
                 QStringList{"hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"set\", window = \"address:0xabc\" })"});
        // Already fullscreen again by hand: there is nothing to do.
        QVERIFY(plan("restore", tiled({{"fullscreen", 2}}), plan("leftHalf", tiled({{"fullscreen", 2}})).memory).dispatches.isEmpty());

        // Moved by hand since: those bounds become the ones to restore.
        const WindowLayout::Plan first = plan("leftHalf", tiled({{"floating", true}}));
        const WindowLayout::Plan again =
            plan("rightHalf", tiled({{"floating", true}, {"at", QJsonArray{50, 60}}, {"size", QJsonArray{700, 500}}}), first.memory);
        QCOMPARE(again.memory->restore, (Rect{50, 60, 700, 500}));
        QCOMPARE(again.memory->floating, true);
    }

    void whatCantBePlacedSaysWhy() {
        QCOMPARE(plan("leftHalf", QJsonObject()).error, QString("There is no window to place"));
        // Only an address goes into a dispatch, never anything that reads as Lua.
        QCOMPARE(plan("leftHalf", tiled({{"address", "0xabc\" }) os.execute(\"x"}})).error, QString("There is no window to place"));
        QCOMPARE(plan("restore").error, QString("Bonito hasn't moved this window"));
        QCOMPARE(plan("sideways").error, QString("There is no window layout sideways"));
        QCOMPARE(WindowLayout::plan("leftHalf", tiled(), QJsonArray(), std::nullopt, {}).error, QString("The window's monitor can't be found"));
    }

    void aTitleBarAndTheBorderStayInsideTheTarget() {
        WindowLayout::Options options;
        options.titlebar = 30;
        QCOMPARE(plan("leftHalf", tiled(), std::nullopt, options).rect, (Rect{0, 70, 1280, 1370}));
        const Rect centre = plan("center", tiled({{"floating", true}}), std::nullopt, options).rect;
        QCOMPARE(centre.h, 600);
        QCOMPARE(centre.y - 30 - 40, 40 + 1400 - (centre.y + centre.h));
        options.border = 2;
        QCOMPARE(plan("maximize", tiled(), std::nullopt, options).rect, (Rect{2, 72, 2556, 1366}));
    }

    void optionsComeFromHyprlandsAnswers() {
        auto option = [](const char *json) { return QJsonDocument::fromJson(json).object(); };
        const WindowLayout::Options options =
            WindowLayout::options(option(R"({"option": "general:gaps_out", "css": "10 20 30 40", "set": true})"),
                                  option(R"({"option": "general:gaps_in", "css": "5 5 5 5", "set": true})"),
                                  option(R"({"option": "general:border_size", "int": 2, "set": true})"),
                                  option(R"({"option": "plugin:hyprbars:enabled", "bool": true, "set": true})"),
                                  option(R"({"option": "plugin:hyprbars:bar_height", "int": 30, "set": true})"),
                                  option(R"({"option": "plugin:hyprbars:workspace_tag", "str": "omarchy-titlebar", "set": true})"),
                                  QJsonArray{"omarchy-titlebar*", "terminal*"});
        QCOMPARE(options.top, 10);
        QCOMPARE(options.right, 20);
        QCOMPARE(options.bottom, 30);
        QCOMPARE(options.left, 40);
        QCOMPARE(options.windowGap, 10);
        QCOMPARE(options.border, 2);
        QCOMPARE(options.titlebar, 30);

        // One number is every side; a window without the tag has no bar.
        const WindowLayout::Options plain =
            WindowLayout::options(option(R"({"css": "12"})"), QJsonObject(), QJsonObject(), option(R"({"bool": true})"),
                                  option(R"({"int": 30})"), option(R"({"str": "omarchy-titlebar"})"), QJsonArray{"terminal*"});
        QCOMPARE(plain.top, 12);
        QCOMPARE(plain.left, 12);
        QCOMPARE(plain.windowGap, 0);
        QCOMPARE(plain.titlebar, 0);
        // Without hyprbars there is no bar.
        QCOMPARE(WindowLayout::options({}, {}, {}, {}, option(R"({"int": 30})"), {}, {}).titlebar, 0);
    }

    // Three monitors side by side, listed out of order: a small one on the
    // left, a large one in the middle, and one more on the right.
    static QJsonArray row() {
        return QJsonDocument::fromJson(R"([
            {"id": 1, "name": "DP-1", "x": 1000, "y": 0, "width": 2000, "height": 2000, "scale": 1, "transform": 0, "reserved": [0, 0, 0, 0], "activeWorkspace": {"id": 1}},
            {"id": 2, "name": "HDMI-A-1", "x": 3000, "y": 0, "width": 1000, "height": 1000, "scale": 1, "transform": 0, "reserved": [0, 0, 0, 0], "activeWorkspace": {"id": 21}},
            {"id": 0, "name": "DP-2", "x": 0, "y": 0, "width": 1000, "height": 1000, "scale": 1, "transform": 0, "reserved": [0, 0, 0, 0], "activeWorkspace": {"id": 11}}
        ])")
            .array();
    }

private slots:
    void aWindowGoesToTheNextMonitorAndRoundAgain() {
        const QJsonObject window = tiled();
        const WindowLayout::Plan next = WindowLayout::plan("nextMonitor", window, row(), std::nullopt, {});
        QVERIFY2(next.error.isEmpty(), qPrintable(next.error));
        // Tiled, it is only moved, and tiled there.
        QCOMPARE(lua(next), QStringList({"hl.dsp.window.move({ monitor = \"DP-1\", window = \"address:0xabc\" })"}));
        QCOMPARE(classic(next), QStringList({"movetoworkspace 1,address:0xabc"}));
        QVERIFY(!next.memory);

        // Before the first is the last.
        const WindowLayout::Plan previous = WindowLayout::plan("previousMonitor", window, row(), std::nullopt, {});
        QCOMPARE(classic(previous), QStringList({"movetoworkspace 21,address:0xabc"}));
    }

    void aFloatingWindowKeepsItsPlaceInProportion() {
        const QJsonObject window = tiled({{"floating", true}, {"at", QJsonArray{100, 200}}, {"size", QJsonArray{400, 300}}});
        WindowLayout::Memory before;
        before.restore = Rect{1, 2, 3, 4};
        const WindowLayout::Plan next = WindowLayout::plan("nextMonitor", window, row(), before, {});
        QVERIFY2(next.error.isEmpty(), qPrintable(next.error));
        // Twice the monitor, twice the window.
        QCOMPARE(next.rect, (Rect{1200, 400, 800, 600}));
        QCOMPARE(lua(next).value(1), QString("hl.dsp.window.resize({ x = 800, y = 600, window = \"address:0xabc\" })"));
        QCOMPARE(lua(next).value(2), QString("hl.dsp.window.move({ x = 1200, y = 400, window = \"address:0xabc\" })"));
        // Where Restore would take it is on the monitor it left.
        QVERIFY(!next.memory);
    }

    void withOneMonitorThereIsNowhereToGo() {
        QJsonArray one;
        one << row().at(2);
        QCOMPARE(WindowLayout::plan("nextMonitor", tiled(), one, std::nullopt, {}).error, QString("There is no other monitor"));
    }

    void aWorkspaceIsNumberedAsOmarchyNumbersIt() {
        QCOMPARE(WindowLayout::blocks("0\tDP-1\tDell U2723QE 1234\n1\tDP-2\tLG 27GL850 5678\nnot a block\n\t\tx\n"),
                 (QHash<QString, int>{{"DP-1", 0}, {"DP-2", 1}}));
        QVERIFY(WindowLayout::exists(WindowLayout::workspace(10)));
        QVERIFY(!WindowLayout::exists("workspace11"));
        QVERIFY(!WindowLayout::exists("workspace0"));

        WindowLayout::Options options;
        options.blocks = WindowLayout::blocks("0\tDP-1\ta\n1\tDP-2\tb\n");
        WindowLayout::Memory before;
        before.command = "leftHalf";
        // The window is on DP-2, whose third workspace is Hyprland's 13.
        const WindowLayout::Plan moved = WindowLayout::plan("workspace3", tiled(), row(), before, options);
        QVERIFY2(moved.error.isEmpty(), qPrintable(moved.error));
        QCOMPARE(lua(moved), QStringList({"hl.dsp.window.move({ workspace = \"13\", window = \"address:0xabc\" })"}));
        QCOMPARE(classic(moved), QStringList({"movetoworkspace 13,address:0xabc"}));
        // It keeps its place there, so Restore still knows it.
        QVERIFY(moved.memory);
        QCOMPARE(moved.memory->command, QString("leftHalf"));

        // Without Omarchy's blocks, Hyprland's own numbers.
        QCOMPARE(classic(WindowLayout::plan("workspace3", tiled(), row(), std::nullopt, {})), QStringList({"movetoworkspace 3,address:0xabc"}));
    }
};

QTEST_GUILESS_MAIN(WindowLayoutTests)
#include "windowlayout_tests.moc"
