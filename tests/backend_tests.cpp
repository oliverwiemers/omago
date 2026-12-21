#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>
#include <memory>

#include "apps.h"
#include "backend.h"
#include "fakehyprland.h"
#include "hyprland.h"
#include "omarchymenu.h"
#include "paths.h"
#include "stores.h"
#include "support.h"

namespace {

const char *menu = "{\n"
                   "  \"system\": {\"icon\":\"x\",\"label\":\"System\"},\n"
                   "  \"system.lock\": {\"icon\":\"x\",\"label\":\"Lock\",\"action\":\"omarchy-system-lock\"},\n"
                   "  \"system.shutdown\": {\"icon\":\"x\",\"label\":\"Shutdown\",\"action\":\"omarchy-system shutdown\"},\n"
                   "  \"appearance\": {\"icon\":\"x\",\"label\":\"Appearance\"},\n"
                   "  \"appearance.theme\": {\"icon\":\"x\",\"label\":\"Theme\",\"action\":\"omarchy-shell shell summon "
                   "omarchy.image-picker '{\\\"source\\\":\\\"themes\\\"}'\"},\n"
                   "  \"appearance.apps\": {\"icon\":\"x\",\"label\":\"Apps\",\"provider\":\"apps\"},\n"
                   "  \"appearance.look\": {\"icon\":\"x\",\"label\":\"Look\",\"target\":\"appearance\"}\n"
                   "}\n";

// A desktop with three apps and a small menu, a Hyprland that knows a few
// made-up windows, and a platform that only writes down what would run.
struct Desk {
    QTemporaryDir dir;
    Support::FakePlatform platform;
    std::unique_ptr<FakeHyprland> fake;
    std::unique_ptr<Hyprland> hyprland;
    Paths paths;
    std::unique_ptr<AppSource> apps;
    std::unique_ptr<MenuSource> menuSource;
    std::unique_ptr<CommandStore> commands;
    std::unique_ptr<FrecencyStore> frecency;
    std::unique_ptr<Backend> backend;
    // Until a test lets go, the keyboard stays with Omago.
    QList<std::function<void()>> released;
    bool holdKeyboard = false;

    explicit Desk(const QJsonArray &clients = {}) {
        const QString applications = dir.path() + "/applications";
        Support::write(applications + "/folio.desktop", "[Desktop Entry]\nType=Application\nName=Folio\nExec=folio %U\n");
        Support::write(applications + "/btop.desktop", "[Desktop Entry]\nType=Application\nName=btop\nExec=btop\nTerminal=true\n");
        Support::write(applications + "/chromium.desktop",
                       "[Desktop Entry]\nType=Application\nName=Chromium\nExec=chromium %U\nStartupWMClass=chromium\n"
                       "Actions=new-private-window;\n\n[Desktop Action new-private-window]\nName=New Incognito Window\n"
                       "Exec=chromium --incognito\n");
        Support::write(dir.path() + "/omarchy/omarchy-menu.jsonc", menu);

        QDir().mkpath(dir.path() + "/hypr");
        fake = std::make_unique<FakeHyprland>(dir.path() + "/hypr");
        fake->answers["clients"] = QJsonDocument(clients).toJson(QJsonDocument::Compact);
        fake->answers["activeworkspace"] = "{\"id\":3,\"name\":\"3\"}";
        hyprland = std::make_unique<Hyprland>(dir.path() + "/hypr");

        paths = Paths::under(dir.path() + "/omago");
        apps = std::make_unique<AppSource>(QStringList{applications}, dir.path() + "/omarchy/launcher.hides");
        menuSource = std::make_unique<MenuSource>(
            MenuSource::Files{dir.path() + "/omarchy/omarchy-menu.jsonc", dir.path() + "/user.jsonc",
                              dir.path() + "/i18n", QString()},
            &platform);
        commands = std::make_unique<CommandStore>(paths.config);
        frecency = std::make_unique<FrecencyStore>(paths.data);
        backend = std::make_unique<Backend>(Backend::Sources{apps.get(), menuSource.get(), commands.get(), frecency.get()},
                                            &platform, hyprland.get(), dir.path() + "/runtime");
        backend->setKeyboardRelease([this](std::function<void()> then) {
            if (holdKeyboard)
                released << std::move(then);
            else
                then();
        });
        backend->rebuild();
    }

    // The dispatches Hyprland was sent, in order.
    QStringList dispatches() const {
        QStringList out;
        for (const QString &request : fake->received)
            if (request.startsWith("/dispatch "))
                out << request.mid(QStringLiteral("/dispatch ").size());
        return out;
    }
};

QJsonObject window(const QString &address, const QString &windowClass, const QString &workspace, int focus = 0) {
    return QJsonObject{{"address", address}, {"class", windowClass}, {"title", "Made up"},
                       {"workspace", QJsonObject{{"id", 1}, {"name", workspace}}}, {"mapped", true},
                       {"hidden", false}, {"focusHistoryID", focus}};
}

} // namespace

class BackendTests : public QObject {
    Q_OBJECT

private slots:
    void anAppWithoutAWindowIsLaunched() {
        Desk desk;
        const Outcome outcome = desk.backend->perform("app:folio", "open", "fo");
        QVERIFY(outcome.close);
        QTRY_COMPARE(desk.platform.lastStarted().program, QString("uwsm-app"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"--", "gtk-launch", "--", "folio.desktop"}));
        QVERIFY(desk.dispatches().isEmpty());
        // Learned what it was opened with.
        QCOMPARE(desk.frecency->items().value("app:folio").searchTerms.value(0).term, QString("fo"));
        QCOMPARE(desk.frecency->searchHistory(), QStringList{"fo"});
    }

    void aTerminalAppOpensInOmarchysTerminal() {
        Desk desk;
        desk.backend->perform("app:btop", "open", QString());
        QTRY_COMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-tui"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"btop"});
    }

    void anOpenWindowIsFocusedOnceTheKeyboardIsFree() {
        Desk desk({window("0xdeadbeef00", "chromium", "2", 1), window("0xdeadbeef01", "foot", "1", 0)});
        desk.holdKeyboard = true;
        QVERIFY(desk.backend->perform("app:chromium", "open", "ch").close);
        // Asked which windows there are, then waits for the keyboard.
        QTRY_COMPARE(desk.released.size(), 1);
        QVERIFY(desk.dispatches().isEmpty());
        desk.released.takeFirst()();
        QTRY_COMPARE(desk.dispatches().size(), 2);
        QCOMPARE(desk.dispatches(), (QStringList{"hl.dsp.focus({ window = \"address:0xdeadbeef00\" })",
                                                 "hl.dsp.window.alter_zorder({ mode = \"top\", window = \"address:0xdeadbeef00\" })"}));
        // Nothing new was started.
        QCOMPARE(desk.platform.started.size(), 0);
    }

    void anOlderHyprlandGetsTheClassicDispatchers() {
        Desk desk({window("0xdeadbeef00", "chromium", "2")});
        desk.fake->refused << "hl.dsp";
        desk.backend->perform("app:chromium", "open", QString());
        QTRY_COMPARE(desk.dispatches().size(), 4);
        QCOMPARE(desk.dispatches().at(1), QString("focuswindow address:0xdeadbeef00"));
        QCOMPARE(desk.dispatches().at(3), QString("alterzorder top,address:0xdeadbeef00"));
    }

    void aMinimizedWindowComesToTheWorkspaceInFront() {
        Desk desk({window("0xdeadbeef00", "chromium", "special:minimized")});
        desk.backend->perform("app:chromium", "open", QString());
        QTRY_COMPARE(desk.dispatches().size(), 3);
        QCOMPARE(desk.dispatches().at(0),
                 QString("hl.dsp.window.move({ workspace = \"3\", window = \"address:0xdeadbeef00\" })"));
        QVERIFY(desk.dispatches().at(1).startsWith("hl.dsp.focus("));
    }

    void shiftEnterOpensANewWindowEvenWithOneOpen() {
        Desk desk({window("0xdeadbeef00", "chromium", "2")});
        QVERIFY(desk.backend->perform("app:chromium", "open-new", QString()).close);
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"--", "gtk-launch", "--", "chromium.desktop"}));
        QTest::qWait(50);
        QVERIFY(desk.dispatches().isEmpty());
        // Something other than an app has no new window to open.
        QVERIFY(desk.backend->perform("omarchy:system.lock", "open-new", QString()).toast->failure);
    }

    void aDesktopActionRunsItsOwnCommand() {
        Desk desk;
        QVERIFY(desk.backend->perform("app:chromium#new-private-window", "open", "incognito").close);
        QCOMPARE(desk.platform.lastStarted().program, QString("uwsm-app"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"--", "chromium", "--incognito"}));
    }

    void aWebSearchGoesThroughAPrivatePage() {
        Desk desk;
        // Without its query it asks for one first.
        const Outcome ask = desk.backend->perform("builtin:google-search", "open", QString());
        QVERIFY(ask.push);
        QCOMPARE(ask.push->kind, QString("input"));
        QCOMPARE(ask.push->argument, QString("query"));
        QCOMPARE(desk.platform.started.size(), 0);

        const Outcome outcome = desk.backend->perform("builtin:google-search", "open", QString(), {{"query", "tide tables & more"}});
        QVERIFY(outcome.close);
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-launch-browser"));
        // What was typed is in no program's arguments, only in a page only
        // the user can read.
        QVERIFY(!call.arguments.join(' ').contains("tide"));
        const QString page = QUrl(call.arguments.value(0)).toLocalFile();
        QVERIFY(page.startsWith(desk.dir.path() + "/runtime/omago/"));
        QCOMPARE(QFileInfo(page).permissions() & 0x0077, QFileDevice::Permissions());
        QCOMPARE(QFileInfo(QFileInfo(page).absolutePath()).permissions() & 0x0077, QFileDevice::Permissions());
        QVERIFY(Support::read(page).contains("https://www.google.com/search?q=tide%20tables%20%26%20more"));
        // Gone after a minute.
        desk.platform.flush();
        QVERIFY(!QFileInfo::exists(page));
    }

    void aFallbackSearchesForTheQuery() {
        Desk desk;
        QVERIFY(desk.backend->perform("fallback:duckduckgo", "open", "secret words").close);
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-launch-browser"));
        QVERIFY(!call.arguments.join(' ').contains("secret"));
        QVERIFY(Support::read(QUrl(call.arguments.value(0)).toLocalFile()).contains("duckduckgo.com/?q=secret%20words"));
    }

    void shuttingDownAsksFirst() {
        Desk desk;
        const Outcome ask = desk.backend->perform("omarchy:system.shutdown", "open", QString());
        QVERIFY(ask.confirm);
        QVERIFY(ask.confirm->destructive);
        QVERIFY(!ask.close);
        QCOMPARE(desk.platform.started.size(), 0);
        QVERIFY(desk.backend->perform("omarchy:system.shutdown", "open", QString(), {}, true).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("bash"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"-lc", "omarchy-system shutdown"}));
        // Locking doesn't ask.
        QVERIFY(!desk.backend->perform("omarchy:system.lock", "open", QString()).confirm);
    }

    void aShellSummonGoesStraightToTheShell() {
        Desk desk;
        desk.backend->perform("omarchy:appearance.theme", "open", QString());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-shell"));
        QCOMPARE(desk.platform.lastStarted().arguments,
                 (QStringList{"shell", "summon", "omarchy.image-picker", "{\"source\":\"themes\"}"}));
    }

    void menusOpenInPlaceAndOmarchysOwnGoToItsMenu() {
        Desk desk;
        const Outcome system = desk.backend->perform("omarchy:system", "open", QString());
        QVERIFY(system.push);
        QCOMPARE(system.push->kind, QString("menu"));
        QCOMPARE(system.push->menuId, QString("system"));
        QCOMPARE(system.push->title, QString("System"));
        // A link opens what it points at.
        const Outcome link = desk.backend->perform("omarchy:appearance.look", "open", QString());
        QVERIFY(link.push);
        QCOMPARE(link.push->menuId, QString("appearance"));
        // A provider Omago doesn't fill is Omarchy's menu's to show.
        const Outcome apps = desk.backend->perform("omarchy:appearance.apps", "open", QString());
        QVERIFY(apps.close);
        QCOMPARE(desk.platform.lastStarted().arguments,
                 (QStringList{"shell", "summon", "omarchy.menu", "{\"menu\":\"appearance.apps\"}"}));
    }

    void openInOmarchyMenuGoesToWhereTheRowLives() {
        Desk desk;
        desk.backend->perform("omarchy:system.lock", "open-in-omarchy-menu", QString());
        QCOMPARE(desk.platform.lastStarted().arguments.value(3), QString("{\"menu\":\"system\"}"));
        desk.backend->perform("omarchy:appearance", "open-in-omarchy-menu", QString());
        QCOMPARE(desk.platform.lastStarted().arguments.value(3), QString("{\"menu\":\"appearance\"}"));
        desk.backend->perform("omarchy:appearance.look", "open-in-omarchy-menu", QString());
        QCOMPARE(desk.platform.lastStarted().arguments.value(3), QString("{\"menu\":\"appearance\"}"));
    }

    void copyingGoesThroughTheClipboardsInput() {
        Desk desk;
        const Outcome outcome = desk.backend->perform("app:folio", "copy-id", QString());
        QVERIFY(outcome.close);
        QCOMPARE(outcome.hud, QString("Copied to Clipboard"));
        QCOMPARE(desk.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(desk.platform.lastRan().arguments, QStringList());
        QCOMPARE(desk.platform.lastRan().input, QByteArray("folio.desktop"));
        desk.backend->perform("omarchy:system.lock", "copy-command", QString());
        QCOMPARE(desk.platform.lastRan().input, QByteArray("omarchy-system-lock"));
    }

    void showInFileManagerAsksItOverDBus() {
        Desk desk;
        QVERIFY(desk.backend->perform("app:folio", "show-in-file-manager", QString()).close);
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("dbus-send"));
        QVERIFY(call.arguments.contains("org.freedesktop.FileManager1.ShowItems"));
        QVERIFY(call.arguments.contains("array:string:file://" + desk.dir.path() + "/applications/folio.desktop"));
    }

    void theHudGoesToOmarchysOsd() {
        Desk desk;
        desk.backend->hud("Copied to Clipboard");
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-shell"));
        QCOMPARE(call.arguments.mid(0, 2), (QStringList{"osd", "show"}));
        const QJsonObject osd = QJsonDocument::fromJson(call.arguments.value(2).toUtf8()).object();
        QCOMPARE(osd.value("message").toString(), QString("Copied to Clipboard"));
    }

    void favoritesAliasesAndRankingAreKept() {
        Desk desk;
        QCOMPARE(desk.backend->perform("app:folio", "favorite-add", QString()).toast->title, QString("Added to Favorites"));
        desk.backend->perform("app:btop", "favorite-add", QString());
        QCOMPARE(desk.commands->settings("app:folio").favoriteOrder, std::optional<int>(0));
        QCOMPARE(desk.commands->settings("app:btop").favoriteOrder, std::optional<int>(1));
        desk.backend->perform("app:btop", "favorite-up", QString());
        QCOMPARE(desk.commands->settings("app:btop").favoriteOrder, std::optional<int>(0));
        desk.backend->perform("app:btop", "favorite-remove", QString());
        QVERIFY(!desk.commands->settings("app:btop").favoriteOrder);

        const Outcome alias = desk.backend->perform("app:folio", "set-alias", QString());
        QVERIFY(alias.push);
        QCOMPARE(alias.push->purpose, QString("alias"));
        QCOMPARE(desk.backend->saveAlias("app:folio", " FM ").toast->title, QString("Alias saved"));
        QCOMPARE(desk.commands->settings("app:folio").alias, QString("fm"));
        desk.backend->perform("app:folio", "remove-alias", QString());
        QCOMPARE(desk.commands->settings("app:folio").alias, QString());

        desk.backend->perform("app:folio", "open", "fol");
        QVERIFY(desk.frecency->items().contains("app:folio"));
        QCOMPARE(desk.backend->perform("app:folio", "reset-ranking", QString()).toast->title, QString("Ranking reset"));
        QVERIFY(!desk.frecency->items().contains("app:folio"));
    }

    void disablingCanBeUndone() {
        Desk desk;
        const Outcome outcome = desk.backend->perform("app:btop", "disable", QString());
        QVERIFY(outcome.toast);
        QCOMPARE(outcome.toast->title, QString("btop disabled"));
        QVERIFY(!desk.commands->settings("app:btop").enabled);
        const QList<RootSearch::Section> sections = desk.backend->sections(View(), "btop", "all");
        for (const RootSearch::Section &section : sections)
            for (const RootSearch::Candidate &row : section.rows)
                QVERIFY(row.id != "app:btop");
        QCOMPARE(outcome.toast->actions.size(), 1);
        QCOMPARE(outcome.toast->actions.constFirst().title, QString("Undo"));
        outcome.toast->actions.constFirst().run();
        QVERIFY(desk.commands->settings("app:btop").enabled);
    }

    void aFailureSaysWhatAndCanBeCopied() {
        Desk desk;
        const Outcome outcome = desk.backend->perform("app:nothing", "open", QString());
        QVERIFY(outcome.toast);
        QVERIFY(outcome.toast->failure);
        QCOMPARE(outcome.toast->actions.size(), 1);
        QCOMPARE(outcome.toast->actions.constFirst().id, QString("copy-error"));
        QCOMPARE(outcome.toast->actions.constFirst().copy, QString("Unknown command app:nothing"));
    }

    void aNewAppIsFoundWithoutARestart() {
        Desk desk;
        QSignalSpy changed(desk.backend.get(), &Backend::changed);
        Support::write(desk.dir.path() + "/applications/mpv.desktop", "[Desktop Entry]\nType=Application\nName=mpv\nExec=mpv\n");
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0 && desk.backend->candidate("app:mpv"), 3000);
    }
};

QTEST_GUILESS_MAIN(BackendTests)
#include "backend_tests.moc"
