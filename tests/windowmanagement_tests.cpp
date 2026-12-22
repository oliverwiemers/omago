#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QtTest>

#include "windowmanagement.h"

using WindowManagement::Rect;

namespace WindowManagement {
// How QCOMPARE writes a rectangle that isn't the one expected.
char *toString(const Rect &rect) {
    return qstrdup(QString("%1,%2 %3x%4").arg(rect.x).arg(rect.y).arg(rect.w).arg(rect.h).toUtf8());
}
} // namespace WindowManagement

// Window Management's arithmetic, with the cases omacast checks
// (tests/window-management.test.js, its golden table kept as it is), on two
// monitors: a 2560×1440 one with a 40 px bar on top, and a 4K one at scale 2
// to its right, turned on its side. Then Omago's own: other monitors and
// workspaces (from the Tuna-style Omago), Minimize, Toggle Fullscreen and
// Always on Top.
class WindowManagementTests : public QObject {
    Q_OBJECT

private:
    static QJsonArray monitors() {
        return QJsonDocument::fromJson(R"([
            {"id": 0, "x": 0, "y": 0, "width": 2560, "height": 1440, "scale": 1, "transform": 0, "reserved": [0, 40, 0, 0], "focused": true},
            {"id": 1, "x": 2560, "y": 0, "width": 3840, "height": 2160, "scale": 2, "transform": 1, "reserved": [0, 0, 0, 30], "focused": false}
        ])")
            .array();
    }

    static constexpr Rect area{0, 40, 2560, 1400};

    // A tiled window on the first monitor, with some of it changed.
    static QJsonObject tiled(const QJsonObject &changes = {}) {
        QJsonObject window{{"address", "0xabc"}, {"at", QJsonArray{100, 140}}, {"size", QJsonArray{800, 600}},
                           {"floating", false},  {"fullscreen", 0},          {"monitor", 0}};
        for (auto it = changes.begin(); it != changes.end(); ++it)
            window[it.key()] = it.value();
        return window;
    }

    static WindowManagement::Plan plan(const QString &name, const QJsonObject &window = tiled(),
                                       const std::optional<WindowManagement::Memory> &memory = std::nullopt,
                                       const WindowManagement::Options &options = {}) {
        return WindowManagement::plan(name, window, monitors(), memory, options);
    }

    static Rect rect(const QString &name, const QJsonObject &window = tiled()) {
        const WindowManagement::Plan placed = plan(name, window);
        if (!placed.error.isEmpty())
            qWarning("%s: %s", qPrintable(name), qPrintable(placed.error));
        return placed.rect;
    }

    // The same command or another, on the window where the last plan put it.
    static WindowManagement::Plan follow(const QString &name, const WindowManagement::Plan &previous) {
        const Rect r = previous.rect;
        return plan(name, tiled({{"floating", true}, {"at", QJsonArray{r.x, r.y}}, {"size", QJsonArray{r.w, r.h}}}), previous.memory);
    }

    static QStringList lua(const WindowManagement::Plan &plan) {
        QStringList out;
        for (const WindowManagement::Dispatch &dispatch : plan.dispatches)
            out << dispatch.lua;
        return out;
    }

    static QStringList classic(const WindowManagement::Plan &plan) {
        QStringList out;
        for (const WindowManagement::Dispatch &dispatch : plan.dispatches)
            out << dispatch.classicLine();
        return out;
    }

    static QStringList names(const WindowManagement::Plan &plan) {
        QStringList out;
        for (const WindowManagement::Dispatch &dispatch : plan.dispatches)
            out << dispatch.classic;
        return out;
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
    void theWorkAreaLeavesOutReservedSpaceScaleAndRotation() {
        QCOMPARE(WindowManagement::workArea(monitors().at(0).toObject(), 0), area);
        QCOMPARE(WindowManagement::workArea(monitors().at(1).toObject(), 0), (Rect{2560, 0, 1080, 1890}));
        QCOMPARE(WindowManagement::workArea(monitors().at(0).toObject(), 10), (Rect{10, 50, 2540, 1380}));
    }

    void goldenGeometryOnA2560By1400WorkAreaAtY40() {
        const QHash<QString, Rect> golden{
            {"maximize", {0, 40, 2560, 1400}},
            {"maximizeAlmost", {128, 110, 2304, 1260}},
            {"maximizeWidth", {0, 140, 2560, 600}},
            {"maximizeHeight", {100, 40, 800, 1400}},
            {"reasonableSize", {768, 320, 1024, 840}},
            {"center", {880, 440, 800, 600}},
            {"centerHalf", {640, 40, 1280, 1400}},
            {"leftHalf", {0, 40, 1280, 1400}},
            {"rightHalf", {1280, 40, 1280, 1400}},
            {"topHalf", {0, 40, 2560, 700}},
            {"bottomHalf", {0, 740, 2560, 700}},
            {"firstThird", {0, 40, 853, 1400}},
            {"centerThird", {853, 40, 854, 1400}},
            {"lastThird", {1707, 40, 853, 1400}},
            {"firstTwoThird", {0, 40, 1707, 1400}},
            {"centerTwoThird", {427, 40, 1706, 1400}},
            {"lastTwoThird", {853, 40, 1707, 1400}},
            {"topThird", {0, 40, 2560, 467}},
            {"middleThird", {0, 507, 2560, 466}},
            {"bottomThird", {0, 973, 2560, 467}},
            {"topTwoThird", {0, 40, 2560, 933}},
            {"bottomTwoThird", {0, 507, 2560, 933}},
            {"topCenterTwoThird", {427, 40, 1706, 700}},
            {"bottomCenterTwoThird", {427, 740, 1706, 700}},
            {"firstFourth", {0, 40, 640, 1400}},
            {"secondFourth", {640, 40, 640, 1400}},
            {"thirdFourth", {1280, 40, 640, 1400}},
            {"lastFourth", {1920, 40, 640, 1400}},
            {"firstThreeFourth", {0, 40, 1920, 1400}},
            {"centerThreeFourth", {320, 40, 1920, 1400}},
            {"lastThreeFourth", {640, 40, 1920, 1400}},
            {"topFirstFourth", {0, 40, 2560, 350}},
            {"topSecondFourth", {0, 390, 2560, 350}},
            {"topThirdFourth", {0, 740, 2560, 350}},
            {"topLastFourth", {0, 1090, 2560, 350}},
            {"topThreeFourth", {0, 40, 2560, 1050}},
            {"bottomThreeFourth", {0, 390, 2560, 1050}},
            {"topLeftQuarter", {0, 40, 1280, 700}},
            {"topRightQuarter", {1280, 40, 1280, 700}},
            {"bottomLeftQuarter", {0, 740, 1280, 700}},
            {"bottomRightQuarter", {1280, 740, 1280, 700}},
            {"topLeftSixth", {0, 40, 853, 700}},
            {"topCenterSixth", {853, 40, 854, 700}},
            {"topRightSixth", {1707, 40, 853, 700}},
            {"bottomLeftSixth", {0, 740, 853, 700}},
            {"bottomCenterSixth", {853, 740, 854, 700}},
            {"bottomRightSixth", {1707, 740, 853, 700}},
            {"moveLeft", {0, 440, 800, 600}},
            {"moveRight", {1760, 440, 800, 600}},
            {"moveTop", {880, 40, 800, 600}},
            {"moveBottom", {880, 840, 800, 600}},
        };
        // omacast's 52 come first, and all but Restore place the window.
        QStringList placing;
        for (int i = 0; i < 52; ++i)
            if (WindowManagement::commands().at(i).name != "restore")
                placing << WindowManagement::commands().at(i).name;
        QStringList keys = golden.keys();
        keys.sort();
        placing.sort();
        QCOMPARE(keys, placing);
        for (const QString &name : placing) {
            const Rect placed = rect(name);
            if (placed != golden.value(name))
                QFAIL(qPrintable(QString("%1: %2").arg(name, QString::fromUtf8(QTest::toString(placed)))));
        }
    }

    void neighbouringRegionsMeetWithoutAGapOrAnOverlap() {
        for (const QStringList &group : {QStringList{"firstThird", "centerThird", "lastThird"},
                                         QStringList{"topThird", "middleThird", "bottomThird"},
                                         QStringList{"topLeftSixth", "topCenterSixth", "topRightSixth"}}) {
            const bool horizontal = group.constFirst() != "topThird";
            int edge = horizontal ? area.x : area.y;
            for (const QString &name : group) {
                const Rect r = rect(name);
                QCOMPARE(horizontal ? r.x : r.y, edge);
                edge += horizontal ? r.w : r.h;
            }
            QCOMPARE(edge, horizontal ? area.x + area.w : area.y + area.h);
        }
    }

    void aWindowOnTheSecondMonitorIsPlacedOnThatMonitor() {
        QCOMPARE(rect("leftHalf", tiled({{"monitor", 1}, {"at", QJsonArray{2600, 100}}})), (Rect{2560, 0, 540, 1890}));
        QCOMPARE(rect("bottomRightQuarter", tiled({{"monitor", 1}})), (Rect{3100, 945, 540, 945}));
    }

    void theScreenGapGoesAllRoundTheWindowGapBetweenNeighbours() {
        WindowManagement::Options options;
        options.screenGap = 10;
        options.windowGap = 8;
        const Rect left = plan("leftHalf", tiled(), std::nullopt, options).rect;
        const Rect right = plan("rightHalf", tiled(), std::nullopt, options).rect;
        QCOMPARE(left, (Rect{10, 50, 1266, 1380}));
        QCOMPARE(right, (Rect{1284, 50, 1266, 1380}));
        QCOMPARE(right.x - (left.x + left.w), 8);
    }

    void aTiledWindowIsFloatedThenSizedThenMovedInBothSpellings() {
        // Its size once floating is unknown, so it is sized and moved twice.
        const WindowManagement::Plan p = plan("leftHalf");
        QCOMPARE(lua(p), QStringList({
                             "hl.dsp.window.float({ action = \"on\", window = \"address:0xabc\" })",
                             "hl.dsp.window.resize({ x = 1280, y = 1400, window = \"address:0xabc\" })",
                             "hl.dsp.window.move({ x = 0, y = 40, window = \"address:0xabc\" })",
                             "hl.dsp.window.resize({ x = 1280, y = 1400, window = \"address:0xabc\" })",
                             "hl.dsp.window.move({ x = 0, y = 40, window = \"address:0xabc\" })",
                         }));
        QCOMPARE(classic(p), QStringList({
                                 "setfloating address:0xabc",
                                 "resizewindowpixel exact 1280 1400,address:0xabc",
                                 "movewindowpixel exact 0 40,address:0xabc",
                                 "resizewindowpixel exact 1280 1400,address:0xabc",
                                 "movewindowpixel exact 0 40,address:0xabc",
                             }));
        QCOMPARE(plan("leftHalf", tiled({{"floating", true}})).dispatches.size(), 2);
        // An odd change in size makes Hyprland round up: the second pass corrects it.
        const WindowManagement::Plan odd = plan("leftHalf", tiled({{"floating", true}, {"size", QJsonArray{800, 601}}}));
        QCOMPARE(names(odd), QStringList({"resizewindowpixel", "movewindowpixel", "resizewindowpixel", "movewindowpixel"}));
    }

    void aFullscreenOrMaximizedWindowLeavesThatStateByNameAndIsFloated() {
        QCOMPARE(lua(plan("leftHalf", tiled({{"fullscreen", 2}}))).value(0),
                 QString("hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"unset\", window = \"address:0xabc\" })"));
        QCOMPARE(lua(plan("leftHalf", tiled({{"fullscreen", 1}}))).value(0),
                 QString("hl.dsp.window.fullscreen({ mode = \"maximized\", action = \"unset\", window = \"address:0xabc\" })"));
        // Leaving fullscreen can change the float state, so it is set either way.
        QCOMPARE(names(plan("leftHalf", tiled({{"fullscreen", 2}, {"floating", true}}))),
                 QStringList({"fullscreenstate", "setfloating", "resizewindowpixel", "movewindowpixel", "resizewindowpixel",
                              "movewindowpixel"}));
    }

    void repeatingAHalfCyclesThroughHalfTwoThirdsAndAThird() {
        WindowManagement::Plan p = plan("leftHalf");
        QList<int> widths{p.rect.w};
        for (int i = 0; i < 3; ++i) {
            p = follow("leftHalf", p);
            widths << p.rect.w;
        }
        QCOMPARE(widths, QList<int>({1280, 1707, 853, 1280}));

        const WindowManagement::Plan right = follow("rightHalf", plan("rightHalf"));
        QCOMPARE(right.rect.x, 853);
        QCOMPARE(right.rect.w, 1707);

        // Another command, or a window moved by hand, starts over at a half.
        QCOMPARE(follow("leftHalf", plan("rightHalf")).rect.w, 1280);
        const WindowManagement::Plan first = plan("leftHalf");
        const WindowManagement::Plan moved = plan("leftHalf", tiled({{"floating", true}, {"at", QJsonArray{300, 300}},
                                                                     {"size", QJsonArray{1280, 1400}}}),
                                                  first.memory);
        QCOMPARE(moved.rect.w, 1280);
    }

    void restoreReturnsToTheBoundsFromBeforeTheFirstCommand() {
        const WindowManagement::Plan p = follow("topRightQuarter", plan("leftHalf"));
        QVERIFY(p.memory);
        QCOMPARE(p.memory->restore, (Rect{100, 140, 800, 600}));
        QCOMPARE(p.memory->floating, false);

        // It was tiled: Restore only tiles it again, and forgets it.
        const WindowManagement::Plan back = follow("restore", p);
        QCOMPARE(names(back), QStringList({"settiled"}));
        QVERIFY(!back.memory);

        // It was floating: Restore puts the old bounds back.
        const WindowManagement::Plan floating = follow("restore", plan("maximize", tiled({{"floating", true}})));
        QCOMPARE(classic(floating), QStringList({"resizewindowpixel exact 800 600,address:0xabc", "movewindowpixel exact 100 140,address:0xabc"}));

        // It was fullscreen: Restore makes it fullscreen again, not a window that size.
        WindowManagement::Plan full = plan("leftHalf", tiled({{"fullscreen", 2}, {"floating", true}, {"at", QJsonArray{0, 0}},
                                                              {"size", QJsonArray{2560, 1440}}}));
        QCOMPARE(full.memory->fullscreen, 2);
        full = follow("restore", full);
        QCOMPARE(lua(full), QStringList({"hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"set\", window = \"address:0xabc\" })"}));
        QCOMPARE(classic(full), QStringList({"fullscreenstate 2 2"}));
        // Already fullscreen again by hand: nothing to do.
        const WindowManagement::Plan same = plan("leftHalf", tiled({{"fullscreen", 2}}));
        QCOMPARE(plan("restore", tiled({{"fullscreen", 2}}), same.memory).dispatches.size(), 0);

        // Moved by hand since: those bounds become the ones to restore.
        const WindowManagement::Plan first = plan("leftHalf", tiled({{"floating", true}}));
        const WindowManagement::Plan again = plan("rightHalf", tiled({{"floating", true}, {"at", QJsonArray{50, 60}},
                                                                      {"size", QJsonArray{700, 500}}}),
                                                  first.memory);
        QCOMPARE(again.memory->restore, (Rect{50, 60, 700, 500}));
        QCOMPARE(again.memory->floating, true);
    }

    void errorsNoWindowNothingToRestoreUnknownCommandOddAddresses() {
        QCOMPARE(plan("leftHalf", QJsonObject()).error, QString("No focused window"));
        QCOMPARE(plan("leftHalf", tiled({{"address", "0xabc\" })) os.execute(\"x"}})).error, QString("No focused window"));
        QCOMPARE(plan("leftHalf", tiled({{"at", QJsonArray{100}}})).error, QString("No focused window"));
        QCOMPARE(plan("restore").error, QString("Nothing to restore"));
        QCOMPARE(plan("nope").error, QString("Unknown window command nope"));
        QCOMPARE(WindowManagement::plan("leftHalf", tiled(), {}, std::nullopt, {}).error, QString("No monitor for the focused window"));
    }

    void everyCommandHasItsOwnShortcutName() {
        QSet<QString> names, shortcuts;
        static const QRegularExpression pattern("^window-[a-z0-9]+(-[a-z0-9]+)*$");
        for (const WindowManagement::Command &command : WindowManagement::commands()) {
            names << command.name;
            shortcuts << command.shortcut;
            QVERIFY2(pattern.match(command.shortcut).hasMatch(), qPrintable(command.shortcut));
        }
        QCOMPARE(names.size(), WindowManagement::commands().size());
        QCOMPARE(shortcuts.size(), WindowManagement::commands().size());
        // omacast's 52, the two monitors, Minimize, Toggle Fullscreen, Always
        // on Top, and ten workspaces.
        QCOMPARE(WindowManagement::commands().size(), 52 + 5 + 10);
        QCOMPARE(WindowManagement::command("maximizeAlmost")->shortcut, QString("window-almost-maximize"));
        QCOMPARE(WindowManagement::command("firstTwoThird")->shortcut, QString("window-first-two-thirds"));
        QCOMPARE(WindowManagement::command("workspace10")->title, QString("Move to Workspace 10"));
        QCOMPARE(WindowManagement::title("workspace3"), QString("Move to Workspace 3"));
        QCOMPARE(WindowManagement::command("moveTop")->keywords, QStringList({"up"}));
    }

    void aTitleBarDrawnAboveTheWindowStaysInsideTheTarget() {
        WindowManagement::Options options;
        options.titlebar = 30;
        QCOMPARE(plan("leftHalf", tiled(), std::nullopt, options).rect, (Rect{0, 70, 1280, 1370}));
        const Rect centre = plan("center", tiled({{"floating", true}}), std::nullopt, options).rect;
        QCOMPARE(centre.h, 600);
        QCOMPARE(centre.y - 30 - area.y, area.y + area.h - (centre.y + centre.h));
    }

    void theBorderStaysOnTheWindowsOwnMonitor() {
        WindowManagement::Options options;
        options.titlebar = 30;
        options.border = 2;
        QCOMPARE(plan("maximize", tiled(), std::nullopt, options).rect, (Rect{2, 72, 2556, 1366}));
    }

    void hyprbarsDrawsOnTaggedWindowsOnly() {
        auto option = [](const char *json) { return QJsonDocument::fromJson(json).object(); };
        const QJsonObject on = option(R"({"option": "plugin:hyprbars:enabled", "int": 1, "set": true})");
        const QJsonObject height = option(R"({"option": "plugin:hyprbars:bar_height", "int": 26, "set": true})");
        const QJsonObject tag = option(R"({"option": "plugin:hyprbars:workspace_tag", "str": "omarchy-titlebar", "set": true})");
        QCOMPARE(WindowManagement::titlebar(on, height, QJsonObject(), {}), 26);
        QCOMPARE(WindowManagement::titlebar(on, height, tag, QJsonArray{"omarchy-titlebar*"}), 26);
        QCOMPARE(WindowManagement::titlebar(on, height, tag, QJsonArray{"other"}), 0);
        QCOMPARE(WindowManagement::titlebar(option(R"({"int": 0})"), height, QJsonObject(), {}), 0);
        // Not loaded: Hyprland answers with no such option.
        QCOMPARE(WindowManagement::titlebar(QJsonObject(), height, QJsonObject(), {}), 0);
    }

    void aWindowGoesToTheNextMonitorAndRoundAgain() {
        const WindowManagement::Plan next = WindowManagement::plan("nextMonitor", tiled(), row(), std::nullopt, {});
        QVERIFY2(next.error.isEmpty(), qPrintable(next.error));
        // Tiled, it is only moved, and tiled there.
        QCOMPARE(lua(next), QStringList({"hl.dsp.window.move({ monitor = \"DP-1\", window = \"address:0xabc\" })"}));
        QCOMPARE(classic(next), QStringList({"movetoworkspace 1,address:0xabc"}));
        QVERIFY(!next.memory);
        // Before the first is the last.
        QCOMPARE(classic(WindowManagement::plan("previousMonitor", tiled(), row(), std::nullopt, {})),
                 QStringList({"movetoworkspace 21,address:0xabc"}));
    }

    void aFloatingWindowKeepsItsPlaceOnTheNextMonitorInProportion() {
        const QJsonObject window = tiled({{"floating", true}, {"at", QJsonArray{100, 200}}, {"size", QJsonArray{400, 300}}});
        WindowManagement::Memory before;
        before.restore = Rect{1, 2, 3, 4};
        const WindowManagement::Plan next = WindowManagement::plan("nextMonitor", window, row(), before, {});
        QVERIFY2(next.error.isEmpty(), qPrintable(next.error));
        // Twice the monitor, twice the window.
        QCOMPARE(next.rect, (Rect{1200, 400, 800, 600}));
        QCOMPARE(lua(next).value(1), QString("hl.dsp.window.resize({ x = 800, y = 600, window = \"address:0xabc\" })"));
        QCOMPARE(lua(next).value(2), QString("hl.dsp.window.move({ x = 1200, y = 400, window = \"address:0xabc\" })"));
        // Where Restore would take it is on the monitor it left.
        QVERIFY(!next.memory);
    }

    void withOneMonitorThereIsNowhereToGo() {
        QCOMPARE(WindowManagement::plan("nextMonitor", tiled(), QJsonArray{row().at(2)}, std::nullopt, {}).error,
                 QString("There is no other monitor"));
    }

    void aWorkspaceIsNumberedAsOmarchyNumbersIt() {
        QCOMPARE(WindowManagement::blocks("0\tDP-1\tDell U2723QE 1234\n1\tDP-2\tLG 27GL850 5678\nnot a block\n\t\tx\n2\t\tunplugged\n"),
                 (QHash<QString, int>{{"DP-1", 0}, {"DP-2", 1}}));
        QCOMPARE(WindowManagement::workspaceSlot("workspace10"), 10);
        QCOMPARE(WindowManagement::workspaceSlot("workspace11"), 0);
        QCOMPARE(WindowManagement::workspaceSlot("workspace0"), 0);

        WindowManagement::Options options;
        options.blocks = WindowManagement::blocks("0\tDP-1\ta\n1\tDP-2\tb\n");
        WindowManagement::Memory before;
        before.command = "leftHalf";
        // The window is on DP-2, whose third workspace is Hyprland's 13.
        const WindowManagement::Plan moved = WindowManagement::plan("workspace3", tiled(), row(), before, options);
        QVERIFY2(moved.error.isEmpty(), qPrintable(moved.error));
        QCOMPARE(lua(moved), QStringList({"hl.dsp.window.move({ workspace = \"13\", window = \"address:0xabc\" })"}));
        QCOMPARE(classic(moved), QStringList({"movetoworkspace 13,address:0xabc"}));
        // It keeps its place there, so Restore still knows it.
        QVERIFY(moved.memory);
        QCOMPARE(moved.memory->command, QString("leftHalf"));
        // Without Omarchy's blocks, Hyprland's own numbers.
        QCOMPARE(classic(WindowManagement::plan("workspace3", tiled(), row(), std::nullopt, {})),
                 QStringList({"movetoworkspace 3,address:0xabc"}));
    }

    void minimizeWaitsOnTheSpecialWorkspaceAsOmarchysDockExpects() {
        const QJsonObject window = tiled({{"workspace", QJsonObject{{"id", 3}, {"name", "3"}}},
                                          {"tags", QJsonArray{"omarchy-minimized-from-7", "omarchy-titlebar*"}}});
        const WindowManagement::Plan p = plan("minimize", window);
        QVERIFY2(p.error.isEmpty(), qPrintable(p.error));
        QCOMPARE(lua(p), QStringList({
                             "hl.dsp.window.tag({ tag = \"-omarchy-minimized-from-7\", window = \"address:0xabc\" })",
                             "hl.dsp.window.tag({ tag = \"+omarchy-minimized-from-3\", window = \"address:0xabc\" })",
                             "hl.dsp.window.move({ workspace = \"special:minimized\", follow = false, window = \"address:0xabc\" })",
                             "hl.dsp.focus({ workspace = \"3\" })",
                         }));
        QCOMPARE(classic(p), QStringList({
                                 "tagwindow -omarchy-minimized-from-7 address:0xabc",
                                 "tagwindow +omarchy-minimized-from-3 address:0xabc",
                                 "movetoworkspacesilent special:minimized,address:0xabc",
                                 "workspace 3",
                             }));
        // Already on a special workspace: there is nowhere to come back to.
        QCOMPARE(plan("minimize", tiled({{"workspace", QJsonObject{{"id", -98}, {"name", "special:minimized"}}}})).error,
                 QString("Only a window on a workspace can be minimized"));
    }

    void toggleFullscreenSetsOrUnsetsAndKeepsTheMemory() {
        WindowManagement::Memory before;
        before.command = "leftHalf";
        const WindowManagement::Plan on = plan("toggleFullscreen", tiled(), before);
        QCOMPARE(lua(on), QStringList({"hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"set\", window = \"address:0xabc\" })"}));
        QVERIFY(on.memory);
        // A maximized window goes fullscreen; a fullscreen one comes out.
        QCOMPARE(classic(plan("toggleFullscreen", tiled({{"fullscreen", 1}}))), QStringList({"fullscreenstate 2 2"}));
        QCOMPARE(classic(plan("toggleFullscreen", tiled({{"fullscreen", 2}}))), QStringList({"fullscreenstate 0 0"}));
    }

    void alwaysOnTopFloatsAndPinsAndLetsGoAgain() {
        const WindowManagement::Plan on = plan("alwaysOnTop");
        QCOMPARE(lua(on), QStringList({
                              "hl.dsp.window.float({ action = \"on\", window = \"address:0xabc\" })",
                              "hl.dsp.window.pin({ window = \"address:0xabc\" })",
                              "hl.dsp.window.alter_zorder({ mode = \"top\", window = \"address:0xabc\" })",
                          }));
        QCOMPARE(classic(on), QStringList({"setfloating address:0xabc", "pin address:0xabc", "alterzorder top,address:0xabc"}));
        QCOMPARE(names(plan("alwaysOnTop", tiled({{"floating", true}}))), QStringList({"pin", "alterzorder"}));
        QCOMPARE(classic(plan("alwaysOnTop", tiled({{"floating", true}, {"pinned", true}}))), QStringList({"pin address:0xabc"}));
    }

    // What a click on another monitor lands on, for the launcher to hand the
    // keyboard to: the monitors above, the second at 1080x1920 logical.
    void theSpotUnderAPointIsTheTopWindowOnTheWorkspaceShownThere() {
        QJsonArray screens = monitors();
        QJsonObject first = screens.at(0).toObject(), second = screens.at(1).toObject();
        first["name"] = "DP-1";
        first["activeWorkspace"] = QJsonObject{{"id", 1}, {"name", "1"}};
        first["specialWorkspace"] = QJsonObject{{"id", 0}, {"name", ""}};
        second["name"] = "DP-2";
        second["activeWorkspace"] = QJsonObject{{"id", 4}, {"name", "4"}};
        second["specialWorkspace"] = QJsonObject{{"id", 0}, {"name", ""}};
        screens = {first, second};
        auto window = [](const char *address, int monitor, int workspace, QJsonArray at, QJsonArray size,
                         const QJsonObject &changes = {}) {
            QJsonObject out{{"address", address}, {"monitor", monitor}, {"workspace", QJsonObject{{"id", workspace}}},
                            {"at", at},           {"size", size},       {"mapped", true},
                            {"hidden", false},    {"floating", false},  {"fullscreen", 0},
                            {"pinned", false}};
            for (auto it = changes.begin(); it != changes.end(); ++it)
                out[it.key()] = it.value();
            return out;
        };
        QJsonArray clients{
            window("0xa", 0, 1, {0, 40}, {1280, 1400}),
            window("0xb", 0, 1, {1280, 40}, {1280, 1400}),
            window("0xc", 0, 2, {0, 40}, {2560, 1400}),
            window("0xd", 1, 4, {2560, 0}, {1080, 1890}),
            // Floating above the tiled one, though earlier in the list.
            window("0xe", 0, 1, {200, 200}, {400, 300}, {{"floating", true}}),
            window("0xf", 0, 1, {300, 300}, {400, 300}, {{"floating", true}}),
            window("0x10", 0, 1, {100, 900}, {300, 300}, {{"hidden", true}, {"floating", true}}),
        };

        auto at = [&](double x, double y) { return WindowManagement::spotAt(clients, screens, x, y); };
        QCOMPARE(at(100, 100).monitor, QString("DP-1"));
        QCOMPARE(at(100, 100).address, QString("0xa"));
        QCOMPARE(at(2000, 100).address, QString("0xb"));
        // On the turned monitor, below its first 1080 rows as well.
        QCOMPARE(at(3000, 1500).monitor, QString("DP-2"));
        QCOMPARE(at(3000, 1500).address, QString("0xd"));
        // Two floating windows overlap; the later one is on top.
        QCOMPARE(at(250, 250).address, QString("0xe"));
        QCOMPARE(at(350, 350).address, QString("0xf"));
        // A hidden one is not there.
        QCOMPARE(at(150, 950).address, QString("0xa"));
        // On a monitor, over no window: the bar, or an empty workspace.
        QCOMPARE(at(100, 10).monitor, QString("DP-1"));
        QVERIFY(at(100, 10).address.isEmpty());
        // Off every monitor.
        QVERIFY(at(5000, 100).monitor.isEmpty());
        QVERIFY(at(5000, 100).address.isEmpty());

        // A fullscreen window covers the floating ones.
        clients[1] = window("0xb", 0, 1, {0, 0}, {2560, 1440}, {{"fullscreen", 2}});
        QCOMPARE(at(350, 350).address, QString("0xb"));
        // A pinned window shows on whatever workspace is there.
        clients << window("0x11", 1, 7, {3000, 100}, {200, 200}, {{"floating", true}, {"pinned", true}});
        QCOMPARE(at(3050, 150).address, QString("0x11"));
        // The special workspace shown over a monitor is over all of it.
        first["specialWorkspace"] = QJsonObject{{"id", -98}, {"name", "special:scratch"}};
        screens[0] = first;
        clients << window("0x12", 0, -98, {400, 200}, {1760, 1000});
        QCOMPARE(at(350, 350).address, QString("0xb"));
        QCOMPARE(at(450, 350).address, QString("0x12"));
    }
};

QTEST_GUILESS_MAIN(WindowManagementTests)
#include "windowmanagement_tests.moc"
