#include <QCryptographicHash>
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
#include <unistd.h>
#include <memory>

#include "apps.h"
#include "backend.h"
#include "bookmarks.h"
#include "deeplink.h"
#include "demo.h"
#include "clipboardstore.h"
#include "emojistore.h"
#include "exchangerates.h"
#include "fakehyprland.h"
#include "hyprland.h"
#include "media.h"
#include "omarchymenu.h"
#include "paths.h"
#include "scriptsource.h"
#include "quicklinks.h"
#include "snippets.h"
#include "terminal.h"
#include "stores.h"
#include "files.h"
#include "support.h"
#include "themes.h"
#include "windowmanager.h"

namespace {

const char *menu = "{\n"
                   "  \"system\": {\"icon\":\"x\",\"label\":\"System\"},\n"
                   "  \"system.lock\": {\"icon\":\"x\",\"label\":\"Lock\",\"action\":\"omarchy-system-lock\"},\n"
                   "  \"system.shutdown\": {\"icon\":\"x\",\"label\":\"Shutdown\",\"action\":\"omarchy-system shutdown\"},\n"
                   "  \"appearance\": {\"icon\":\"x\",\"label\":\"Appearance\"},\n"
                   "  \"appearance.theme\": {\"icon\":\"x\",\"label\":\"Theme\",\"action\":\"omarchy-shell shell summon "
                   "omarchy.image-picker '{\\\"source\\\":\\\"themes\\\"}'\"},\n"
                   "  \"appearance.background\": {\"icon\":\"x\",\"label\":\"Background\",\"action\":\"omarchy-shell shell summon "
                   "omarchy.image-picker '{\\\"source\\\":\\\"backgrounds\\\"}'\"},\n"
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
    std::unique_ptr<CalculatorStore> calculator;
    std::unique_ptr<ExchangeRates> rates;
    std::unique_ptr<WindowManager> windows;
    std::unique_ptr<ThemeSource> themes;
    std::unique_ptr<ClipboardStore> clipboard;
    std::unique_ptr<EmojiStore> emoji;
    std::unique_ptr<ScriptSource> scripts;
    std::unique_ptr<SnippetSource> snippets;
    std::unique_ptr<QuicklinkStore> quicklinks;
    std::unique_ptr<BookmarkSource> bookmarks;
    std::unique_ptr<FileIndex> files;
    std::unique_ptr<Thumbnailer> thumbnails;
    std::unique_ptr<MediaPlayers> media = std::make_unique<MediaPlayers>();
    std::unique_ptr<Backend> backend;
    // Until a test lets go, the keyboard stays with Omago.
    QList<std::function<void()>> released;
    bool holdKeyboard = false;

    explicit Desk(const QJsonArray &clients = {}) {
        const QString applications = dir.path() + "/applications";
        Support::write(applications + "/folio.desktop",
                       "[Desktop Entry]\nType=Application\nName=Folio\nExec=folio %U\nMimeType=inode/directory;\n");
        Support::write(applications + "/papers.desktop",
                       "[Desktop Entry]\nType=Application\nName=Papers\nGenericName=Document Viewer\nExec=papers %U\n"
                       "MimeType=application/pdf;\n");
        Support::write(applications + "/zathura.desktop",
                       "[Desktop Entry]\nType=Application\nName=Zathura\nExec=zathura %f\nMimeType=application/pdf;\n");
        Support::write(dir.path() + "/mimeapps.list", "[Default Applications]\napplication/pdf=zathura.desktop;papers.desktop;\n");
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
        calculator = std::make_unique<CalculatorStore>(paths.data);
        rates = std::make_unique<ExchangeRates>(&platform, paths.cache);
        windows = std::make_unique<WindowManager>(hyprland.get(), dir.path() + "/workspaces");
        Support::write(dir.path() + "/theme.name", "nord\n");
        platform.answers["omarchy-theme-switcher"] = {0, "/p/nord.png\t/p/nord.png\n/p/gruvbox.png\t/p/gruvbox.png\n", {}};
        themes = std::make_unique<ThemeSource>(&platform, dir.path() + "/theme.name");
        clipboard = std::make_unique<ClipboardStore>(paths.data);
        emoji = std::make_unique<EmojiStore>(paths.data, Support::emojiKeywords(dir.path()));
        scripts = std::make_unique<ScriptSource>(paths.scripts());
        snippets = std::make_unique<SnippetSource>(paths.snippets());
        quicklinks = std::make_unique<QuicklinkStore>(paths.config);
        bookmarks = std::make_unique<BookmarkSource>(dir.path() + "/home", dir.path() + "/home/.config",
                                                     dir.path() + "/runtime/omago", paths.cache + "/favicons");
        QDir().mkpath(dir.path() + "/home");
        files = std::make_unique<FileIndex>(dir.path() + "/home", paths.cache + "/files.idx",
                                            dir.path() + "/home/.local/share/recently-used.xbel");
        thumbnails = std::make_unique<Thumbnailer>(paths.cache);
        thumbnails->setProgramPath(dir.path() + "/bin");
        backend = std::make_unique<Backend>(Backend::Sources{apps.get(), menuSource.get(), commands.get(), frecency.get(),
                                                             calculator.get(), rates.get(), windows.get(), themes.get(),
                                                             clipboard.get(), emoji.get(), scripts.get(), snippets.get(), quicklinks.get(),
                                                             bookmarks.get(), files.get(), thumbnails.get(),
                                                             media.get()},
                                            &platform, hyprland.get(), dir.path() + "/runtime");
        backend->setMimeapps(dir.path() + "/mimeapps.list");
        backend->setKeyboardRelease([this](std::function<void()> then) {
            if (holdKeyboard)
                released << std::move(then);
            else
                then();
        });
        backend->rebuild();
    }

    // A script command in the scripts folder, found at once; its id.
    QString addScript(const QString &name, const QByteArray &text) {
        const QString path = paths.scripts() + "/" + name;
        Support::write(path, text);
        Support::makeExecutable(path);
        scripts->rescan();
        backend->rebuild();
        return Scripts::Prefix + path;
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

const QByteArray ecb = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><gesmes:Envelope "
                       "xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
                       "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\"><Cube><Cube time=\"2026-12-21\">"
                       "<Cube currency=\"USD\" rate=\"1.25\"/></Cube></Cube></gesmes:Envelope>";

QStringList sectionIds(const QList<RootSearch::Section> &sections) {
    QStringList out;
    for (const RootSearch::Section &section : sections)
        out << section.id;
    return out;
}

ClipboardHistory::Observation copied(const QString &text) {
    ClipboardHistory::Observation o;
    o.type = "text";
    o.text = text;
    o.mime = text.startsWith("file://") ? "text/uri-list" : "text/plain";
    o.hash = QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Md5).toHex());
    o.bytes = text.toUtf8().size();
    return o;
}

// The request body in the config curl was given on its input.
QJsonObject sentBody(const QByteArray &config) {
    QString data = QString::fromUtf8(config).section("data-binary = \"", 1).section('\n', 0, 0);
    data.chop(1);
    data.replace("\\\"", "\"").replace("\\\\", "\\");
    return QJsonDocument::fromJson(data.toUtf8()).object();
}

// What the last message of that request says.
QString lastSent(const QByteArray &config) {
    const QJsonArray messages = sentBody(config).value("messages").toArray();
    return messages.at(messages.size() - 1).toObject().value("content").toString();
}

QStringList runsOf(const Support::FakePlatform &platform, const QString &program) {
    QStringList out;
    for (const auto &call : platform.ran)
        if (call.program == program)
            out << (call.arguments.join(' ') + "|" + QString::fromUtf8(call.input));
    return out;
}

QJsonObject window(const QString &address, const QString &windowClass, const QString &workspace, int focus = 0) {
    return QJsonObject{{"address", address}, {"class", windowClass}, {"title", "Made up"},
                       {"workspace", QJsonObject{{"id", workspace.startsWith("special:") ? -98 : workspace.toInt()},
                                                 {"name", workspace}}},
                       {"mapped", true},
                       {"hidden", false}, {"focusHistoryID", focus}};
}

} // namespace

class BackendTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates)); }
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

    void quicklinksOpenTheirWayWithWhatWasTypedKeptOutOfArguments() {
        Desk desk;
        Quicklinks::Link notes;
        notes.name = "Docs";
        notes.link = "https://doc.example/{argument name=\"Topic\"}?lang={argument name=\"Lang\" default=\"en\"}";
        notes.openWith = "webapp";
        QVERIFY(desk.quicklinks->add(notes));
        Quicklinks::Link hey;
        hey.name = "HEY";
        hey.link = "https://app.hey.com";
        desk.quicklinks->add(hey);
        Quicklinks::Link vault;
        vault.name = "Vault";
        vault.link = "obsidian://open?vault=notes";
        desk.quicklinks->add(vault);
        QTRY_VERIFY(desk.backend->candidate("quicklink:docs"));
        QCOMPARE(desk.backend->candidate("quicklink:docs")->arguments.size(), 2);
        QCOMPARE(desk.backend->actions("quicklink:docs").value(0).title, QString("Open as Web App"));

        // Typed arguments go through a private page, never into arguments.
        QVERIFY(desk.backend->perform("quicklink:docs", "open", "docs", {{"Topic", "secret topic"}}).close);
        Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-launch-webapp"));
        QVERIFY(!call.arguments.join(' ').contains("secret"));
        QVERIFY(Support::read(QUrl(call.arguments.value(0)).toLocalFile()).contains("https://doc.example/secret%20topic?lang=en"));
        // Another way from the panel.
        desk.backend->perform("quicklink:docs", "open-private", "docs", {{"Topic", "x"}});
        QCOMPARE(desk.platform.lastStarted().arguments.value(0), QString("--private"));

        // A link with nothing of the user's opens as it is.
        desk.backend->perform("quicklink:hey", "open", QString());
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"https://app.hey.com"}));
        desk.backend->perform("quicklink:vault", "open", QString());
        QCOMPARE(desk.platform.lastStarted().program, QString("xdg-open"));
        QCOMPARE(desk.backend->perform("quicklink:hey", "copy", QString()).hud, QString("Copied to Clipboard"));
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(0), QString("|https://app.hey.com"));

        // Google and DuckDuckGo are the fallbacks until another is chosen,
        // then Ask AI, and Text Actions on what was typed last.
        View root;
        QCOMPARE(desk.backend->sections(root, "tide", "all").constLast().rows.size(), 4);
        QCOMPARE(desk.backend->sections(root, "tide", "all").constLast().rows.value(0).id, QString("fallback:google"));
        QCOMPARE(desk.backend->sections(root, "tide", "all").constLast().rows.value(2).id, QString("ai:new"));
        QCOMPARE(desk.backend->sections(root, "tide", "all").constLast().rows.constLast().id, Backend::TypedTextId);
        QVERIFY(desk.backend->perform("quicklink:hey", "use-as-fallback", QString()).toast);
        QTRY_COMPARE(desk.backend->sections(root, "tide", "all").constLast().rows.size(), 5);
        QVERIFY(desk.backend->perform("quicklink:google", "remove-fallback", QString()).toast);
        QTRY_COMPARE(desk.backend->sections(root, "tide", "all").constLast().rows.value(0).id, QString("fallback:duckduckgo"));

        // Deleting asks first.
        QVERIFY(desk.backend->perform("quicklink:vault", "delete-quicklink", QString()).confirm);
        desk.backend->perform("quicklink:vault", "delete-quicklink", QString(), {}, true);
        QTRY_VERIFY(!desk.backend->candidate("quicklink:vault"));

        // Create Quicklink: name, link and how it opens, in pills.
        QCOMPARE(desk.backend->candidate("builtin:create-quicklink")->arguments.value(2).type, QString("dropdown"));
        QCOMPARE(desk.backend->perform("builtin:create-quicklink", "open", QString(),
                                       {{"name", "Omarchy"}, {"link", "omarchy.org"}, {"openWith", "private"}})
                     .hud,
                 QString("Quicklink saved"));
        QTRY_VERIFY(desk.backend->candidate("quicklink:omarchy"));
        QCOMPARE(desk.quicklinks->link("omarchy")->link, QString("https://omarchy.org"));
        QCOMPARE(desk.quicklinks->link("omarchy")->openWith, QString("private"));
    }

    void bookmarksAreFoundAndOpenThroughAPrivatePage() {
        Desk desk;
        Demo::writeChromium(desk.dir.path() + "/home/.config/chromium/Default",
                            {{"Team Calendar", "https://calendar.example.org/team?token=s3cret", {"Work"},
                              Demo::siteIcon(Qt::blue)},
                             {"GitHub Home", "https://github.com/", {}, Demo::siteIcon(Qt::black)}});
        desk.backend->refresh();
        desk.bookmarks->wait();
        desk.backend->rebuild();

        // In the root search while typing, below what matches as well.
        const QList<RootSearch::Section> found = desk.backend->sections(View{}, "team calendar", "all");
        const RootSearch::Candidate row = found.value(0).rows.value(0);
        QCOMPARE(row.kind, QString("bookmark"));
        QCOMPARE(row.title, QString("Team Calendar"));
        QCOMPARE(row.icon, desk.paths.cache + "/favicons/calendar.example.org.png");
        QVERIFY(desk.backend->sections(View{}, QString(), "all").size() > 0);
        for (const RootSearch::Section &section : desk.backend->sections(View{}, QString(), "all"))
            for (const RootSearch::Candidate &c : section.rows)
                QVERIFY(c.kind != "bookmark");
        // A quicklink to a site the browser keeps an icon for shows it.
        QCOMPARE(desk.backend->candidate("quicklink:github")->icon, desk.paths.cache + "/favicons/github.com.png");

        // Search Bookmarks lists them all, by title.
        View view;
        view.kind = "bookmarks";
        const QList<RootSearch::Section> listed = desk.backend->sections(view, QString(), "all");
        QCOMPARE(listed.value(0).rows.size(), 2);
        QCOMPARE(listed.value(0).rows.value(0).title, QString("GitHub Home"));

        // Its link may hold what only the user should see: it reaches the
        // browser through a private page, never in its arguments.
        QVERIFY(desk.backend->perform(row.id, "open", "team calendar").close);
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-launch-browser"));
        QVERIFY(!call.arguments.join(' ').contains("s3cret"));
        QVERIFY(Support::read(QUrl(call.arguments.value(0)).toLocalFile()).contains("token=s3cret"));
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-browser"));
        desk.backend->perform(row.id, "open-private", QString());
        QCOMPARE(desk.platform.lastStarted().arguments.value(0), QString("--private"));
        // Opened, it ranks higher next time.
        QVERIFY(desk.backend->candidate(row.id)->frecency > 1);

        // Turned off in config.toml, they are gone.
        Config config;
        config.bookmarks = false;
        desk.backend->setConfig(config);
        desk.bookmarks->wait();
        desk.backend->rebuild();
        QVERIFY(!desk.backend->candidate(row.id));
    }

    void favoritesAndAliasesWorkOnSnippetsAndQuicklinksToo() {
        Desk desk;
        QCOMPARE(desk.backend->perform("quicklink:github", "favorite-add", QString()).toast->title,
                 QString("Added to Favorites"));
        QCOMPARE(desk.commands->settings("quicklink:github").favoriteOrder, std::optional<int>(0));
        QVERIFY(desk.backend->perform("quicklink:github", "set-alias", QString()).push);
        QCOMPARE(desk.backend->perform("quicklink:github", "disable", QString()).toast->title, QString("GitHub disabled"));
        QVERIFY(!desk.commands->settings("quicklink:github").enabled);
    }

    void aTypedUrlIsListedFirstAndOpensPrivately() {
        Desk desk;
        const QList<RootSearch::Section> sections = desk.backend->sections(View{}, "omarchy.org/manual", "all");
        QCOMPARE(sections.value(0).id, QString("link"));
        QCOMPARE(sections.value(0).rows.value(0).id, Quicklinks::UrlId);
        QCOMPARE(sections.value(0).rows.value(0).url, QString("https://omarchy.org/manual"));
        QVERIFY(desk.backend->sections(View{}, "README.md", "all").value(0).id != "link");
        QVERIFY(desk.backend->perform(Quicklinks::UrlId, "open", "omarchy.org/manual").close);
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-launch-browser"));
        QVERIFY(!call.arguments.join(' ').contains("manual"));
        QVERIFY(Support::read(QUrl(call.arguments.value(0)).toLocalFile()).contains("https://omarchy.org/manual"));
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
        desk.backend->perform("omarchy:appearance.background", "open", QString());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-shell"));
        QCOMPARE(desk.platform.lastStarted().arguments,
                 (QStringList{"shell", "summon", "omarchy.image-picker", "{\"source\":\"backgrounds\"}"}));
        // Omarchy's theme row is Switch Theme's now.
        QVERIFY(!desk.backend->candidate("omarchy:appearance.theme"));
        QVERIFY(desk.backend->candidate("builtin:switch-theme"));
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
        // Over the shell's socket…
        desk.backend->hud("Copied to Clipboard");
        QCOMPARE(desk.platform.shellCalls.value(0).mid(0, 2), (QStringList{"osd", "show"}));
        QCOMPARE(desk.platform.lastOsd(), QString("Copied to Clipboard"));
        QVERIFY(!desk.platform.used("omarchy-shell"));
        // …or, without one, through omarchy-shell.
        desk.platform.shellSocket = false;
        desk.backend->hud("Copied to Clipboard");
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-shell"));
        QCOMPARE(call.arguments.mid(0, 2), (QStringList{"osd", "show"}));
        const QJsonObject osd = QJsonDocument::fromJson(call.arguments.value(2).toUtf8()).object();
        QCOMPARE(osd.value("message").toString(), QString("Copied to Clipboard"));
    }

    void windowCommandsAreSearchableAndRunOnTheWindowInFront() {
        Desk desk;
        desk.fake->answers["monitors"] = "[{\"id\":0,\"name\":\"DP-1\",\"x\":0,\"y\":0,\"width\":2560,\"height\":1440,"
                                         "\"scale\":1,\"transform\":0,\"reserved\":[0,40,0,0],\"focused\":true}]";
        desk.fake->answers["activewindow"] = "{\"address\":\"0xabc\",\"at\":[100,140],\"size\":[800,600],"
                                             "\"floating\":true,\"fullscreen\":0,\"monitor\":0}";
        // Searching only: 67 of them would bury the empty root.
        const auto empty = desk.backend->sections(View(), QString(), "all");
        for (const RootSearch::Section &section : empty)
            for (const RootSearch::Candidate &c : section.rows)
                QVERIFY2(!c.id.startsWith(RootSearch::WindowCommandPrefix), qPrintable(c.id));
        const auto found = desk.backend->sections(View(), "left half", "all");
        QVERIFY(!found.isEmpty());
        QCOMPARE(found.value(0).rows.value(0).id, QString("builtin:window-management.leftHalf"));

        QVERIFY(desk.backend->perform("builtin:window-management.leftHalf", "open", "left half").close);
        QTRY_COMPARE(desk.dispatches().size(), 2);
        QCOMPARE(desk.dispatches().value(0), QString("hl.dsp.window.resize({ x = 1280, y = 1400, window = \"address:0xabc\" })"));
        QCOMPARE(desk.frecency->items().value("builtin:window-management.leftHalf").searchTerms.value(0).term, QString("left half"));
    }

    void aWindowCommandThatFailsSaysSoInTheOsd() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{}";
        QString error;
        bool finished = false;
        desk.backend->runWindowCommand("leftHalf", [&](const QString &e) {
            error = e;
            finished = true;
        });
        QTRY_VERIFY(finished);
        QCOMPARE(error, QString("No focused window"));
        QCOMPARE(desk.platform.lastOsd(), QString("No focused window"));
        QCOMPARE(desk.platform.lastOsdShown().value("icon").toString(), QString(QChar(0xf071)));
        QVERIFY(desk.dispatches().isEmpty());
    }

    void switchWindowsListsEveryWindowWithItsActions() {
        QJsonObject foot = window("0xdeadbeef03", "foot", "special:minimized", 0);
        foot["title"] = "~/tide-tables";
        QJsonObject chromium = window("0xdeadbeef01", "chromium", "1", 1);
        chromium["at"] = QJsonArray{0, 0};
        chromium["size"] = QJsonArray{1280, 1440};
        chromium["monitor"] = 0;
        Desk desk(QJsonArray{chromium, foot});
        desk.fake->answers["monitors"] = "[{\"id\":0,\"name\":\"DP-1\",\"x\":0,\"y\":0,\"width\":2560,\"height\":1440,"
                                         "\"scale\":1,\"transform\":0,\"reserved\":[0,0,0,0],\"focused\":true}]";
        const Outcome opened = desk.backend->perform("builtin:switch-windows", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("windows"));
        QTRY_COMPARE(desk.windows->clients().size(), 2);

        const auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sections.size(), 1);
        const QList<RootSearch::Candidate> rows = sections[0].rows;
        // Most recently focused first, with the app found by its class.
        QCOMPARE(rows.value(0).id, QString("window:0xdeadbeef03"));
        QCOMPARE(rows.value(0).typeLabel, QString("Minimized"));
        QCOMPARE(rows.value(1).subtitle, QString("Chromium"));
        QCOMPARE(rows.value(1).typeLabel, QString("Workspace 1"));
        QCOMPARE(desk.backend->sections(*opened.push, "chrom", "all").value(0).rows.size(), 1);

        const QList<RootSearch::Action> actions = desk.backend->actions("window:0xdeadbeef01");
        QCOMPARE(actions.value(0).title, QString("Switch to Window"));
        QCOMPARE(actions.value(1).id, QString("close-window"));
        // Omago's own commands, then the workspaces, then omacast's layouts.
        QCOMPARE(actions.value(2).id, QString("window:nextMonitor"));
        QCOMPARE(actions.value(7).title, QString("Move to Workspace 1"));
        QCOMPARE(actions.value(17).id, QString("window:maximize"));
        QVERIFY(std::any_of(actions.begin(), actions.end(), [](const RootSearch::Action &a) { return a.id == "window:leftHalf"; }));
        QCOMPARE(actions.size(), 2 + 5 + 10 + 52);

        // Switching brings a minimized window to the workspace in front.
        QVERIFY(desk.backend->perform("window:0xdeadbeef03", "open", QString()).close);
        QTRY_COMPARE(desk.dispatches().size(), 3);
        QCOMPARE(desk.dispatches().value(0),
                 QString("hl.dsp.window.move({ workspace = \"3\", window = \"address:0xdeadbeef03\" })"));

        // Closing stays in the list; Hyprland's event takes the row away.
        const Outcome closing = desk.backend->perform("window:0xdeadbeef01", "close-window", QString());
        QVERIFY(!closing.close);
        QVERIFY(closing.toast);
        QTRY_VERIFY(desk.dispatches().contains("hl.dsp.window.close({ window = \"address:0xdeadbeef01\" })"));

        // A layout places that window, then brings it to the front.
        desk.fake->received.clear();
        QVERIFY(desk.backend->perform("window:0xdeadbeef01", "window:maximize", QString()).close);
        QTRY_VERIFY(desk.dispatches().contains("hl.dsp.focus({ window = \"address:0xdeadbeef01\" })"));
        QCOMPARE(desk.dispatches().value(0), QString("hl.dsp.window.float({ action = \"on\", window = \"address:0xdeadbeef01\" })"));
    }

    void switchWindowsNumbersWorkspacesAsOmarchysBarDoes() {
        QJsonObject foot = window("0xdeadbeef03", "foot", "13", 0);
        QJsonObject chromium = window("0xdeadbeef01", "chromium", "1", 1);
        Desk desk(QJsonArray{foot, chromium});
        const View view = *desk.backend->perform("builtin:switch-windows", "open", QString()).push;
        QTRY_COMPARE(desk.windows->clients().size(), 2);
        // Without Omarchy's blocks, the workspace as Hyprland names it.
        QCOMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.value(0).typeLabel, QString("Workspace 13"));

        // With them, each monitor's block of ten counts from 1.
        QFile blocks(desk.dir.path() + "/workspaces");
        QVERIFY(blocks.open(QIODevice::WriteOnly));
        blocks.write("0\tDP-1\tdp\n1\tHDMI-A-1\thdmi\n");
        blocks.close();
        desk.windows->refreshClients();
        QCOMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.value(0).typeLabel, QString("Workspace 3"));
        QCOMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.value(1).typeLabel, QString("Workspace 1"));
    }

    void aTextViewOffersWhatFitsItsText() {
        Desk desk;
        View view = Backend::textView("{\"b\": 1, \"a\": [2, 3]}", true);
        QCOMPARE(view.kind, QString("text"));
        QCOMPARE(view.subjectKind, QString("text"));
        desk.backend->setSubject(view);
        auto sections = desk.backend->sections(view, QString(), "all");
        // JSON is formatted first; the cases and codings follow, then what
        // AI can do with it, then the searches.
        QCOMPARE(sectionIds(sections), (QStringList{"suggestions", "transform", "ai", "search"}));
        QCOMPARE(sections[0].rows.value(0).id, QString("text:json"));
        QCOMPARE(sections[0].rows.value(0).subtitle, QString("{ \"a\": [ 2, 3 ], \"b\": 1 }"));
        QStringList transforms;
        for (const RootSearch::Candidate &c : sections[1].rows)
            transforms << c.id;
        QVERIFY(transforms.contains("text:json-minify"));
        QVERIFY(transforms.contains("text:sha256"));
        QVERIFY(!transforms.contains("text:base64-decode"));
        QCOMPARE(sections[2].rows.value(0).id, QString("text:ai:fix-spelling"));
        QCOMPARE(sections[3].rows.value(0).id, QString("text:save-snippet"));
        QCOMPARE(sections[3].rows.value(1).id, QString("text:daily-note"));
        QVERIFY(sections[3].rows.value(2).id.startsWith("text:search:"));

        // A query narrows the rows to one ranked list.
        sections = desk.backend->sections(view, "minify", "all");
        QCOMPARE(sectionIds(sections), QStringList{"results"});
        QCOMPARE(sections[0].rows.value(0).id, QString("text:json-minify"));

        // The pane shows what the row makes of the text.
        const auto detail = desk.backend->clipboardDetail("text:json-minify");
        QVERIFY(detail);
        QCOMPARE(detail->text, QString("{\"a\":[2,3],\"b\":1}"));
        QCOMPARE(detail->info.value(0).second, QString("17"));

        // A link opens, and files open or show.
        View link = Backend::textView("https://omarchy.org/manual", true);
        desk.backend->setSubject(link);
        QCOMPARE(desk.backend->sections(link, QString(), "all").value(0).rows.value(0).id, QString("text:open-link"));
        View files = Backend::textView("file:///home/ada/notes.md\nfile:///home/ada/todo.md", true);
        QCOMPARE(files.subjectKind, QString("files"));
        desk.backend->setSubject(files);
        sections = desk.backend->sections(files, QString(), "all");
        QCOMPARE(sectionIds(sections), QStringList{"suggestions"});
        QCOMPARE(sections[0].rows.value(0).title, QString("Open 2 Files"));
        QCOMPARE(desk.backend->clipboardDetail("text:copy-paths")->text, QString("/home/ada/notes.md\n/home/ada/todo.md"));

        // Another view lists none of it.
        desk.backend->setSubject(View());
        QVERIFY(!desk.backend->candidate("text:upper"));
    }

    void aTransformReplacesTheSelectionOrIsCopied() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{\"class\":\"chromium\"}";
        const View view = Backend::textView("hello world", true);
        desk.backend->setSubject(view);
        const QList<RootSearch::Action> actions = desk.backend->actions("text:upper");
        QCOMPARE(actions.value(0).id, QString("paste"));
        QCOMPARE(actions.value(0).title, QString("Replace Selection"));
        QCOMPARE(actions.value(0).shortcut, QString("↵"));
        QCOMPARE(actions.value(1).id, QString("copy"));
        QCOMPARE(actions.value(2).shortcut, QString("Tab"));

        Outcome done = desk.backend->perform("text:upper", "paste", QString());
        QVERIFY(done.close);
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(0), QString("|HELLO WORLD"));
        QTRY_COMPARE(desk.platform.lastStarted().program, QString("wtype"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"-M", "shift", "-k", "Insert", "-m", "shift"}));

        done = desk.backend->perform("text:snake", "copy", QString());
        QCOMPARE(done.hud, QString("Copied to Clipboard"));
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(1), QString("|hello_world"));

        // Tab goes on with the result, still for the selection.
        const Outcome next = desk.backend->perform("text:title", "text-actions", QString());
        QVERIFY(next.push);
        QCOMPARE(next.push->subject, QString("Hello World"));
        QVERIFY(next.push->fromSelection);

        // Text that isn't the selection pastes where the keyboard goes.
        desk.backend->setSubject(Backend::textView("hello world", false));
        QCOMPARE(desk.backend->actions("text:upper").value(0).title, QString("Paste to Active App"));
        QCOMPARE(desk.backend->actions("text:count").value(0).id, QString("copy"));

        // A web search searches for the text.
        QVERIFY(desk.backend->perform("text:search:fallback:google", "open", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-browser"));
        QFile page(QUrl(desk.platform.lastStarted().arguments.value(0)).toLocalFile());
        QVERIFY(page.open(QIODevice::ReadOnly));
        QVERIFY(page.readAll().contains("q=hello%20world"));

        // Save as Snippet opens the form with the text in it.
        const Outcome form = desk.backend->perform("text:save-snippet", "open", QString());
        QVERIFY(form.push);
        QCOMPARE(form.push->kind, QString("snippet-form"));
        QCOMPARE(form.push->fields.value("text"), QString("hello world"));
    }

    void anyTextOpensTheTextView() {
        Desk desk;
        // What was typed, as the last fallback.
        const auto root = desk.backend->sections(View(), "some typed text", "all");
        QCOMPARE(root.constLast().id, QString("fallback-commands"));
        QCOMPARE(root.constLast().rows.constLast().id, Backend::TypedTextId);
        Outcome opened = desk.backend->perform(Backend::TypedTextId, "open", "some typed text");
        QVERIFY(opened.push);
        QCOMPARE(opened.push->subject, QString("some typed text"));
        QVERIFY(!opened.push->fromSelection);

        // A copy in Clipboard History, on Tab.
        desk.backend->recordClipboard(copied("copied text"));
        QTRY_COMPARE(desk.clipboard->entries().size(), 1);
        const QString entry = RootSearch::ClipboardPrefix + desk.clipboard->entries()[0].id;
        bool offered = false;
        for (const RootSearch::Action &action : desk.backend->actions(entry))
            offered = offered || (action.id == "text-actions" && action.shortcut == "Tab");
        QVERIFY(offered);
        opened = desk.backend->perform(entry, "text-actions", QString());
        QCOMPARE(opened.push->subject, QString("copied text"));

        // The selection and the clipboard, from the root, once read.
        QSignalSpy ready(desk.backend.get(), &Backend::subjectReady);
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program != "wl-paste")
                return std::nullopt;
            if (call.arguments.contains("--list-types"))
                return Support::FakePlatform::Answer{0, "text/plain;charset=utf-8\n", {}};
            return Support::FakePlatform::Answer{0, call.arguments.contains("--primary") ? "selected" : "on the clipboard", {}};
        };
        desk.backend->perform("builtin:selection-actions", "open", QString());
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready[0][0].value<View>().subject, QString("selected"));
        QVERIFY(ready[0][0].value<View>().fromSelection);
        desk.backend->perform("builtin:clipboard-text-actions", "open", QString());
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(ready[1][0].value<View>().subject, QString("on the clipboard"));
        QVERIFY(!ready[1][0].value<View>().fromSelection);
    }

    void aQueryNamingALanguageIsTranslatedAfterAPause() {
        Desk desk;
        // Google's answer, as the demo makes it up.
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "curl")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return std::nullopt;
        };
        View root;
        auto curls = [&desk] {
            QList<Support::FakePlatform::Call> calls;
            for (const auto &call : desk.platform.ran)
                if (call.program == "curl")
                    calls << call;
            return calls;
        };
        // The card is there at once, the request only after a pause.
        desk.backend->prepareTranslation(root, "hello in german");
        auto sections = desk.backend->sections(root, "hello in german", "all");
        QCOMPARE(sections.value(0).id, QString("translation"));
        QCOMPARE(sections[0].rows.value(0).id, Backend::TranslationId);
        QCOMPARE(sections[0].rows.value(0).title, QString("…"));
        QCOMPARE(sections[0].rows.value(0).answerCaption, QString("German"));
        QVERIFY(curls().isEmpty());
        QSignalSpy changed(desk.backend.get(), &Backend::changed);
        QTRY_COMPARE(curls().size(), 1);
        QVERIFY(!changed.isEmpty());
        // The text goes in the body, never in the address or the arguments.
        const auto asked = curls().value(0);
        QCOMPARE(asked.input, QByteArray("q=hello"));
        QCOMPARE(asked.arguments.constLast(),
                 QString("https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=de&dt=t"));
        for (const QString &argument : asked.arguments)
            QVERIFY2(!argument.contains("hello"), qPrintable(argument));
        const auto card = desk.backend->candidate(Backend::TranslationId, "hello in german");
        QVERIFY(card);
        QCOMPARE(card->kind, QString("translation"));
        QCOMPARE(card->title, QString("Hallo"));
        QCOMPARE(card->subtitle, QString("hello"));
        QCOMPARE(card->questionCaption, QString("English"));
        QCOMPARE(desk.backend->actions(Backend::TranslationId, "hello in german").value(0).id, QString("copy"));

        // Known, it isn't asked again; ↵ copies it.
        desk.backend->prepareTranslation(root, "hello in german");
        QTest::qWait(Backend::TranslateDebounceMs + 50);
        QCOMPARE(curls().size(), 1);
        const Outcome copied = desk.backend->perform(Backend::TranslationId, "copy", "hello in german");
        QVERIFY(copied.close);
        QCOMPARE(desk.platform.ran.constLast().program, QString("wl-copy"));
        QCOMPARE(desk.platform.ran.constLast().input, QByteArray("Hallo"));

        // Typing on, only the last query is asked for.
        desk.backend->prepareTranslation(root, "good morning in danish");
        desk.backend->prepareTranslation(root, "good morning in french");
        QTRY_COMPARE(curls().size(), 2);
        QTest::qWait(Backend::TranslateDebounceMs + 50);
        QCOMPARE(curls().size(), 2);
        QVERIFY(curls().constLast().arguments.constLast().contains("tl=fr"));

        // A query that names none, or turned off, has no card.
        QVERIFY(desk.backend->sections(root, "hello", "all").value(0).id != "translation");
        Config config;
        config.translateInline = false;
        desk.backend->setConfig(config);
        QVERIFY(desk.backend->sections(root, "hello in german", "all").value(0).id != "translation");
    }

    void textIsTranslatedIntoTheUsersLanguageOrTheSecond() {
        Desk desk;
        Config config;
        config.translateLanguage = QStringLiteral("Danish");
        desk.backend->setConfig(config);
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program != "curl")
                return std::nullopt;
            // Danish already: the second language is asked for.
            const bool english = call.arguments.constLast().contains("tl=en");
            const QByteArray text = english ? "hello world" : "hej verden";
            return Support::FakePlatform::Answer{0, "[[[\"" + text + "\",\"hej verden\"]],null,\"da\"]", {}};
        };
        View text = Backend::textView("hej verden", true);
        desk.backend->setSubject(text);
        auto sections = desk.backend->sections(text, QString(), "all");
        QCOMPARE(sections.value(0).rows.value(0).id, QString("text:translate"));
        QCOMPARE(sections[0].rows.value(0).subtitle, QString("To Danish"));
        const Outcome opened = desk.backend->perform("text:translate", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("translate"));
        QCOMPARE(opened.push->subject, QString("hej verden"));
        QVERIFY(opened.push->fromSelection);

        // The view asks at once.
        const View view = *opened.push;
        desk.backend->setSubject(view);
        desk.backend->prepareTranslation(view, QString());
        int asked = 0;
        for (const auto &call : desk.platform.ran)
            asked += call.program == "curl";
        QCOMPARE(asked, 2);
        sections = desk.backend->sections(view, QString(), "all");
        QCOMPARE(sectionIds(sections), (QStringList{"translation", "languages"}));
        const RootSearch::Candidate result = sections[0].rows.value(0);
        QCOMPARE(result.id, QString("translate:result"));
        QCOMPARE(result.title, QString("hello world"));
        QCOMPARE(result.subtitle, QString("Danish → English"));
        const auto detail = desk.backend->clipboardDetail("translate:result");
        QVERIFY(detail);
        QCOMPARE(detail->text, QString("hello world"));
        QCOMPARE(detail->info.value(0), qMakePair(QString("From"), QString("Danish")));
        QCOMPARE(detail->info.value(1), qMakePair(QString("To"), QString("English")));
        // The selection is replaced with it.
        QCOMPARE(desk.backend->actions("translate:result").value(0).title, QString("Replace Selection"));

        // Typed, the languages narrow; one of them takes this view's place.
        sections = desk.backend->sections(view, "germ", "all");
        QCOMPARE(sectionIds(sections), QStringList{"languages"});
        QCOMPARE(sections[0].rows.value(0).id, QString("translate:to:de"));
        QCOMPARE(sections[0].rows.value(0).subtitle, QString("Deutsch"));
        const Outcome german = desk.backend->perform("translate:to:de", "open", "germ");
        QVERIFY(german.back);
        QVERIFY(german.push);
        QCOMPARE(german.push->language, QString("de"));
        QCOMPARE(german.push->subject, QString("hej verden"));
    }

    void aTranslationThatFailsSaysWhy() {
        Desk desk;
        desk.platform.answers["curl"] = {6, {}, "curl: (6) Could not resolve host: translate.googleapis.com"};
        View root;
        desk.backend->prepareTranslation(root, "translate hello to da");
        QTRY_VERIFY(!desk.platform.ran.isEmpty());
        QTRY_COMPARE(desk.backend->candidate(Backend::TranslationId, "translate hello to da")->title, QString("Not translated"));
        QCOMPARE(desk.backend->candidate(Backend::TranslationId, "translate hello to da")->answerCaption,
                 QString("Google Translate can't be reached"));
        const Outcome copied = desk.backend->perform(Backend::TranslationId, "copy", "translate hello to da");
        QVERIFY(copied.toast);
        QVERIFY(copied.toast->failure);

        // Too long a text is never sent.
        desk.platform.ran.clear();
        View view = Backend::translateView(QString(Translation::MaxLength + 1, 'a'), "de", false);
        desk.backend->setSubject(view);
        desk.backend->prepareTranslation(view, QString());
        QVERIFY(desk.platform.ran.isEmpty());
        QCOMPARE(desk.backend->candidate("translate:result")->title, QString("Not translated"));

        // Turned off: no rows, and Translate says so.
        Config config;
        config.translate = false;
        desk.backend->setConfig(config);
        View text = Backend::textView("hello", false);
        desk.backend->setSubject(text);
        for (const RootSearch::Section &section : desk.backend->sections(text, QString(), "all"))
            for (const RootSearch::Candidate &row : section.rows)
                QVERIFY(row.id != "text:translate");
        QVERIFY(desk.backend->sections(root, "translate hello", "all").value(0).id != "translation");
        QVERIFY(desk.backend->perform("builtin:translate", "open", QString()).toast);
    }

    void audioDevicesAreListedAndSwitched() {
        Desk desk;
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "pactl")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return std::nullopt;
        };
        const Outcome opened = desk.backend->perform("builtin:audio-output", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("audio-outputs"));
        const View outputs = *opened.push;
        auto sections = desk.backend->sections(outputs, QString(), "all");
        QCOMPARE(sections.size(), 1);
        // The HDMI output with nothing plugged in is left out; the one in use is checked.
        QCOMPARE(sections[0].rows.size(), 3);
        QHash<QString, RootSearch::Candidate> rows;
        for (const RootSearch::Candidate &row : sections[0].rows)
            rows.insert(row.id.mid(Backend::AudioOutputPrefix.size()), row);
        const RootSearch::Candidate speakers = rows.value("alsa_output.pci-0000_00_1f.3.analog-stereo");
        QCOMPARE(speakers.title, QString("Built-in Speakers"));
        QCOMPARE(speakers.subtitle, QString("40%"));
        QVERIFY(speakers.checked);
        QVERIFY(!rows.value("bluez_output.tide-buds").checked);
        QCOMPARE(rows.value("alsa_output.usb-harbour-dac.analog-stereo").subtitle, QString("Muted"));

        // Typed, the list narrows; ↵ switches through Omarchy, which moves the streams.
        sections = desk.backend->sections(outputs, "buds", "all");
        QCOMPARE(sections.value(0).rows.value(0).id, Backend::AudioOutputPrefix + "bluez_output.tide-buds");
        QCOMPARE(desk.backend->actions(Backend::AudioOutputPrefix + "bluez_output.tide-buds").value(0).title,
                 QString("Switch to Tide Buds"));
        const Outcome switched = desk.backend->perform(Backend::AudioOutputPrefix + "bluez_output.tide-buds", "open", "buds");
        QVERIFY(switched.close);
        QCOMPARE(switched.hud, QString("Tide Buds"));
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-audio-output-set-default"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"71", "bluez_output.tide-buds"}));

        // Inputs leave the outputs' monitors out.
        const Outcome inputs = desk.backend->perform("builtin:audio-input", "open", QString());
        QVERIFY(inputs.push);
        sections = desk.backend->sections(*inputs.push, QString(), "all");
        QCOMPARE(sections.value(0).rows.size(), 2);
        desk.backend->perform(Backend::AudioInputPrefix + "bluez_input.tide-buds", "open", QString());
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"72", "bluez_input.tide-buds"}));
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-audio-input-set-default"));
    }

    void aQuerySetsTheVolume() {
        Desk desk;
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "pactl" || call.program == "omarchy-audio-output-sink")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return std::nullopt;
        };
        View root;
        const auto sections = desk.backend->sections(root, "vol 70", "all");
        QCOMPARE(sections.value(0).id, QString("volume"));
        QCOMPARE(sections[0].rows.value(0).id, Backend::VolumeId);
        QCOMPARE(sections[0].rows.value(0).title, QString("Set Volume to 70%"));
        // From the 40 % it is at, by Omarchy's step, which shows its OSD.
        QVERIFY(desk.backend->perform(Backend::VolumeId, "open", "vol 70").close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-audio-output-volume"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"+30"});
        desk.backend->perform(Backend::VolumeId, "open", "vol 25");
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"-15"});
        QCOMPARE(desk.backend->candidate(Backend::VolumeId, "vol -5")->title, QString("Turn Volume Down by 5%"));
        desk.backend->perform(Backend::VolumeId, "open", "vol +5");
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"+5"});
        QVERIFY(desk.backend->sections(root, "volvo", "all").value(0).id != "volume");

        desk.backend->perform("builtin:toggle-mute", "open", QString());
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"mute-toggle"});
        desk.backend->perform("builtin:toggle-microphone", "open", QString());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-audio-input-mute"));
    }

    void mediaCommandsActOnThePlayerThatPlays() {
        Desk desk;
        // With no player, the rows say what they do, and doing it says why not.
        QCOMPARE(desk.backend->candidate("builtin:media-play-pause")->title, QString("Play or Pause Media"));
        const Outcome none = desk.backend->perform("builtin:media-next", "open", QString());
        QVERIFY(none.toast);
        QVERIFY(none.toast->failure);

        QSignalSpy changed(desk.backend.get(), &Backend::changed);
        desk.media->setPlayers(Demo::players());
        QVERIFY(!changed.isEmpty());
        const auto playPause = desk.backend->candidate("builtin:media-play-pause");
        QCOMPARE(playPause->title, QString("Pause Media"));
        QCOMPARE(playPause->subtitle, QString("Harbour Lights · The Low Tides"));
        View root;
        bool listed = false;
        for (const RootSearch::Section &section : desk.backend->sections(root, "next track", "all"))
            for (const RootSearch::Candidate &row : section.rows)
                if (row.id == "builtin:media-next")
                    listed = row.subtitle == "Harbour Lights · The Low Tides";
        QVERIFY(listed);
        const Outcome paused = desk.backend->perform("builtin:media-play-pause", "open", QString());
        QVERIFY(paused.close);
        QCOMPARE(paused.hud, QString("Paused"));
        QCOMPARE(desk.media->sent(), QStringList{"org.mpris.MediaPlayer2.tideradio PlayPause"});
        desk.backend->perform("builtin:media-previous", "open", QString());
        QCOMPARE(desk.media->sent().constLast(), QString("org.mpris.MediaPlayer2.tideradio Previous"));
    }

    void bluetoothDevicesConnectThroughOmarchy() {
        Desk desk;
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "omarchy-bluetooth" && call.arguments.contains("--json"))
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            if (call.program == "omarchy-bluetooth" && call.arguments.value(0) == "connect")
                return Support::FakePlatform::Answer{1, {}, "Connecting...\nFailed to connect: org.bluez.Error.Failed"};
            return std::nullopt;
        };
        const Outcome opened = desk.backend->perform("builtin:bluetooth", "open", QString());
        QVERIFY(opened.push);
        const View view = *opened.push;
        auto sections = desk.backend->sections(view, QString(), "all");
        QCOMPARE(sectionIds(sections), (QStringList{"devices", "more"}));
        QCOMPARE(sections[0].rows.size(), 2);
        const RootSearch::Candidate buds = sections[0].rows[0];
        QCOMPARE(buds.id, Backend::BluetoothPrefix + "AA:BB:CC:00:11:22");
        QCOMPARE(buds.subtitle, QString("Connected · 80%"));
        QVERIFY(buds.checked);
        QCOMPARE(desk.backend->actions(buds.id).value(0).id, QString("disconnect"));
        const QString keyboard = sections[0].rows[1].id;
        QCOMPARE(desk.backend->actions(keyboard).value(0).id, QString("connect"));

        // Connecting takes a while: the OSD says it began, and how it went.
        desk.platform.shellCalls.clear();
        const Outcome connecting = desk.backend->perform(keyboard, "connect", QString());
        QVERIFY(connecting.close);
        QCOMPARE(connecting.hud, QString("Connecting to Harbour Keyboard…"));
        bool asked = false;
        for (const auto &call : desk.platform.ran)
            asked |= call.program == "omarchy-bluetooth" && call.arguments == QStringList{"connect", "AA:BB:CC:00:11:33"};
        QVERIFY(asked);
        QVERIFY(!desk.platform.shellCalls.isEmpty());
        QVERIFY(desk.platform.shellCalls.constLast().join(' ').contains("org.bluez.Error.Failed"));

        // A scan lists what it heard; a new device is paired.
        desk.backend->perform("bluetooth-scan", "open", QString());
        sections = desk.backend->sections(view, QString(), "all");
        QCOMPARE(sections[0].rows.size(), 3);
        QCOMPARE(desk.backend->actions(Backend::BluetoothPrefix + "AA:BB:CC:00:11:44").value(0).id, QString("pair"));
        // Typed, they narrow.
        sections = desk.backend->sections(view, "phone", "all");
        QCOMPARE(sections.value(0).rows.value(0).title, QString("Ada's Phone"));

        // On or off, said in the OSD as Omarchy answers.
        desk.platform.shellCalls.clear();
        QVERIFY(desk.backend->perform("builtin:toggle-bluetooth", "open", QString()).close);
        QVERIFY(desk.platform.shellCalls.constLast().join(' ').contains("Bluetooth On"));
    }

    void aWifiPasswordGoesOnlyToOmarchysInput() {
        Desk desk;
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "omarchy-network-wifi")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return std::nullopt;
        };
        const Outcome opened = desk.backend->perform("builtin:wifi", "open", QString());
        QVERIFY(opened.push);
        auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sections.value(0).rows.size(), 4);
        QCOMPARE(sections[0].rows[0].subtitle, QString("82% · WPA2"));
        QCOMPARE(sections[0].rows[0].typeLabel, QString("2.4/5 GHz"));
        QVERIFY(sections[0].rows[0].checked);
        QCOMPARE(sections[0].rows[1].subtitle, QString("64% · WPA2 WPA3 · Saved"));
        QCOMPARE(sections[0].rows[2].subtitle, QString("51% · No password"));

        // An open network connects at once.
        const QString open = Backend::NetworkPrefix + "Ferry Free Wi-Fi";
        QCOMPARE(desk.backend->actions(open).value(0).id, QString("connect"));
        QVERIFY(desk.backend->perform(open, "connect", QString()).close);
        QCOMPARE(desk.platform.ran.value(desk.platform.ran.size() - 2).arguments, (QStringList{"connect", "Ferry Free Wi-Fi"}));

        // A locked one asks for its password in a masked field.
        const QString locked = Backend::NetworkPrefix + "Tidewater 5G";
        QCOMPARE(desk.backend->actions(locked).value(0).id, QString("password"));
        const Outcome ask = desk.backend->perform(locked, "password", QString());
        QVERIFY(ask.push);
        QCOMPARE(ask.push->kind, QString("input"));
        QCOMPARE(ask.push->purpose, QString("password"));
        QCOMPARE(ask.push->title, QString("Password for Tidewater 5G"));
        QVERIFY(desk.backend->perform(locked, ask.push->action, QString(), {{ask.push->argument, "hunter22 two"}}).close);
        Support::FakePlatform::Call connect;
        for (const auto &call : desk.platform.ran)
            if (call.program == "omarchy-network-wifi" && call.arguments.contains("--password-stdin"))
                connect = call;
        QCOMPARE(connect.arguments, (QStringList{"connect", "Tidewater 5G", "--password-stdin"}));
        QCOMPARE(connect.input, QByteArray("hunter22 two\n"));
        for (const auto &call : desk.platform.ran)
            for (const QString &argument : call.arguments)
                QVERIFY2(!argument.contains("hunter22"), qPrintable(argument));
        QVERIFY(desk.backend->searchHistory().join(' ').indexOf("hunter22") < 0);
    }

    void keyboardLayoutsSwitchThroughHyprland() {
        Desk desk;
        desk.fake->answers["devices"] = R"json({"keyboards":[{"name":"kb","layout":"us,de","variant":",nodeadkeys",
            "active_keymap":"English (US)","main":true}]})json";
        desk.fake->answers["switchxkblayout"] = "ok";
        const QString xml = desk.dir.path() + "/evdev.xml";
        QVERIFY(Support::write(xml, "<xkbConfigRegistry><layoutList><layout><configItem><name>us</name><description>English (US)"
                                    "</description></configItem></layout><layout><configItem><name>de</name><description>German"
                                    "</description></configItem><variantList><variant><configItem><name>nodeadkeys</name>"
                                    "<description>German (no dead keys)</description></configItem></variant></variantList>"
                                    "</layout></layoutList></xkbConfigRegistry>"));
        desk.backend->setLayoutList(xml);
        const Outcome opened = desk.backend->perform("builtin:keyboard-layout", "open", QString());
        QVERIFY(opened.push);
        const View view = *opened.push;
        QTRY_COMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.size(), 2);
        const auto rows = desk.backend->sections(view, QString(), "all")[0].rows;
        QCOMPARE(rows[0].title, QString("English (US)"));
        QVERIFY(rows[0].checked);
        QCOMPARE(rows[1].title, QString("German (no dead keys)"));
        const Outcome switched = desk.backend->perform(rows[1].id, "open", QString());
        QCOMPARE(switched.hud, QString("German (no dead keys)"));
        QTRY_VERIFY(desk.fake->received.join('\n').contains("switchxkblayout all 1"));
    }

    void aPassStoreIsListedAndASecretIsDecryptedOnlyWhenAskedFor() {
        Desk desk;
        const QString bin = desk.dir.path() + "/bin";
        QVERIFY(Support::write(bin + "/gpg", "#!/bin/sh\n"));
        QVERIFY(Support::makeExecutable(bin + "/gpg"));
        desk.backend->setProgramPath(bin);
        desk.backend->setClock([] { return qint64(59) * 1000; });
        const QString store = desk.dir.path() + "/home/.password-store";
        QVERIFY(Support::write(store + "/Banking/Harbour Bank.gpg", "made-up ciphertext"));
        QVERIFY(Support::write(store + "/wifi.gpg", "other ciphertext"));
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "gpg" && call.input == "made-up ciphertext")
                return Support::FakePlatform::Answer{
                    0, "made-up secret\nuser: ann\notpauth://totp/x?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ\n", {}};
            return std::nullopt;
        };
        const Outcome opened = desk.backend->perform("builtin:search-passwords", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("passwords"));
        const auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sections.value(0).rows.size(), 2);
        const RootSearch::Candidate row = sections[0].rows[0];
        QCOMPARE(row.id, QString("password:pass:Banking/Harbour Bank"));
        QCOMPARE(row.title, QString("Harbour Bank"));
        QCOMPARE(row.typeLabel, QString("Banking"));
        QVERIFY(!desk.platform.used("gpg"));
        // Searched like any list.
        QCOMPARE(desk.backend->sections(*opened.push, "harb", "all").value(0).rows.value(0).id, row.id);

        // ↵ copies the password: decrypted from standard input, held by a
        // wl-copy that marks it sensitive, and taken off after 30 seconds.
        const Outcome copied = desk.backend->perform(row.id, "open", QString());
        QVERIFY(copied.close);
        const Support::FakePlatform::Call gpg = desk.platform.last("gpg");
        QCOMPARE(gpg.arguments, (QStringList{"--decrypt", "--quiet", "--yes"}));
        QCOMPARE(gpg.input, QByteArray("made-up ciphertext"));
        QCOMPARE(desk.platform.streams.size(), 1);
        QCOMPARE(desk.platform.streams[0].call.program, QString("wl-copy"));
        QCOMPARE(desk.platform.streams[0].call.arguments, (QStringList{"--foreground", "--sensitive"}));
        QCOMPARE(desk.platform.streams[0].call.input, QByteArray("made-up secret"));
        QCOMPARE(desk.platform.lastOsd(), QString("Password copied, cleared in 30 seconds"));
        // Nothing went into Omago's own clipboard history.
        QVERIFY(!desk.platform.used("wl-copy"));
        desk.platform.flush();
        QVERIFY(desk.platform.streams[0].stopped);

        // The username and the one-time code; a new copy ends the last.
        desk.backend->perform(row.id, "copy-user", QString());
        QCOMPARE(desk.platform.streams.constLast().call.input, QByteArray("ann"));
        desk.backend->perform(row.id, "totp", QString());
        QCOMPARE(desk.platform.streams.constLast().call.input, QByteArray("287082"));
        QVERIFY(desk.platform.streams[1].stopped);
        // Ctrl+↵ types it, from standard input too.
        desk.backend->perform(row.id, "type-password", QString());
        QCOMPARE(desk.platform.last("wtype").arguments, QStringList{"-"});
        QCOMPARE(desk.platform.last("wtype").input, QByteArray("made-up secret"));
        for (const auto &call : desk.platform.ran + desk.platform.started)
            QVERIFY(!call.arguments.join(' ').contains("Harbour") && !call.arguments.join(' ').contains("made-up"));

        // An entry without a code says so.
        desk.backend->perform("password:pass:wifi", "totp", QString());
        QVERIFY(desk.platform.lastOsd().startsWith("wifi: "));
    }

    void bitwardenIsUnlockedWithTheMasterPasswordOnStandardInput() {
        Desk desk;
        const QString bin = desk.dir.path() + "/bin";
        QVERIFY(Support::write(bin + "/bw", "#!/bin/sh\n"));
        QVERIFY(Support::makeExecutable(bin + "/bw"));
        desk.backend->setProgramPath(bin);
        const QByteArray items = "[{\"id\": \"a1b2\", \"type\": 1, \"name\": \"Harbour Bank\", \"login\": {\"username\": \"ann\", "
                                 "\"password\": \"made-up secret\", \"totp\": null, \"uris\": []}}]";
        bool locked = true;
        desk.platform.respond = [&](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            using Answer = Support::FakePlatform::Answer;
            if (call.program == "bw" && call.arguments.contains("status"))
                return Answer{0, locked ? "{\"status\": \"locked\"}" : "{\"status\": \"unlocked\"}", {}};
            if (call.program == "bw" && call.arguments.contains("lock")) {
                locked = true;
                return Answer{0, {}, {}};
            }
            if (call.program == "bash" && call.arguments.value(1).contains("unlock")) {
                if (call.input != "correct horse\n")
                    return Answer{1, {}, "Invalid master password.\n"};
                locked = false;
                return Answer{0, "made-up-session-key", {}};
            }
            if (call.program == "bash" && call.input == "made-up-session-key\n") {
                if (call.arguments.contains("list"))
                    return Answer{0, items, {}};
                if (call.arguments.contains("get"))
                    return Answer{0, "made-up secret\n", {}};
            }
            return Answer{1, {}, "unexpected\n"};
        };
        const View view = *desk.backend->perform("builtin:search-passwords", "open", QString()).push;
        auto rows = [&] { return desk.backend->sections(view, QString(), "all").value(0).rows; };
        QCOMPARE(rows().value(0).id, QString("password-status:unlock"));
        QCOMPARE(rows().value(0).title, QString("Unlock Bitwarden"));
        // A masked field asks for the master password.
        const Outcome ask = desk.backend->perform("password-status:unlock", "open", QString());
        QVERIFY(ask.push);
        QCOMPARE(ask.push->purpose, QString("password"));
        QCOMPARE(ask.push->action, QString("unlock"));
        QVERIFY(desk.backend->perform("password-status:unlock", "unlock", QString(), {{"password", "wrong"}}).back);
        QCOMPARE(rows().value(0).subtitle, QString("Invalid master password."));
        QVERIFY(desk.backend->perform("password-status:unlock", "unlock", QString(), {{"password", "correct horse"}}).back);
        QCOMPARE(rows().value(0).id, QString("password:bw:a1b2"));
        QCOMPARE(rows().value(0).subtitle, QString("ann"));
        // Bitwarden says whether there is a code.
        const auto actions = desk.backend->actions("password:bw:a1b2", QString());
        QVERIFY(std::none_of(actions.cbegin(), actions.cend(), [](const RootSearch::Action &a) { return a.id == "totp"; }));

        desk.backend->perform("password:bw:a1b2", "open", QString());
        const Support::FakePlatform::Call get = desk.platform.lastRan();
        QCOMPARE(get.arguments.mid(3), (QStringList{"get", "password", "a1b2"}));
        QCOMPARE(desk.platform.streams.constLast().call.input, QByteArray("made-up secret"));
        // The password and the key went on standard input only.
        for (const auto &call : desk.platform.ran)
            QVERIFY(!call.arguments.join(' ').contains("correct horse") && !call.arguments.join(' ').contains("made-up"));

        // Locking forgets the key, and bw makes it worthless.
        desk.backend->perform("password:bw:a1b2", "lock-vault", QString());
        QCOMPARE(desk.platform.last("bw").arguments, (QStringList{"--nointeraction", "lock"}));
        desk.backend->perform("builtin:search-passwords", "open", QString());
        QCOMPARE(rows().value(0).id, QString("password-status:unlock"));
    }

    void searchPasswordsSaysWhatKeepsItsVaultShut() {
        Desk desk;
        const QString bin = desk.dir.path() + "/bin";
        QDir().mkpath(bin);
        desk.backend->setProgramPath(bin);
        const View view = *desk.backend->perform("builtin:search-passwords", "open", QString()).push;
        auto first = [&] { return desk.backend->sections(view, QString(), "all").value(0).rows.value(0); };
        QCOMPARE(first().title, QString("No password manager found"));

        // rbw asks for its master password itself, once Omago is gone.
        QVERIFY(Support::write(bin + "/rbw", "#!/bin/sh\n"));
        QVERIFY(Support::makeExecutable(bin + "/rbw"));
        bool unlocked = false;
        desk.platform.respond = [&](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "rbw" && call.arguments == QStringList{"unlocked"})
                return Support::FakePlatform::Answer{unlocked ? 0 : 1, {}, {}};
            if (call.program == "rbw" && call.arguments == QStringList{"unlock"}) {
                unlocked = true;
                return Support::FakePlatform::Answer{0, {}, {}};
            }
            if (call.program == "rbw" && call.arguments.value(0) == "list")
                return Support::FakePlatform::Answer{0, "1b2c\tHarbour Bank\tann\tBanking\n", {}};
            return std::nullopt;
        };
        desk.backend->perform("builtin:search-passwords", "open", QString());
        QCOMPARE(first().title, QString("Unlock Bitwarden"));
        QSignalSpy reopened(desk.backend.get(), &Backend::subjectReady);
        QVERIFY(desk.backend->perform(first().id, "open", QString()).close);
        QCOMPARE(reopened.size(), 1);
        QCOMPARE(reopened[0][0].value<View>().kind, QString("passwords"));
        QCOMPARE(first().id, QString("password:rbw:1b2c"));

        // 1Password's own words when it can't list.
        Config config;
        config.passwordsManager = "op";
        desk.backend->setConfig(config);
        desk.backend->perform("builtin:search-passwords", "open", QString());
        QCOMPARE(first().title, QString("op isn't installed"));
        QVERIFY(Support::write(bin + "/op", "#!/bin/sh\n"));
        QVERIFY(Support::makeExecutable(bin + "/op"));
        desk.platform.answers["op"] = {1, {}, "[ERROR] 2026/12/24 account is not signed in\n"};
        desk.backend->perform("builtin:search-passwords", "open", QString());
        QCOMPARE(first().title, QString("1Password can't be read"));
        QCOMPARE(first().subtitle, QString("[ERROR] 2026/12/24 account is not signed in"));

        config.passwords = false;
        desk.backend->setConfig(config);
        QVERIFY(desk.backend->perform("builtin:search-passwords", "open", QString()).toast->failure);
    }

    void copyDeeplinkCopiesALinkThatRunsTheRow() {
        Desk desk;
        const QString script = desk.addScript("my note.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title My Note\n"
                                                            "# @raycast.mode silent\necho hi\n");
        for (const QString &id : {QString("builtin:switch-theme"), QString("app:folio"), script}) {
            const auto actions = desk.backend->actions(id, QString());
            const bool offered = std::any_of(actions.cbegin(), actions.cend(),
                                             [](const RootSearch::Action &a) { return a.id == "copy-deeplink"; });
            QVERIFY2(offered, qPrintable(id));
            const Outcome copied = desk.backend->perform(id, "copy-deeplink", QString());
            QVERIFY2(copied.close, qPrintable(id));
            QCOMPARE(copied.hud, QString("Copied to Clipboard"));
            QCOMPARE(runsOf(desk.platform, "wl-copy").constLast(), "|" + Deeplink::forCommand(id));
        }
        QVERIFY(runsOf(desk.platform, "wl-copy").constLast().startsWith("|omago://run/script%3A%2F"));
        // Every kind of row takes the shared actions, a script's too.
        for (const QString &id : {script, QString("app:folio"), QString("builtin:paste-plain-text"), QString("omarchy:system"),
                                  QString("omarchy:system.lock")}) {
            const Outcome favorite = desk.backend->perform(id, "favorite-add", QString());
            QVERIFY2(favorite.toast, qPrintable(id));
            QCOMPARE(favorite.toast->title, QString("Added to Favorites"));
            QVERIFY2(desk.backend->perform(id, "copy-deeplink", QString()).close, qPrintable(id));
        }
        // Only what opens something may run from a link without a question.
        QVERIFY(Backend::onlyOpens(*desk.backend->candidate("app:folio")));
        QVERIFY(Backend::onlyOpens(*desk.backend->candidate("builtin:switch-theme")));
        QVERIFY(!Backend::onlyOpens(*desk.backend->candidate(script)));
        QVERIFY(!Backend::onlyOpens(*desk.backend->candidate("builtin:paste-plain-text")));
        QVERIFY(!Backend::onlyOpens(*desk.backend->candidate("builtin:window-management.leftHalf")));
    }

    void noteInTheSearchAddsALineToTodaysNote() {
        Desk desk;
        qint64 now = QDateTime(QDate(2026, 12, 24), QTime(14, 5)).toMSecsSinceEpoch();
        desk.backend->setClock([&now] { return now; });
        const QString query = "note buy milk";
        const auto sections = desk.backend->sections(View(), query, "all");
        QCOMPARE(sections.value(0).id, QString("note"));
        const RootSearch::Candidate row = sections[0].rows.value(0);
        QCOMPARE(row.id, Backend::NoteId);
        QCOMPARE(row.title, QString("buy milk"));
        QCOMPARE(row.subtitle, QString("Add to ~/Notes/2026-12-24.md"));
        const auto actions = desk.backend->actions(row.id, query);
        QCOMPARE(actions.value(0).title, QString("Add to Daily Note"));
        QCOMPARE(actions.value(1).id, QString("open-note"));

        const Outcome added = desk.backend->perform(row.id, "open", query);
        QVERIFY(added.close);
        QCOMPARE(added.hud, QString("Added to Daily Note"));
        const QString note = desk.dir.path() + "/home/Notes/2026-12-24.md";
        const QString heading = "# " + QLocale().toString(QDate(2026, 12, 24), QLocale::LongFormat) + "\n\n";
        const auto at = [](int hour, int minute) { return QLocale().toString(QTime(hour, minute), QLocale::ShortFormat); };
        QCOMPARE(Support::read(note), (heading + "- " + at(14, 5) + " buy milk\n").toUtf8());
        // Made private, as nothing else of the user's says it should be.
        const auto others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther
                            | QFile::ExeOther;
        QCOMPARE(QFileInfo(note).permissions() & others, QFileDevice::Permissions());
        QCOMPARE(QFileInfo(desk.dir.path() + "/home/Notes").permissions() & others, QFileDevice::Permissions());
        // Nothing went to another program.
        QVERIFY(desk.platform.started.isEmpty());

        // A later one goes below it; Ctrl+↵ opens the note after.
        now += 25 * 60 * 1000;
        const Outcome opened = desk.backend->perform(row.id, "open-note", "note call Ann back");
        QVERIFY(opened.close);
        QCOMPARE(Support::read(note),
                 (heading + "- " + at(14, 5) + " buy milk\n- " + at(14, 30) + " call Ann back\n").toUtf8());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-editor"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{note});

        // The next day has a note of its own.
        now += 24 * 60 * 60 * 1000;
        desk.backend->perform(row.id, "open", "note new day");
        QVERIFY(QFileInfo::exists(desk.dir.path() + "/home/Notes/2026-12-25.md"));
    }

    void openDailyNoteMakesTodaysNoteFirst() {
        Desk desk;
        const qint64 now = QDateTime(QDate(2026, 12, 24), QTime(9, 0)).toMSecsSinceEpoch();
        desk.backend->setClock([now] { return now; });
        const Outcome opened = desk.backend->perform("builtin:daily-note-open", "open", QString());
        QVERIFY(opened.close);
        const QString note = desk.dir.path() + "/home/Notes/2026-12-24.md";
        QCOMPARE(Support::read(note), ("# " + QLocale().toString(QDate(2026, 12, 24), QLocale::LongFormat) + "\n\n").toUtf8());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-editor"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{note});
        // One the user has already is left as it is.
        Support::write(note, "# Mine\n");
        desk.backend->perform("builtin:daily-note-open", "open", QString());
        QCOMPARE(Support::read(note), QByteArray("# Mine\n"));

        // Add to Daily Note starts the query.
        QCOMPARE(desk.backend->perform("builtin:daily-note-add", "open", QString()).query, QString("note "));
    }

    void openConfigurationFileWritesTheExampleOnlyOnce() {
        Desk desk;
        const QString path = desk.paths.configFile();
        QVERIFY(!QFileInfo::exists(path));
        const Outcome opened = desk.backend->perform("builtin:open-config", "open", QString());
        QVERIFY(opened.close);
        QCOMPARE(Support::read(path), Config::example());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-editor"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{path});
        // The user's own is opened as it is, from AI's setup too.
        Support::write(path, "[window]\nzoom = 1.2\n");
        desk.backend->perform("builtin:open-config", "open", QString());
        QCOMPARE(Support::read(path), QByteArray("[window]\nzoom = 1.2\n"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{path});
        // It is found by what people call settings.
        const auto sections = desk.backend->sections(View(), "settings", "all");
        bool found = false;
        for (const auto &section : sections)
            for (const auto &row : section.rows)
                found = found || row.id == "builtin:open-config";
        QVERIFY(found);
    }

    void theNotesFolderAndNameComeFromTheConfig() {
        Desk desk;
        const qint64 now = QDateTime(QDate(2026, 12, 24), QTime(9, 0)).toMSecsSinceEpoch();
        desk.backend->setClock([now] { return now; });
        Config config;
        config.notesFolder = "~/Documents/Journal";
        config.notesFile = "dd.MM.yyyy";
        desk.backend->setConfig(config);
        const auto sections = desk.backend->sections(View(), "note one", "all");
        QCOMPARE(sections.value(0).rows.value(0).subtitle, QString("Add to ~/Documents/Journal/24.12.2026.md"));
        desk.backend->perform(Backend::NoteId, "open", "note one");
        QVERIFY(QFileInfo::exists(desk.dir.path() + "/home/Documents/Journal/24.12.2026.md"));

        // Turned off, a query that starts with note is only searched.
        config.notes = false;
        desk.backend->setConfig(config);
        QVERIFY(desk.backend->sections(View(), "note one", "all").value(0).id != "note");
        QVERIFY(desk.backend->perform("builtin:daily-note-open", "open", QString()).toast->failure);
    }

    void theSelectionCanBeAddedToTheDailyNote() {
        Desk desk;
        const qint64 now = QDateTime(QDate(2026, 12, 24), QTime(16, 45)).toMSecsSinceEpoch();
        desk.backend->setClock([now] { return now; });
        const View view = Backend::textView("Ship the release\non Friday", true);
        desk.backend->setSubject(view);
        const auto sections = desk.backend->sections(view, QString(), "all");
        const RootSearch::Section search = sections.value(sectionIds(sections).indexOf("search"));
        QCOMPARE(search.rows.value(1).id, QString("text:daily-note"));
        QCOMPARE(search.rows.value(1).subtitle, QString("~/Notes/2026-12-24.md"));
        const Outcome added = desk.backend->perform("text:daily-note", "open", QString());
        QCOMPARE(added.hud, QString("Added to Daily Note"));
        QVERIFY(Support::read(desk.dir.path() + "/home/Notes/2026-12-24.md")
                    .endsWith(("- " + QLocale().toString(QTime(16, 45), QLocale::ShortFormat) + " Ship the release\n  on Friday\n")
                                  .toUtf8()));
    }

    void aQuerySetsAReminderWhoseMessageStaysInAPrivateFile() {
        Desk desk;
        const qint64 now = QDateTime(QDate(2026, 12, 24), QTime(14, 0)).toMSecsSinceEpoch();
        desk.backend->setClock([now] { return now; });
        desk.backend->setClientPath("/opt/omago/bin/omago");
        const QString query = "remind me in 20 minutes to call Ada";
        View root;
        const auto sections = desk.backend->sections(root, query, "all");
        QCOMPARE(sections.value(0).id, QString("reminder"));
        const RootSearch::Candidate row = sections[0].rows.value(0);
        QCOMPARE(row.id, Backend::ReminderId);
        QCOMPARE(row.title, QString("call Ada"));
        const QString at = QLocale().toString(QTime(14, 20), QLocale::ShortFormat);
        QCOMPARE(row.subtitle, QString("In 20 minutes, at %1").arg(at));
        QCOMPARE(desk.backend->actions(row.id, query).value(0).title, QString("Set Reminder"));

        const Outcome set = desk.backend->perform(row.id, "open", query);
        QVERIFY(set.close);
        QCOMPARE(set.hud, QString("Reminder set for %1").arg(at));
        const QString unit = QString("omarchy-reminder-20m-%1").arg(now / 1000);
        Support::FakePlatform::Call run;
        for (const auto &call : desk.platform.ran)
            if (call.program == "systemd-run")
                run = call;
        // The unit only names the reminder; what it says is in its file.
        QCOMPARE(run.arguments, (QStringList{"--user", "--quiet", "--collect", "--on-active=20m", "--unit=" + unit,
                                             "/opt/omago/bin/omago", "reminder", unit}));
        for (const auto &call : desk.platform.ran)
            QVERIFY(!call.arguments.join(' ').contains("Ada"));
        const QString folder = desk.dir.path() + "/runtime/omarchy-reminders";
        const QString file = folder + "/" + unit + ".message";
        QCOMPARE(Support::read(file), QByteArray("call Ada"));
        const auto others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther
                            | QFile::ExeOther;
        QCOMPARE(QFileInfo(file).permissions() & others, QFileDevice::Permissions());
        QCOMPARE(QFileInfo(folder).permissions() & others, QFileDevice::Permissions());
        QVERIFY(desk.platform.shellCalls.contains(QStringList{"omarchy.indicators", "refresh"}));

        // A timer has nothing to say, and no file.
        desk.platform.ran.clear();
        const QString timer = "timer 1h30m";
        QCOMPARE(desk.backend->candidate(Backend::ReminderId, timer)->title, QString("Timer for 1 h 30 min"));
        QCOMPARE(desk.backend->actions(Backend::ReminderId, timer).value(0).title, QString("Start Timer"));
        QVERIFY(desk.backend->perform(Backend::ReminderId, "open", timer).close);
        QVERIFY(desk.platform.ran.value(0).arguments.contains("--on-active=90m"));
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 1);

        // systemd-run turns it down: the file goes, and the OSD says why.
        desk.platform.answers["systemd-run"] = {1, {}, "Failed to start transient timer unit: Unit already exists."};
        desk.backend->perform(Backend::ReminderId, "open", "timer 5 tea");
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 1);
        QVERIFY(desk.platform.lastOsd().contains("Unit already exists."));
        QVERIFY(!desk.backend->candidate(Backend::ReminderId, "timer"));
    }

    void aReminderGoesOffAsANotification() {
        Desk desk;
        const QString unit = "omarchy-reminder-25m-1766570000";
        const QString file = desk.dir.path() + "/runtime/omarchy-reminders/" + unit + ".message";
        QVERIFY(Support::write(file, "Take the bread out"));
        QVERIFY(desk.backend->remind(unit));
        QCOMPARE(desk.platform.notified.size(), 1);
        QCOMPARE(desk.platform.notified[0].title, QString("Reminder"));
        QCOMPARE(desk.platform.notified[0].body, QString("Take the bread out"));
        QCOMPARE(desk.platform.notified[0].glyph, QString(u"\U000F088C"));
        QVERIFY(!QFileInfo::exists(file));
        QVERIFY(desk.platform.shellCalls.contains(QStringList{"omarchy.indicators", "refresh"}));
        // A timer says how long it was.
        QVERIFY(desk.backend->remind("omarchy-reminder-25m-1766570001"));
        QCOMPARE(desk.platform.notified.value(1).body, QString("25 minutes are up"));
        // Only a reminder's unit, never a path.
        QVERIFY(!desk.backend->remind("omarchy-reminder-1m-1/../../x"));
        QCOMPARE(desk.platform.notified.size(), 2);
    }

    void remindersWaitingAreListedAndCancelled() {
        Desk desk;
        const qint64 now = QDateTime(QDate(2026, 12, 24), QTime(14, 0)).toMSecsSinceEpoch();
        desk.backend->setClock([now] { return now; });
        const qint64 seconds = now / 1000;
        desk.platform.respond = [seconds](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "systemctl" && call.arguments.contains("list-timers")) {
                const QString json = QString(R"json([{"unit":"omarchy-reminder-45m-1766571200.timer","next":%1},
                                                     {"unit":"omarchy-reminder-25m-1766570000.timer","next":%2}])json")
                                         .arg((seconds + 40 * 60) * 1000000)
                                         .arg((seconds + 15 * 60 - 30) * 1000000);
                return Support::FakePlatform::Answer{0, json.toUtf8(), {}};
            }
            return std::nullopt;
        };
        const QString file = desk.dir.path() + "/runtime/omarchy-reminders/omarchy-reminder-25m-1766570000.message";
        QVERIFY(Support::write(file, "Take the bread out"));
        const Outcome opened = desk.backend->perform("builtin:reminders", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("reminders"));
        const auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sections.value(0).rows.size(), 2);
        const RootSearch::Candidate bread = sections[0].rows[0];
        QCOMPARE(bread.id, Backend::ReminderPrefix + "omarchy-reminder-25m-1766570000");
        QCOMPARE(bread.title, QString("Take the bread out"));
        QCOMPARE(bread.subtitle,
                 QString("At %1, in 15 minutes").arg(QLocale().toString(QTime(14, 14, 30), QLocale::ShortFormat)));
        QCOMPARE(sections[0].rows[1].title, QString("Timer for 45 minutes"));
        QCOMPARE(desk.backend->sections(*opened.push, "bread", "all").value(0).rows.value(0).id, bread.id);

        const Outcome cancelled = desk.backend->perform(bread.id, "cancel", QString());
        QCOMPARE(cancelled.toast->title, QString("Reminder cancelled"));
        bool stopped = false;
        for (const auto &call : desk.platform.ran)
            stopped |= call.program == "systemctl"
                       && call.arguments == QStringList{"--user", "stop", "omarchy-reminder-25m-1766570000.timer",
                                                        "omarchy-reminder-25m-1766570000.service"};
        QVERIFY(stopped);
        QVERIFY(!QFileInfo::exists(file));

        // All of them, after asking, through Omarchy's own command.
        const Outcome ask = desk.backend->perform("builtin:clear-reminders", "open", QString());
        QVERIFY(ask.confirm);
        QVERIFY(desk.backend->perform("builtin:clear-reminders", "open", QString(), {}, true).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-reminder"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"clear"});
        // Set a Reminder starts the query off.
        QCOMPARE(desk.backend->perform("builtin:set-reminder", "open", QString()).query, std::optional<QString>("timer "));
    }

    void processesAreAskedToQuitOrEndedAfterAsking() {
        Desk desk;
        const QString proc = desk.dir.path() + "/proc";
        const uint me = ::getuid();
        auto process = [&](int pid, const QByteArray &name, const QByteArray &command, int kilobytes) {
            const QString folder = proc + "/" + QString::number(pid);
            Support::write(folder + "/status", "Name:\t" + name + "\nState:\tS (sleeping)\nUid:\t" + QByteArray::number(me) +
                                                   "\nVmRSS:\t" + QByteArray::number(kilobytes) + " kB\n");
            Support::write(folder + "/stat", QByteArray::number(pid) + " (" + name +
                                                 ") S 1 2 3 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 " + QByteArray::number(9000 + pid) + " 0\n");
            Support::write(folder + "/cmdline", QByteArray(command).replace(' ', '\0') + QByteArray(1, '\0'));
        };
        process(2412, "chromium", "/usr/lib/chromium/chromium --ozone-platform=wayland", 831488);
        process(3390, "node", "node server.js", 270336);
        process(1210, "Hyprland", "Hyprland", 268000);
        process(1001, "systemd", "/usr/lib/systemd/systemd --user", 12800);
        desk.backend->setProcessRoot(proc);

        const Outcome opened = desk.backend->perform("builtin:kill-process", "open", QString());
        QVERIFY(opened.push);
        const View view = *opened.push;
        auto rows = desk.backend->sections(view, QString(), "all").value(0).rows;
        // The session's own are never listed.
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].id, QString("process:2412:11412"));
        QCOMPARE(rows[0].title, QString("Chromium"));
        QCOMPARE(rows[0].subtitle, QString("chromium · PID 2412"));
        QCOMPARE(rows[0].icon, QString());
        QCOMPARE(rows[1].title, QString("node"));
        QCOMPARE(rows[1].subtitle, QString("PID 3390"));
        QCOMPARE(rows[1].typeLabel, QLocale().formattedDataSize(qint64(270336) * 1024, 0, QLocale::DataSizeTraditionalFormat));
        QCOMPARE(desk.backend->sections(view, "3390", "all").value(0).rows.value(0).title, QString("node"));

        // Quitting asks first, then sends TERM.
        const Outcome ask = desk.backend->perform(rows[1].id, "quit", QString());
        QVERIFY(ask.confirm);
        QCOMPARE(ask.confirm->title, QString("Quit node?"));
        QVERIFY(desk.platform.ran.isEmpty());
        const Outcome quit = desk.backend->perform(rows[1].id, "quit", QString(), {}, true);
        QCOMPARE(quit.toast->title, QString("Asked node to quit"));
        QCOMPARE(desk.platform.ran.value(0).program, QString("kill"));
        QCOMPARE(desk.platform.ran.value(0).arguments, (QStringList{"-s", "TERM", "--", "3390"}));
        QCOMPARE(desk.backend->perform(rows[0].id, "force-quit", QString()).confirm->title, QString("Force Quit Chromium?"));
        desk.backend->perform(rows[0].id, "force-quit", QString(), {}, true);
        QCOMPARE(desk.platform.ran.value(1).arguments, (QStringList{"-s", "KILL", "--", "2412"}));

        // The pid went to another process meanwhile: it is left alone.
        process(3390, "node", "node server.js", 270336);
        Support::write(proc + "/3390/stat", "3390 (node) S 1 2 3 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 77777 0\n");
        const Outcome gone = desk.backend->perform(rows[1].id, "quit", QString(), {}, true);
        QVERIFY(gone.toast && gone.toast->failure);
        QCOMPARE(gone.toast->title, QString("node has already quit"));
        QCOMPARE(desk.platform.ran.size(), 2);
    }

    void packagesAreFoundInOmagoAndInstalledInATerminal() {
        Desk desk;
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "pacman" || call.program == "curl")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return std::nullopt;
        };
        const Outcome opened = desk.backend->perform("builtin:install-package", "open", QString());
        QVERIFY(opened.push);
        const View view = *opened.push;
        QCOMPARE(view.kind, QString("packages"));
        // Thousands of them: nothing until two letters are typed.
        QVERIFY(desk.backend->sections(view, QString(), "all").isEmpty());
        QCOMPARE(sectionIds(desk.backend->sections(view, "g", "all")), QStringList{"aur"});
        auto sections = desk.backend->sections(view, "grep", "all");
        QCOMPARE(sectionIds(sections), (QStringList{"packages", "aur"}));
        const RootSearch::Candidate ripgrep = sections[0].rows.value(0);
        QCOMPARE(ripgrep.id, Backend::PackagePrefix + "ripgrep");
        QVERIFY(ripgrep.checked);
        QCOMPARE(ripgrep.typeLabel, QString("extra"));
        // By what it does, too.
        QCOMPARE(desk.backend->sections(view, "vector graphics", "all").value(0).rows.value(0).title, QString("inkscape"));
        // Letters scattered through descriptions are no match among thousands.
        QCOMPARE(sectionIds(desk.backend->sections(view, "tide", "all")), QStringList{"aur"});
        // The query never reached pacman.
        for (const auto &call : desk.platform.ran)
            if (call.program == "pacman")
                QCOMPARE(call.arguments, QStringList{"-Ss"});

        QCOMPARE(desk.backend->actions(Backend::PackagePrefix + "fd").value(0).id, QString("install"));
        QVERIFY(desk.backend->perform(Backend::PackagePrefix + "fd", "install", "fd").close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-floating-terminal-with-presentation"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"omarchy-pkg-add fd"});
        QCOMPARE(desk.backend->actions(ripgrep.id).value(0).id, QString("remove"));
        QVERIFY(desk.backend->perform(ripgrep.id, "remove", "grep").confirm);
        QVERIFY(desk.backend->perform(ripgrep.id, "remove", "grep", {}, true).close);
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"omarchy-pkg-drop ripgrep"});

        // The AUR only from its own row, the query on curl's input.
        const RootSearch::Candidate aur = sections[1].rows.value(0);
        QCOMPARE(aur.id, Backend::AurSearchId);
        QCOMPARE(aur.title, QString("Search the AUR for “grep”"));
        const Outcome asked = desk.backend->perform(aur.id, "open", "grep");
        QVERIFY(asked.push);
        QCOMPARE(asked.push->kind, QString("aur"));
        Support::FakePlatform::Call curl;
        for (const auto &call : desk.platform.ran)
            if (call.program == "curl")
                curl = call;
        QCOMPARE(curl.input, QByteArray("grep"));
        QVERIFY(!curl.arguments.join(' ').contains("grep"));
        QVERIFY(curl.arguments.contains("arg@-"));
        sections = desk.backend->sections(*asked.push, QString(), "all");
        QCOMPARE(sections.value(0).rows.size(), 3);
        QCOMPARE(sections[0].rows[0].title, QString("lighthouse-bin"));
        QCOMPARE(sections[0].rows[0].typeLabel, QString("AUR · 128 votes"));
        desk.backend->perform(sections[0].rows[0].id, "install", QString());
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"omarchy-pkg-aur-add lighthouse-bin"});

        // The AUR can't be reached: the view says so.
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "curl")
                return Support::FakePlatform::Answer{7, {}, "curl: (7) Failed to connect"};
            return std::nullopt;
        };
        const Outcome offline = desk.backend->perform(aur.id, "open", "tide");
        sections = desk.backend->sections(*offline.push, QString(), "all");
        QCOMPARE(sections.value(0).rows.value(0).title, QString("The AUR can't be reached"));
        QVERIFY(sections[0].rows[0].disabled);
        QVERIFY(desk.backend->actions(sections[0].rows[0].id).isEmpty());
    }

    void anAppIsUninstalledWithWhatItCameWith() {
        Desk desk;
        QVERIFY(Support::write(desk.dir.path() + "/applications/hey.desktop",
                               "[Desktop Entry]\nType=Application\nName=HEY\nExec=omarchy-launch-webapp https://app.hey.com\n"));
        desk.apps->reload();
        desk.backend->rebuild();
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "pacman" && call.arguments.value(0) == "-Qqo")
                return Support::FakePlatform::Answer{0, "chromium\n", {}};
            return std::nullopt;
        };
        const QList<RootSearch::Action> actions = desk.backend->actions("app:chromium");
        bool offered = false;
        for (const RootSearch::Action &a : actions)
            offered |= a.id == "uninstall";
        QVERIFY(offered);
        const Outcome ask = desk.backend->perform("app:chromium", "uninstall", QString());
        QVERIFY(ask.confirm);
        QCOMPARE(ask.confirm->title, QString("Uninstall Chromium?"));
        QVERIFY(desk.platform.ran.isEmpty());
        QVERIFY(desk.backend->perform("app:chromium", "uninstall", QString(), {}, true).close);
        QCOMPARE(desk.platform.ran.value(0).arguments,
                 (QStringList{"-Qqo", "--", desk.dir.path() + "/applications/chromium.desktop"}));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"omarchy-pkg-drop chromium"});

        // Omarchy's web apps are Omarchy's to remove.
        QCOMPARE(desk.backend->perform("app:hey", "uninstall", QString()).confirm->title, QString("Remove HEY?"));
        desk.backend->perform("app:hey", "uninstall", QString(), {}, true);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-webapp-remove"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"hey"});

        // A launcher no package owns says so.
        desk.platform.respond = [](const Support::FakePlatform::Call &) -> std::optional<Support::FakePlatform::Answer> {
            return Support::FakePlatform::Answer{1, {}, "error: No package owns it"};
        };
        desk.backend->perform("app:btop", "uninstall", QString(), {}, true);
        QCOMPARE(desk.platform.lastOsd(), QString("btop isn't part of a package"));
    }

    void sshHostsOpenInATerminal() {
        Desk desk;
        QVERIFY(Support::write(desk.dir.path() + "/home/.ssh/config",
                               "Host harbour\n  HostName harbour.example.org\n  User ada\nHost lighthouse\n  HostName 10.0.0.12\n"
                               "  Port 2222\nHost *\n  ServerAliveInterval 30\n"));
        const Outcome opened = desk.backend->perform("builtin:ssh-hosts", "open", QString());
        QVERIFY(opened.push);
        const auto rows = desk.backend->sections(*opened.push, QString(), "all").value(0).rows;
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].id, Backend::SshPrefix + "harbour");
        QCOMPARE(rows[0].subtitle, QString("ada@harbour.example.org"));
        QCOMPARE(rows[1].subtitle, QString("10.0.0.12:2222"));
        QCOMPARE(desk.backend->sections(*opened.push, "10.0", "all").value(0).rows.value(0).title, QString("lighthouse"));
        QVERIFY(desk.backend->perform(rows[0].id, "open", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-terminal"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"--", "ssh", "harbour"}));
    }

    void theSelectionIsReadFromThePrimarySelection() {
        Desk desk;
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste" && call.arguments.contains("--list-types"))
                return Support::FakePlatform::Answer{0, "text/uri-list\ntext/plain\n", {}};
            if (call.program == "wl-paste")
                return Support::FakePlatform::Answer{0, "file:///home/ada/notes.md\n", {}};
            return std::nullopt;
        };
        Backend::Subject read;
        bool done = false;
        desk.backend->readSelection(true, [&](const Backend::Subject &subject) {
            read = subject;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(read.kind, QString("files"));
        QCOMPARE(runsOf(desk.platform, "wl-paste").value(1), QString("--primary --no-newline --type text/uri-list|"));
        // No copy shortcut for what was there.
        QVERIFY(desk.platform.started.isEmpty());
    }

    void withNothingSelectedTheCopyShortcutIsTriedButNeverOnATerminal() {
        Desk desk;
        // Primary holds nothing.
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste" && call.arguments.contains("--primary"))
                return Support::FakePlatform::Answer{1, {}, "No selection"};
            if (call.program == "wl-paste" && call.arguments.contains("--list-types"))
                return Support::FakePlatform::Answer{0, "text/plain\n", {}};
            if (call.program == "wl-paste")
                return Support::FakePlatform::Answer{0, "what was copied before", {}};
            return std::nullopt;
        };
        desk.fake->answers["activewindow"] = "{\"class\":\"foot\"}";
        bool done = false;
        Backend::Subject read{"x", "text"};
        desk.backend->readSelection(true, [&](const Backend::Subject &subject) {
            read = subject;
            done = true;
        });
        QTRY_VERIFY(done);
        QVERIFY(read.text.isEmpty());
        QVERIFY(desk.platform.started.isEmpty());

        // Another app is sent Ctrl+C; its copy is the selection, kept out of
        // Clipboard History, and the clipboard is put back.
        desk.fake->answers["activewindow"] = "{\"class\":\"chromium\"}";
        done = false;
        desk.backend->readSelection(true, [&](const Backend::Subject &subject) {
            read = subject;
            done = true;
        });
        QTRY_COMPARE(desk.platform.lastStarted().program, QString("wtype"));
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"-M", "ctrl", "-k", "c", "-m", "ctrl"}));
        QVERIFY(!done);
        desk.backend->recordClipboard(copied("the selected words"));
        QTRY_VERIFY(done);
        QCOMPARE(read.text, QString("the selected words"));
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(0), QString("--type text/plain|what was copied before"));
        QTest::qWait(50);
        QVERIFY(desk.clipboard->entries().isEmpty());
        // The pause after it runs out without asking again.
        desk.platform.flush();

        // Nothing copied: after the pause the clipboard is as it was.
        done = false;
        read = {"x", "text"};
        desk.backend->readSelection(true, [&](const Backend::Subject &subject) {
            read = subject;
            done = true;
        });
        QTRY_COMPARE(desk.platform.waiting.size(), 1);
        desk.platform.flush();
        QTRY_VERIFY(done);
        QVERIFY(read.text.isEmpty());
        QCOMPARE(runsOf(desk.platform, "wl-copy").size(), 1);
    }

    void aCopyIsRecordedWithTheAppInFrontUnlessItIsIgnored() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{\"class\":\"chromium\",\"address\":\"0x1\"}";
        desk.backend->recordClipboard(copied("https://omarchy.org"));
        QTRY_COMPARE(desk.clipboard->entries().size(), 1);
        QCOMPARE(desk.clipboard->entries()[0].source->name, QString("Chromium"));
        QCOMPARE(desk.clipboard->entries()[0].source->appId, QString("chromium"));

        Config config;
        config.clipboardIgnore = {"Chromium"};
        desk.backend->setConfig(config);
        desk.backend->recordClipboard(copied("a password"));
        QTest::qWait(50);
        QCOMPARE(desk.clipboard->entries().size(), 1);
        config.clipboardHistory = false;
        config.clipboardIgnore = {};
        desk.backend->setConfig(config);
        desk.backend->recordClipboard(copied("off"));
        QTest::qWait(50);
        QCOMPARE(desk.clipboard->entries().size(), 1);
    }

    void emojiAndSymbolsPastesTheEmojiInTheToneInUseAndLearnsIt() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{\"class\":\"foot\"}";
        const Outcome opened = desk.backend->perform("builtin:emoji-picker", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("emoji"));
        auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sectionIds(sections).value(0), QString("emoji-group-0"));
        QCOMPARE(sections.size(), 9);
        QCOMPARE(desk.backend->emojiGroups().size(), 9);
        QCOMPARE(sectionIds(desk.backend->sections(*opened.push, QString(), "Flags")), QStringList{"emoji-group-0"});

        // The tone is offered on every emoji and changes the ones that take it.
        const QString wave = QString::fromUtf8("emoji:👋");
        QCOMPARE(desk.backend->candidate(wave)->subtitle, QString("People & Body"));
        const Outcome toned = desk.backend->perform(wave, "tone:medium", QString());
        QCOMPARE(toned.toast->title, QString("Skin tone set"));
        QCOMPARE(desk.emoji->tone(), QString("medium"));
        QCOMPARE(desk.backend->sections(*opened.push, "waving hand", "all").value(0).rows.value(0).glyph,
                 QString::fromUtf8("👋🏽"));

        // ↵ pastes it through wl-copy's input and the terminal's keys, and
        // it comes back under Recently Used.
        desk.backend->refresh();
        QTRY_COMPARE(desk.backend->actions(wave).value(0).title, QString("Paste to foot"));
        QVERIFY(desk.backend->perform(wave, "open", "wave").close);
        QCOMPARE(runsOf(desk.platform, "wl-copy"), QStringList{QString::fromUtf8("|👋🏽")});
        QTRY_COMPARE(desk.platform.lastStarted().arguments.join(' '), QString("-M ctrl -M shift -k v -m shift -m ctrl"));
        sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sectionIds(sections).value(0), QString("emoji-recent"));
        QCOMPARE(sections[0].rows.value(0).id, wave);
        QCOMPARE(desk.emoji->items().value(QString::fromUtf8("👋")).searchTerms.value(0).term, QString("wave"));

        // The name, a pin, and forgetting it again.
        QCOMPARE(desk.backend->perform(wave, "copy-name", QString()).hud, QString("Copied to Clipboard"));
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(1), QString("|Waving Hand"));
        QCOMPARE(desk.backend->perform(wave, "pin", QString()).toast->title, QString("Pinned"));
        QCOMPARE(sectionIds(desk.backend->sections(*opened.push, QString(), "all")).mid(0, 2),
                 QStringList({"emoji-pinned", "emoji-group-0"}));
        QCOMPARE(desk.backend->actions(wave).value(3).id, QString("unpin"));
        QVERIFY(desk.backend->perform(wave, "clear-recent", QString()).confirm);
        QVERIFY(!desk.emoji->items().isEmpty());
        QCOMPARE(desk.backend->perform(wave, "clear-recent", QString(), {}, true).toast->title,
                 QString("Recently Used cleared"));
        QVERIFY(desk.emoji->items().isEmpty());
        QCOMPARE(desk.backend->about(wave).value(3), qMakePair(QString("Code Points"), QString("U+1F44B U+1F3FD")));
        QVERIFY(!desk.backend->perform(QString::fromUtf8("emoji:no such"), "open", QString()).close);
    }

    void clipboardHistoryListsEntriesAndPastesThem() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{\"class\":\"foot\"}";
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        desk.clipboard->record(copied("https://omarchy.org"), now - 60000);
        desk.clipboard->record(copied("file:///tmp/a%20b.txt"), now - 30000);
        desk.clipboard->record(copied("hello"), now);

        const Outcome opened = desk.backend->perform("builtin:clipboard-history", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("clipboard"));
        auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sectionIds(sections), QStringList{"clipboard-today"});
        QCOMPARE(sections[0].rows.size(), 3);
        QCOMPARE(sections[0].rows[0].title, QString("hello"));
        QCOMPARE(sections[0].rows[1].title, QString("a b.txt"));
        QCOMPARE(desk.backend->sections(*opened.push, QString(), "link").value(0).rows.size(), 1);
        QCOMPARE(desk.backend->sections(*opened.push, "omarchy", "all").value(0).rows.size(), 1);

        const QString hello = sections[0].rows[0].id;
        desk.backend->refresh();
        QTRY_COMPARE(desk.backend->actions(hello).value(0).title, QString("Paste to foot"));
        QCOMPARE(desk.backend->about(hello).value(0), qMakePair(QString("Content type"), QString("Text")));

        // ↵ pastes: the text on wl-copy's input, then the terminal's keys.
        QVERIFY(desk.backend->perform(hello, "open", QString()).close);
        QCOMPARE(runsOf(desk.platform, "wl-copy"), QStringList{"|hello"});
        QTRY_COMPARE(desk.platform.lastStarted().arguments.join(' '), QString("-M ctrl -M shift -k v -m shift -m ctrl"));
        // It comes back from the watcher as Omago's own: moved up, not counted.
        desk.backend->recordClipboard(copied("hello"));
        QTest::qWait(50);
        QCOMPARE(desk.clipboard->entries()[0].copyCount, 1);

        // A file list keeps its type, and goes as plain text when asked.
        const QString file = sections[0].rows[1].id;
        QCOMPARE(desk.backend->actions(file).value(2).id, QString("paste-plain"));
        const Outcome copiedFile = desk.backend->perform(file, "copy", QString());
        QCOMPARE(copiedFile.hud, QString("Copied to Clipboard"));
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(1), QString("--type text/uri-list|file:///tmp/a%20b.txt"));
        desk.backend->perform(file, "paste-plain", QString());
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(2), QString("--type text/plain|/tmp/a b.txt"));

        // Pins and deletes stay in the window.
        const Outcome pinned = desk.backend->perform(hello, "pin", QString());
        QVERIFY(!pinned.close);
        QCOMPARE(desk.backend->sections(*opened.push, QString(), "all").value(0).id, QString("clipboard-pinned"));
        QVERIFY(desk.backend->perform(file, "delete-entry", QString()).toast);
        QCOMPARE(desk.clipboard->entries().size(), 2);
        QVERIFY(desk.backend->perform(hello, "delete-all-entries", QString()).confirm);
        desk.backend->perform(hello, "delete-all-entries", QString(), {}, true);
        QCOMPARE(desk.clipboard->entries().size(), 1);
    }

    void anImageGoesBackWithItsTypeAndCanBeRead() {
        Desk desk;
        const QString path = desk.clipboard->directory() + "/abc.png";
        Support::write(path, "PNGDATA");
        ClipboardHistory::Observation image;
        image.type = "image";
        image.path = path;
        image.mime = "image/png";
        image.hash = "abc";
        desk.clipboard->record(image, QDateTime::currentMSecsSinceEpoch());
        const QString id = RootSearch::ClipboardPrefix + desk.clipboard->entries()[0].id;
        QVERIFY(desk.backend->clipboardDetail(id));
        QCOMPARE(desk.backend->clipboardDetail(id)->image, path);

        desk.backend->perform(id, "copy", QString());
        QCOMPARE(runsOf(desk.platform, "wl-copy"), QStringList{"--type image/png|PNGDATA"});

        desk.platform.answers["tesseract"] = {0, "Tide tables\n\n", {}};
        QVERIFY(desk.backend->perform(id, "copy-image-text", QString()).close);
        QCOMPARE(runsOf(desk.platform, "tesseract"), QStringList{path + " stdout|"});
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(1), QString("|Tide tables"));

        desk.platform.answers["zbarimg"] = {4, {}, {}};
        desk.backend->perform(id, "copy-qr-code", QString());
        QCOMPARE(desk.platform.lastOsd(), QString("No QR code found"));

        // A file outside the history's folder is never read.
        ClipboardHistory::Observation stray = image;
        stray.path = desk.dir.path() + "/elsewhere.png";
        stray.hash = "stray";
        Support::write(stray.path, "SECRET");
        desk.clipboard->record(stray, QDateTime::currentMSecsSinceEpoch());
        const Outcome refused = desk.backend->perform(RootSearch::ClipboardPrefix + desk.clipboard->entries()[0].id, "copy",
                                                      QString());
        QVERIFY(refused.toast && refused.toast->failure);
    }

    void pasteSequentiallyGoesThroughTheLaterCopiesOneByOne() {
        Desk desk;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (const char *text : {"first", "second", "third"})
            desk.clipboard->record(copied(text), now - 1000 + desk.clipboard->entries().size());
        QCOMPARE(desk.clipboard->entries()[0].text, QString("third"));
        const QString first = RootSearch::ClipboardPrefix + desk.clipboard->entries()[2].id;

        const Outcome started = desk.backend->perform(first, "paste-sequence", QString());
        QVERIFY(started.close);
        QCOMPARE(started.hud, QString("2 more to paste with Paste Next"));
        QVERIFY(desk.backend->perform("builtin:paste-next", "open", QString()).close);
        QVERIFY(desk.backend->perform("builtin:paste-next", "open", QString()).close);
        QCOMPARE(runsOf(desk.platform, "wl-copy"), (QStringList{"|first", "|second", "|third"}));
        const Outcome done = desk.backend->perform("builtin:paste-next", "open", QString());
        QVERIFY(done.toast && done.toast->failure);
        QCOMPARE(done.toast->title, QString("Nothing to paste next"));
    }

    void snippetsPasteWithTheirPlaceholdersFilledIn() {
        Desk desk;
        desk.fake->answers["activewindow"] = "{\"class\":\"chromium\"}";
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        desk.clipboard->record(copied("older"), now - 1000);
        desk.clipboard->record(copied("newest"), now);
        Support::write(desk.paths.snippets() + "/reply.md",
                       "---\nname: Reply\nkeyword: ;re\n---\nHi {argument name=\"Name\"}, {clipboard} / {clipboard offset=1}{cursor}!\n");
        Support::write(desk.paths.snippets() + "/quote.md", "> {selection}\n");
        desk.snippets->rescan();
        QTRY_VERIFY(desk.backend->candidate("snippet:reply.md"));

        // Its keyword finds it first, as an alias does; its argument is a pill.
        QCOMPARE(desk.backend->sections(View{}, ";re", "all").value(0).rows.value(0).id, QString("snippet:reply.md"));
        QCOMPARE(desk.backend->candidate("snippet:reply.md")->arguments.value(0).name, QString("Name"));
        desk.backend->refresh();
        QTRY_COMPARE(desk.backend->actions("snippet:reply.md").value(0).title, QString("Paste to Chromium"));

        // Without the argument nothing is pasted.
        const Outcome missing = desk.backend->perform("snippet:reply.md", "open", ";re");
        QVERIFY(missing.toast && missing.toast->failure);
        QVERIFY(!desk.platform.used("wl-copy"));

        // ↵ pastes it filled in, then steps back to {cursor}.
        QVERIFY(desk.backend->perform("snippet:reply.md", "open", ";re", {{"Name", "Ada"}}).close);
        QCOMPARE(runsOf(desk.platform, "wl-copy"), QStringList{"|Hi Ada, newest / older!"});
        QTRY_COMPARE(desk.platform.lastStarted().arguments.join(' '), QString("-M shift -k Insert -m shift -k Left"));
        QVERIFY(desk.frecency->items().contains("snippet:reply.md"));

        // The selection is read only for a snippet that uses it.
        QVERIFY(!desk.platform.used("wl-paste"));
        desk.platform.answers["wl-paste"] = {0, "picked words", {}};
        QCOMPARE(desk.backend->perform("snippet:quote.md", "copy", QString()).hud, QString("Copied to Clipboard"));
        QCOMPARE(desk.platform.last("wl-paste").arguments, QStringList({"--primary", "--no-newline"}));
        QCOMPARE(runsOf(desk.platform, "wl-copy").value(1), QString("|> picked words"));

        // Search Snippets lists them by name, the text as written beside.
        const Outcome view = desk.backend->perform("builtin:search-snippets", "open", QString());
        QVERIFY(view.push);
        QCOMPARE(view.push->kind, QString("snippets"));
        const auto rows = desk.backend->sections(*view.push, QString(), "all").value(0).rows;
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].title, QString("quote"));
        QCOMPARE(desk.backend->sections(*view.push, "rep", "all").value(0).rows.value(0).title, QString("Reply"));
        QVERIFY(desk.backend->clipboardDetail("snippet:reply.md")->text.startsWith("Hi {argument name=\"Name\"}"));

        // Deleting asks first.
        QVERIFY(desk.backend->perform("snippet:quote.md", "delete-snippet", QString()).confirm);
        QVERIFY(QFile::exists(desk.paths.snippets() + "/quote.md"));
        QCOMPARE(desk.backend->perform("snippet:quote.md", "delete-snippet", QString(), {}, true).toast->title,
                 QString("Snippet deleted"));
        QVERIFY(!QFile::exists(desk.paths.snippets() + "/quote.md"));
    }

    void filesAreFoundInTheRootAndInTheirView() {
        Desk desk;
        const QString home = desk.dir.path() + "/home";
        Support::write(home + "/Documents/report.pdf", "%PDF-1.4\n");
        Support::write(home + "/Documents/notes.md", "# Notes\n");
        Support::write(home + "/Work/omago/.git/HEAD", "ref: refs/heads/main\n");
        Support::write(home + "/Work/omago/README.md", "# Omago\n");
        const QString when = QDateTime::currentDateTimeUtc().addSecs(-3600).toString(Qt::ISODateWithMs);
        Support::write(home + "/.local/share/recently-used.xbel",
                       ("<xbel version=\"1.0\"><bookmark href=\"file://" + home + "/Documents/notes.md\" visited=\"" + when
                        + "\"/></xbel>\n")
                           .toUtf8());
        desk.files->rebuild();
        desk.files->wait();
        // GTK's list is followed once it is there.
        View view;
        view.kind = "files";
        QTRY_COMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.size(), 1);
        // A git repository is a project, in the root search as a command is.
        const QString project = Files::ProjectPrefix + home + "/Work/omago";
        QTRY_VERIFY(desk.backend->candidate(project));
        QCOMPARE(desk.backend->candidate(project)->subtitle, QString("~/Work"));

        // From three letters, up to five files below the results.
        View root;
        desk.backend->searchFiles(root, "re", "all");
        QVERIFY(!sectionIds(desk.backend->sections(root, "re", "all")).contains("files"));
        desk.backend->searchFiles(root, "report", "all");
        QTRY_VERIFY(sectionIds(desk.backend->sections(root, "report", "all")).contains("files"));
        QList<RootSearch::Section> sections = desk.backend->sections(root, "report", "all");
        QCOMPARE(sectionIds(sections).indexOf("files") + 1, sectionIds(sections).indexOf("fallback-commands"));
        const RootSearch::Section found = sections.at(sectionIds(sections).indexOf("files"));
        QCOMPARE(found.title, QString("Files"));
        const QString report = Files::Prefix + home + "/Documents/report.pdf";
        QCOMPARE(found.rows.constFirst().id, report);
        QCOMPARE(found.rows.constFirst().subtitle, QString("~/Documents"));
        // A project is among the results already, not again as a folder.
        desk.backend->searchFiles(root, "omago", "all");
        QTRY_VERIFY(!desk.backend->sections(root, "omago", "all").isEmpty());
        for (const RootSearch::Section &section : desk.backend->sections(root, "omago", "all"))
            for (const RootSearch::Candidate &row : section.rows)
                QVERIFY2(row.id != Files::Prefix + home + "/Work/omago", qPrintable(section.id));
        // Not for a shell command, nor under another root filter.
        desk.backend->searchFiles(root, "> report", "all");
        QVERIFY(!sectionIds(desk.backend->sections(root, "> report", "all")).contains("files"));

        // Search Files: what was opened lately, then what is typed.
        const Outcome opened = desk.backend->perform("builtin:search-files", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("files"));
        view = *opened.push;
        desk.backend->searchFiles(view, QString(), "all");
        sections = desk.backend->sections(view, QString(), "all");
        QCOMPARE(sectionIds(sections), QStringList{"recent"});
        QCOMPARE(sections.constFirst().title, QString("Recent Files"));
        QCOMPARE(sections.constFirst().rows.size(), 1);
        QCOMPARE(sections.constFirst().rows.constFirst().title, QString("notes.md"));
        QCOMPARE(sections.constFirst().rows.constFirst().typeLabel, QString("1 h ago"));
        desk.backend->searchFiles(view, "o", "pdfs");
        QTRY_COMPARE(desk.backend->sections(view, "o", "pdfs").value(0).rows.size(), 1);
        QCOMPARE(desk.backend->sections(view, "o", "pdfs").constFirst().rows.constFirst().id, report);
        // A typed path lists the folder, the names that start so first.
        desk.backend->searchFiles(view, "~/Documents/", "all");
        sections = desk.backend->sections(view, "~/Documents/", "all");
        QCOMPARE(sectionIds(sections), QStringList{"folder"});
        QCOMPARE(sections.constFirst().title, QString("~/Documents"));
        QCOMPARE(sections.constFirst().rows.size(), 2);
        QCOMPARE(desk.backend->sections(view, "~/Documents/RE", "all").constFirst().rows.constFirst().title, QString("report.pdf"));
        QCOMPARE(desk.backend->sections(view, "~/Work/omago/", "all").constFirst().rows.size(), 1);
        QCOMPARE(desk.backend->sections(view, "~/Work/omago/.g", "all").constFirst().rows.constFirst().title, QString(".git"));
        // Tab on a folder lists it in a view of its own.
        const Outcome browse = desk.backend->perform(Files::Prefix + home + "/Documents", "browse", QString());
        QVERIFY(browse.push);
        QCOMPARE(browse.push->kind, QString("files"));
        QCOMPARE(browse.push->value, QString("~/Documents/"));

        // The detail: what the file is, and the start of a text.
        const auto detail = desk.backend->clipboardDetail(Files::Prefix + home + "/Documents/notes.md");
        QVERIFY(detail);
        QCOMPARE(detail->category, QString("text"));
        QCOMPARE(detail->text, QString("# Notes\n"));
        QCOMPARE(desk.backend->about(report).value(0), qMakePair(QString("Name"), QString("report.pdf")));
        QCOMPARE(desk.backend->filesStatus(), QString("ready"));
    }

    void aFileIsOpenedCopiedSharedAndTrashed() {
        Desk desk;
        const QString home = desk.dir.path() + "/home";
        const QString path = home + "/Documents/report.pdf";
        Support::write(path, "%PDF-1.4\n");
        Support::write(home + "/Work/omago/.git/HEAD", "ref: refs/heads/main\n");
        const QString id = Files::Prefix + path;
        QStringList ids;
        for (const RootSearch::Action &action : desk.backend->actions(id))
            ids << action.id + " " + action.shortcut;
        QCOMPARE(ids, QStringList({"open ↵", "show-in-file-manager Ctrl ↵", "open-with Ctrl O", "open-in-editor Ctrl E",
                                   "open-terminal ", "copy-path Ctrl Shift C", "copy-name ", "copy-file ", "share ",
                                   "favorite-add Ctrl Shift F", "set-alias ", "move-to-trash Ctrl D"}));

        // Opened with its app, and then it is recent, Omago's own.
        QVERIFY(desk.backend->perform(id, "open", "rep").close);
        QCOMPARE(desk.platform.lastStarted().program, QString("xdg-open"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{path});
        View view;
        view.kind = "files";
        QCOMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.value(0).id, id);
        QVERIFY(desk.backend->perform(id, "open-terminal", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-terminal"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"--dir=" + home + "/Documents"});
        QVERIFY(desk.backend->perform(id, "share", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-menu-share"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList({"file", path}));
        QVERIFY(desk.backend->perform(id, "show-in-file-manager", QString()).close);
        QVERIFY(desk.platform.lastStarted().arguments.contains("array:string:" + QUrl::fromLocalFile(path).toString()));
        // A project opens in the editor; a terminal opens in it.
        const QString project = Files::ProjectPrefix + home + "/Work/omago";
        QVERIFY(desk.backend->perform(project, "open", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-editor"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{home + "/Work/omago"});
        QVERIFY(desk.backend->perform(project, "open-terminal", QString()).close);
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{"--dir=" + home + "/Work/omago"});

        // Its path on standard input, never in wl-copy's arguments; the file
        // as file managers copy one.
        QCOMPARE(desk.backend->perform(id, "copy-path", QString()).hud, QString("Copied to Clipboard"));
        QCOMPARE(runsOf(desk.platform, "wl-copy").constLast(), "|" + path);
        desk.backend->perform(id, "copy-name", QString());
        QCOMPARE(runsOf(desk.platform, "wl-copy").constLast(), QString("|report.pdf"));
        desk.backend->perform(id, "copy-file", QString());
        QCOMPARE(runsOf(desk.platform, "wl-copy").constLast(),
                 "--type text/uri-list|" + QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded) + "\r\n");

        // A favourite file is listed as commands are, while it is there.
        desk.backend->perform(id, "favorite-add", QString());
        QTRY_VERIFY(sectionIds(desk.backend->sections(View(), QString(), "all")).contains("favorites"));
        QCOMPARE(desk.backend->sections(View(), QString(), "all").constFirst().rows.constFirst().id, id);

        // The trash asks first, and can be undone.
        QVERIFY(desk.backend->perform(id, "move-to-trash", QString()).confirm);
        // The trash in the test's own folder: the home trash, as the file
        // is on the same disk as that home.
        QDir().mkpath(desk.dir.path() + "/data");
        const QByteArray home0 = qgetenv("HOME"), data0 = qgetenv("XDG_DATA_HOME");
        qputenv("HOME", desk.dir.path().toUtf8());
        qputenv("XDG_DATA_HOME", (desk.dir.path() + "/data").toUtf8());
        const Outcome trashed = desk.backend->perform(id, "move-to-trash", QString(), {}, true);
        qputenv("HOME", home0);
        qputenv("XDG_DATA_HOME", data0);
        QVERIFY2(trashed.toast && !trashed.toast->failure, qPrintable(trashed.toast ? trashed.toast->title : QString()));
        QCOMPARE(trashed.toast->title, QString("Moved to Trash"));
        QVERIFY(!QFile::exists(path));
        QVERIFY(QFile::exists(desk.dir.path() + "/data/Trash/files/report.pdf"));
        QVERIFY(QFile::exists(desk.dir.path() + "/data/Trash/info/report.pdf.trashinfo"));
        QTRY_VERIFY(!sectionIds(desk.backend->sections(View(), QString(), "all")).contains("favorites"));
        QCOMPARE(desk.backend->perform(id, "open", QString()).toast->title, path + " no longer exists");
        trashed.toast->actions.constFirst().run();
        QVERIFY(QFile::exists(path));
        QVERIFY(!QFile::exists(desk.dir.path() + "/data/Trash/info/report.pdf.trashinfo"));
        QTRY_VERIFY(sectionIds(desk.backend->sections(View(), QString(), "all")).contains("favorites"));
    }

    void openWithListsTheAppsForTheFile() {
        Desk desk;
        const QString path = desk.dir.path() + "/home/report.pdf";
        Support::write(path, "%PDF-1.4\n");
        const Outcome opened = desk.backend->perform(Files::Prefix + path, "open-with", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("open-with"));
        QCOMPARE(opened.push->title, QString("Open “report.pdf” With"));
        // The default first, then the others that open PDFs; then any app
        // that takes files.
        QList<RootSearch::Section> sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sectionIds(sections), QStringList({"recommended", "other-apps"}));
        QStringList titles;
        for (const RootSearch::Candidate &row : sections[0].rows)
            titles << row.title;
        QCOMPARE(titles, QStringList({"Zathura", "Papers"}));
        titles.clear();
        for (const RootSearch::Candidate &row : sections[1].rows)
            titles << row.title;
        QCOMPARE(titles, QStringList({"Chromium", "Folio"}));
        QCOMPARE(desk.backend->sections(*opened.push, "pap", "all").constFirst().rows.constFirst().title, QString("Papers"));
        QCOMPARE(desk.backend->actions(Backend::OpenWithPrefix + "papers").constFirst().title, QString("Open with Papers"));
        QVERIFY(desk.backend->perform(Backend::OpenWithPrefix + "papers", "open", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("uwsm-app"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList({"--", "gtk-launch", "--", "papers.desktop", path}));
        // Opened from Omago, so recent.
        View view;
        view.kind = "files";
        QCOMPARE(desk.backend->sections(view, QString(), "all").value(0).rows.value(0).id, Files::Prefix + path);
    }

    void theFileIndexCanBeTurnedOff() {
        Desk desk;
        const QString home = desk.dir.path() + "/home";
        Support::write(home + "/report.pdf", "%PDF-1.4\n");
        Support::write(home + "/Work/omago/.git/HEAD", "x\n");
        desk.files->rebuild();
        desk.files->wait();
        QTRY_VERIFY(QFile::exists(desk.paths.cache + "/files.idx"));
        const QString project = Files::ProjectPrefix + home + "/Work/omago";
        auto listed = [&desk](const QString &query, const QString &id) {
            for (const RootSearch::Section &section : desk.backend->sections(View(), query, "all"))
                for (const RootSearch::Candidate &row : section.rows)
                    if (row.id == id)
                        return true;
            return false;
        };
        QTRY_VERIFY(listed("omago", project));
        Config config;
        config.filesIndex = false;
        desk.backend->setConfig(config);
        QVERIFY(!QFile::exists(desk.paths.cache + "/files.idx"));
        QCOMPARE(desk.backend->filesStatus(), QString("off"));
        desk.backend->searchFiles(View(), "report", "all");
        QVERIFY(!sectionIds(desk.backend->sections(View(), "report", "all")).contains("files"));
        QTRY_VERIFY(!listed("omago", project));
        // A typed path still lists a folder.
        View view;
        view.kind = "files";
        QCOMPARE(desk.backend->sections(view, "~/", "all").constFirst().rows.size(), 2);
        // Files only in their own view.
        config.filesIndex = true;
        config.filesInRoot = false;
        desk.backend->setConfig(config);
        desk.files->wait();
        desk.backend->searchFiles(View(), "report", "all");
        QTest::qWait(100);
        QVERIFY(!sectionIds(desk.backend->sections(View(), "report", "all")).contains("files"));
        desk.backend->searchFiles(view, "report", "all");
        QTRY_COMPARE(desk.backend->sections(view, "report", "all").value(0).rows.size(), 1);
        QVERIFY(!listed("omago", project));
    }

    void snippetsAreWrittenInTheWindowFromTheSelectionOrFromACopy() {
        Desk desk;
        // Its name, keyword and text are asked in a form.
        QVERIFY(desk.backend->candidate("builtin:create-snippet")->arguments.isEmpty());
        const Outcome form = desk.backend->perform("builtin:create-snippet", "open", QString());
        QVERIFY(form.push);
        QCOMPARE(form.push->kind, QString("snippet-form"));
        QCOMPARE(form.push->commandId, QString("builtin:create-snippet"));
        QCOMPARE(form.push->value, QString());
        QCOMPARE(form.push->fields.value("text"), QString());
        QCOMPARE(form.push->focus, QString());

        QCOMPARE(desk.backend->saveSnippet("builtin:create-snippet", " ", ";pr", "Hello").toast->title, QString("Fill in “Name” first"));
        QCOMPARE(desk.backend->saveSnippet("builtin:create-snippet", "Pull Request", ";pr", "\n").toast->title,
                 QString("Fill in “Snippet” first"));
        const Outcome saved = desk.backend->saveSnippet("builtin:create-snippet", "Pull Request", " ;pr ", "Hello {cursor}\nBye");
        QVERIFY(saved.back);
        QVERIFY(!saved.close);
        QCOMPARE(saved.select, QString("snippet:pull-request.md"));
        QCOMPARE(saved.toast->title, QString("Snippet saved"));
        const QString path = desk.paths.snippets() + "/pull-request.md";
        QCOMPARE(Support::read(path), QByteArray("---\nname: Pull Request\nkeyword: ;pr\n---\nHello {cursor}\nBye\n"));
        QCOMPARE(QFile(path).permissions() & ~(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser),
                 QFile::Permissions());
        // A keyword finds one snippet.
        QCOMPARE(desk.backend->saveSnippet("builtin:create-snippet", "Other", ";PR", "x").toast->title,
                 QString("Pull Request already has the keyword ;PR"));
        QVERIFY(!QFile::exists(desk.paths.snippets() + "/other.md"));

        // Edited in the same form, which starts in its text.
        QTRY_VERIFY(desk.backend->candidate("snippet:pull-request.md"));
        const Outcome edit = desk.backend->perform("snippet:pull-request.md", "edit-snippet", QString());
        QVERIFY(edit.push);
        QCOMPARE(edit.push->kind, QString("snippet-form"));
        QCOMPARE(edit.push->title, QString("Edit Snippet"));
        QCOMPARE(edit.push->commandId, QString("snippet:pull-request.md"));
        QCOMPARE(edit.push->value, QString("Pull Request"));
        QCOMPARE(edit.push->fields.value("keyword"), QString(";pr"));
        QCOMPARE(edit.push->fields.value("text"), QString("Hello {cursor}\nBye"));
        QCOMPARE(edit.push->focus, QString("text"));
        bool shortcut = false;
        for (const RootSearch::Action &action : desk.backend->actions("snippet:pull-request.md"))
            shortcut = shortcut || (action.id == "edit-snippet" && action.shortcut == "Ctrl E");
        QVERIFY(shortcut);
        // Its own keyword is no other's; the file keeps its name.
        const Outcome again = desk.backend->saveSnippet("snippet:pull-request.md", "Pull Request, Short", ";pr", "Hi");
        QCOMPARE(again.select, QString("snippet:pull-request.md"));
        QCOMPARE(Support::read(path), QByteArray("---\nname: Pull Request, Short\nkeyword: ;pr\n---\nHi\n"));
        QCOMPARE(QDir(desk.paths.snippets()).entryList(QDir::Files), QStringList{"pull-request.md"});
        // One deleted while it was being edited is written anew.
        QVERIFY(QFile::remove(path));
        desk.snippets->rescan();
        QCOMPARE(desk.backend->saveSnippet("snippet:pull-request.md", "Pull Request", "", "Back").select,
                 QString("snippet:pull-request.md"));
        QCOMPARE(Support::read(path), QByteArray("---\nname: Pull Request\n---\nBack\n"));

        // The editor is still there for those who want it.
        QTRY_VERIFY(desk.backend->candidate("snippet:pull-request.md"));
        QVERIFY(desk.backend->perform("snippet:pull-request.md", "open-in-editor", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-editor"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList{path});

        // What is selected becomes the text.
        desk.platform.answers["wl-paste"] = {0, "selected text", {}};
        QVERIFY(desk.backend->perform("builtin:save-selection-as-snippet", "open", QString(), {{"name", "Chosen"}}).close);
        QTRY_COMPARE(Support::read(desk.paths.snippets() + "/chosen.md"), QByteArray("---\nname: Chosen\n---\nselected text\n"));
        desk.platform.answers["wl-paste"] = {1, {}, {}};
        desk.backend->perform("builtin:save-selection-as-snippet", "open", QString(), {{"name", "Empty"}});
        QTest::qWait(50);
        QVERIFY(!QFile::exists(desk.paths.snippets() + "/empty.md"));

        // A copied text: its name asked for, then saved.
        desk.clipboard->record(copied("copied text"), QDateTime::currentMSecsSinceEpoch());
        const QString entry = RootSearch::ClipboardPrefix + desk.clipboard->entries().value(0).id;
        bool offered = false;
        for (const RootSearch::Action &action : desk.backend->actions(entry))
            offered = offered || action.id == "save-as-snippet";
        QVERIFY(offered);
        const Outcome ask = desk.backend->perform(entry, "save-as-snippet", QString());
        QVERIFY(ask.push);
        QCOMPARE(ask.push->kind, QString("input"));
        QCOMPARE(ask.push->action, QString("save-as-snippet"));
        QCOMPARE(desk.backend->perform(entry, "save-as-snippet", QString(), {{ask.push->argument, "From a Copy"}}).hud,
                 QString("Snippet saved"));
        QCOMPARE(Support::read(desk.paths.snippets() + "/from-a-copy.md"), QByteArray("---\nname: From a Copy\n---\ncopied text\n"));
    }

    void pasteAsPlainTextReadsTheClipboardAsText() {
        Desk desk;
        desk.platform.answers["wl-paste"] = {0, "<b>bold</b> words", {}};
        QVERIFY(desk.backend->perform("builtin:paste-plain-text", "open", QString()).close);
        QCOMPARE(runsOf(desk.platform, "wl-paste"), QStringList{"--no-newline --type text|"});
        QCOMPARE(runsOf(desk.platform, "wl-copy"), QStringList{"--type text/plain|<b>bold</b> words"});
        QTRY_COMPARE(desk.platform.lastStarted().program, QString("wtype"));

        desk.platform.answers["wl-paste"] = {1, {}, "Nothing is copied"};
        desk.backend->perform("builtin:paste-plain-text", "open", QString());
        QCOMPARE(desk.platform.lastOsd(), QString("There is no text on the clipboard"));
    }

    void aPickedColourComesBackAsASearch() {
        Desk desk;
        QSignalSpy reopened(desk.backend.get(), &Backend::reopen);
        desk.platform.answers["hyprpicker"] = {0, "#7AA2F7\n", {}};
        QVERIFY(desk.backend->perform("builtin:pick-color", "open", QString()).close);
        QVERIFY(reopened.isEmpty()); // only once the launcher is off the screen
        desk.platform.flush();
        QCOMPARE(reopened.size(), 1);
        QCOMPARE(reopened[0][0].toString(), QString("#7aa2f7"));
        // Escape in hyprpicker picks nothing.
        desk.platform.answers["hyprpicker"] = {0, "", {}};
        desk.backend->perform("builtin:pick-color", "open", QString());
        desk.platform.flush();
        QCOMPARE(reopened.size(), 1);
        // Omarchy's own colour row gives way to it.
        QVERIFY(!desk.backend->candidate("omarchy:trigger.capture.color"));
    }

    void switchThemeOpensOnTheCurrentThemeAndApplies() {
        Desk desk;
        const Outcome opened = desk.backend->perform("builtin:switch-theme", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("themes"));
        QCOMPARE(opened.push->select, QString("theme:nord"));
        QCOMPARE(desk.platform.ran.constLast().program, QString("omarchy-theme-switcher"));
        const auto rows = desk.backend->sections(*opened.push, QString(), "all").value(0).rows;
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.value(0).title, QString("Gruvbox"));
        QCOMPARE(rows.value(1).typeLabel, QString("Current"));
        QCOMPARE(rows.value(1).image, QString("/p/nord.png"));

        QVERIFY(desk.backend->perform("theme:gruvbox", "open", QString()).close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-theme-set"));
        QCOMPARE(desk.platform.lastStarted().arguments, QStringList({"gruvbox"}));
        // Omarchy's own theme row isn't listed beside it.
        QVERIFY(!desk.backend->candidate("omarchy:appearance.theme"));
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

    void aCalculationComesFirstAndCopyingKeepsIt() {
        Desk desk;
        const auto sections = desk.backend->sections(View{}, "2+2", "all");
        QCOMPARE(sectionIds(sections).value(0), QString("calculator"));
        QCOMPARE(sections[0].rows.value(0).title, QString("4"));
        QVERIFY(!sectionIds(desk.backend->sections(View{}, "2+2", "applications")).contains("calculator"));
        QVERIFY(!sectionIds(desk.backend->sections(View{}, "firefox", "all")).contains("calculator"));

        const QList<RootSearch::Action> actions = desk.backend->actions(RootSearch::CalculatorId, "2+2");
        QCOMPARE(actions.value(0).id, QString("copy-answer"));
        QVERIFY(desk.backend->actions(RootSearch::CalculatorId, "firefox").isEmpty());

        const Outcome outcome = desk.backend->perform(RootSearch::CalculatorId, "copy-answer", "2+2");
        QVERIFY(outcome.close);
        QCOMPARE(outcome.hud, QString("Copied to Clipboard"));
        QCOMPARE(desk.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(desk.platform.lastRan().arguments, QStringList());
        QCOMPARE(desk.platform.lastRan().input, QByteArray("4"));
        QCOMPARE(desk.calculator->history().size(), 1);
        QCOMPARE(desk.calculator->history().first().query, QString("2+2"));
        QCOMPARE(desk.calculator->history().first().result, QString("4"));
        QCOMPARE(desk.calculator->history().first().kind, QString("math"));

        desk.backend->perform(RootSearch::CalculatorId, "copy-question-answer", "6*7");
        QCOMPARE(desk.platform.lastRan().input, QByteArray("6*7 = 42"));
        QCOMPARE(desk.calculator->history().size(), 2);
    }

    void pastingTypesIntoTheWindowThatGetsTheKeyboard() {
        Desk desk;
        desk.holdKeyboard = true;
        desk.fake->answers["activewindow"] = "{\"address\":\"0xdeadbeef00\",\"class\":\"Alacritty\"}";
        QVERIFY(desk.backend->perform(RootSearch::CalculatorId, "paste-answer", "6*7").close);
        QCOMPARE(desk.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(desk.platform.lastRan().input, QByteArray("42"));
        // Nothing is typed while Omago still has the keyboard.
        QTRY_COMPARE(desk.released.size(), 1);
        QVERIFY(!desk.platform.used("wtype"));
        desk.released.takeFirst()();
        QTRY_VERIFY(desk.platform.used("wtype"));
        QCOMPARE(desk.platform.lastStarted().arguments,
                 (QStringList{"-M", "ctrl", "-M", "shift", "-k", "v", "-m", "shift", "-m", "ctrl"}));

        desk.holdKeyboard = false;
        desk.fake->answers["activewindow"] = "{\"address\":\"0xdeadbeef01\",\"class\":\"chromium\"}";
        desk.backend->perform(RootSearch::CalculatorId, "paste-answer", "6*7");
        QTRY_COMPARE(desk.platform.started.size(), 2);
        QCOMPARE(desk.platform.lastStarted().arguments, (QStringList{"-M", "shift", "-k", "Insert", "-m", "shift"}));
    }

    void keepCalculatingSearchesAgainWithTheAnswer() {
        Desk desk;
        const Outcome outcome = desk.backend->perform(RootSearch::CalculatorId, "keep-calculating", "6*7");
        QVERIFY(!outcome.close);
        QCOMPARE(outcome.query, std::optional<QString>("42"));
        QVERIFY(desk.calculator->history().isEmpty());
    }

    void calculatorHistoryListsUsedAnswersAndCanBeEmptied() {
        Desk desk;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        desk.backend->setClock([now] { return now; });
        desk.calculator->save({{}, "2+2", "4", "4", "math", 0}, now - 5 * 86400 * 1000LL);
        desk.calculator->save({{}, "6*7", "42", "42", "math", 0}, now);

        const Outcome opened = desk.backend->perform("builtin:calculator-history", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("calculator-history"));
        const auto sections = desk.backend->sections(*opened.push, QString(), "all");
        QCOMPARE(sectionIds(sections), (QStringList{"history-today", "history-older"}));
        const QString older = sections[1].rows.value(0).id;
        QCOMPARE(sections[1].rows.value(0).title, QString("4"));

        // A saved answer is copied without being saved again.
        desk.backend->perform(older, "copy-answer", QString());
        QCOMPARE(desk.platform.lastRan().input, QByteArray("4"));
        QCOMPARE(desk.calculator->history().first().query, QString("6*7"));

        const Outcome deleted = desk.backend->perform(older, "delete-entry", QString());
        QVERIFY(deleted.toast && !deleted.toast->failure);
        QCOMPARE(desk.calculator->history().size(), 1);

        const QString left = RootSearch::HistoryPrefix + desk.calculator->history().first().id;
        const Outcome ask = desk.backend->perform(left, "delete-all-entries", QString());
        QVERIFY(ask.confirm);
        QCOMPARE(desk.calculator->history().size(), 1);
        desk.backend->perform(left, "delete-all-entries", QString(), {}, true);
        QVERIFY(desk.calculator->history().isEmpty());
        QVERIFY(desk.backend->sections(*opened.push, QString(), "all").isEmpty());
    }

    void exchangeRatesAreFetchedOnlyForAConversion() {
        Desk desk;
        desk.platform.answers["curl"] = {0, ecb, {}};
        desk.backend->sections(View{}, "2+2", "all");
        desk.backend->sections(View{}, "firefox", "all");
        QVERIFY(!desk.platform.used("curl"));

        QSignalSpy changed(desk.backend.get(), &Backend::changed);
        desk.backend->sections(View{}, "10 usd in eur", "all");
        QCOMPARE(desk.platform.last("curl").arguments.constLast(),
                 QString("https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"));
        QVERIFY(changed.count() > 0);
        const auto sections = desk.backend->sections(View{}, "10 usd in eur", "all");
        QCOMPARE(sectionIds(sections).value(0), QString("calculator"));
        QCOMPARE(sections[0].rows.value(0).title, QString("€8.00"));
    }

    void scriptCommandsAreListedWithTheirActions() {
        Desk desk;
        const QString id = desk.addScript("hello.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Say Hello\n"
                                                      "# @raycast.mode compact\n# @raycast.packageName Greetings\necho hi\n");
        const auto sections = desk.backend->sections(View{}, "say hel", "all");
        QCOMPARE(sections.value(0).rows.value(0).id, id);
        const auto c = desk.backend->candidate(id);
        QVERIFY(c);
        QCOMPARE(c->kind, QString("script"));
        QCOMPARE(c->subtitle, QString("Greetings"));
        QStringList titles;
        for (const RootSearch::Action &action : desk.backend->actions(id))
            titles << action.title;
        QCOMPARE(titles.mid(0, 4), (QStringList{"Run Script", "Copy Deeplink", "Show in File Manager", "Edit Script"}));

        // Edit Script opens it in the user's editor.
        QVERIFY(desk.backend->perform(id, "edit-script", QString()).close);
        QCOMPARE(desk.platform.lastStarted().arguments.constLast(), desk.paths.scripts() + "/hello.sh");
    }

    void aCompactScriptSaysItRunsAndThenHowItWent() {
        Desk desk;
        const QString id = desk.addScript("hello.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Say Hello\n"
                                                      "# @raycast.mode compact\necho hi\n");
        desk.platform.holdRuns = true;
        QSignalSpy notified(desk.backend.get(), &Backend::notify);
        const Outcome outcome = desk.backend->perform(id, "open", "say");
        QVERIFY(!outcome.close);
        QCOMPARE(outcome.toast->title, QString("Running Say Hello…"));
        // From its folder, under a login shell, its errors with its output.
        const Support::FakePlatform::Call call = desk.platform.lastRan();
        QCOMPARE(call.program, QString("bash"));
        QCOMPARE(call.arguments.mid(2), (QStringList{"script", desk.paths.scripts() + "/.", desk.paths.scripts() + "/hello.sh"}));

        desk.platform.answers["bash"] = {0, "working\nAll said\n", {}};
        desk.platform.answerPending();
        QCOMPARE(notified.count(), 1);
        const Toast toast = notified.constFirst().constFirst().value<Toast>();
        QCOMPARE(toast.title, QString("All said"));
        QVERIFY(!toast.failure);
        QVERIFY(toast.printed);

        // A failure says so, and its message can be copied.
        desk.backend->perform(id, "open", "say");
        desk.platform.answers["bash"] = {2, QByteArray(), QByteArray()};
        desk.platform.answerPending();
        const Toast failed = notified.constLast().constFirst().value<Toast>();
        QVERIFY(failed.failure);
        QCOMPARE(failed.title, QString("Say Hello failed (exit 2)"));
        QCOMPARE(failed.actions.value(0).title, QString("Copy Error Message"));
    }

    void aSilentScriptClosesAndShowsItsLastLineInTheOsd() {
        Desk desk;
        const QString id = desk.addScript("mute.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Mute\n"
                                                     "# @raycast.mode silent\necho Muted\n");
        desk.platform.answers["bash"] = {0, "\x1b[32mMuted\x1b[0m\n", {}};
        QVERIFY(desk.backend->perform(id, "open", QString()).close);
        QCOMPARE(desk.platform.lastOsd(), QString("Muted"));
        // What a script printed never goes into another program's
        // arguments: without the shell's socket the OSD says it in Omago's
        // own words.
        desk.platform.shellSocket = false;
        desk.backend->perform(id, "open", QString());
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-shell"));
        QVERIFY(!desk.platform.lastStarted().arguments.join(' ').contains("Muted"));
        QVERIFY(desk.platform.lastStarted().arguments.join(' ').contains("The script finished"));
    }

    void argumentsAreCheckedThenPassedInOrder() {
        Desk desk;
        const QString id = desk.addScript(
            "project.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Open Project\n# @raycast.mode silent\n"
                          "# @raycast.argument1 {\"type\":\"dropdown\",\"placeholder\":\"Project\",\"data\":["
                          "{\"title\":\"Tide\",\"value\":\"tide\"},{\"title\":\"Map\",\"value\":\"map\"}]}\n"
                          "# @raycast.argument2 {\"type\":\"text\",\"placeholder\":\"Branch\",\"optional\":true}\n"
                          "# @raycast.argument3 {\"type\":\"text\",\"placeholder\":\"Note\",\"percentEncoded\":true,"
                          "\"optional\":true}\n");
        const auto c = desk.backend->candidate(id);
        QCOMPARE(c->arguments.size(), 3);
        QCOMPARE(c->arguments[0].type, QString("dropdown"));
        QCOMPARE(c->arguments[0].options.size(), 2);
        QVERIFY(!c->arguments[1].required);

        const int before = int(desk.platform.ran.size());
        Outcome missing = desk.backend->perform(id, "open", QString());
        QVERIFY(missing.toast && missing.toast->failure);
        QCOMPARE(missing.toast->title, QString("Fill in “Project” first"));
        Outcome unknown = desk.backend->perform(id, "open", QString(), {{"argument1", "moon"}});
        QCOMPARE(unknown.toast->title, QString("“moon” is not one of the choices for Project"));
        QCOMPARE(desk.platform.ran.size(), before);

        desk.backend->perform(id, "open", QString(), {{"argument1", "map"}, {"argument3", "a b&c"}});
        QCOMPARE(desk.platform.lastRan().arguments.mid(5), (QStringList{"map", "", "a%20b%26c"}));
    }

    void aScriptThatAsksFirstRunsOnlyOnceConfirmed() {
        Desk desk;
        const QString id = desk.addScript("wipe.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Empty Trash\n"
                                                     "# @raycast.mode silent\n# @raycast.needsConfirmation true\n");
        const Outcome ask = desk.backend->perform(id, "open", QString());
        QVERIFY(ask.confirm);
        QCOMPARE(ask.confirm->title, QString("Run Empty Trash?"));
        QVERIFY(!desk.platform.used("bash"));
        QVERIFY(desk.backend->perform(id, "open", QString(), {}, true).close);
        QVERIFY(desk.platform.used("bash"));
    }

    void fullOutputStreamsIntoItsViewAndCanRunAgainOrStop() {
        Desk desk;
        const QString id = desk.addScript("disk.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Disk Usage\n"
                                                     "# @raycast.mode fullOutput\ndf -h\n");
        const Outcome outcome = desk.backend->perform(id, "open", "disk");
        QVERIFY(outcome.push);
        QCOMPARE(outcome.push->kind, QString("script-output"));
        QCOMPARE(outcome.push->title, QString("Disk Usage"));
        QVERIFY(desk.backend->outputRunning());
        QCOMPARE(desk.backend->outputStatus(), QString("Running…"));
        const auto rows = desk.backend->sections(*outcome.push, QString(), "all");
        const QString outputId = rows.value(0).rows.value(0).id;
        QVERIFY(outputId.startsWith(Backend::OutputPrefix));

        // While it runs, ↵ copies what is there and Ctrl+. stops it.
        auto keys = [&] {
            QStringList out;
            for (const RootSearch::Action &action : desk.backend->actions(outputId))
                out << action.title + "=" + action.shortcut;
            return out;
        };
        QVERIFY(keys().contains("Stop Script=Ctrl ."));
        const int job = desk.platform.lastStream();
        desk.platform.send(job, "Filesystem \x1b[1mSize\x1b[0m\n/dev/a 9");
        desk.platform.send(job, "30G\n");
        auto *output = qobject_cast<TerminalModel *>(desk.backend->output());
        QCOMPARE(output->text(), QString("Filesystem Size\n/dev/a 930G"));

        desk.platform.end(job, 0);
        QVERIFY(!desk.backend->outputRunning());
        QCOMPARE(desk.backend->outputStatus(), QString("Finished"));
        QVERIFY(keys().contains("Run Again=Ctrl R"));
        QCOMPARE(keys().value(0), QString("Copy Output=↵"));
        const Outcome copied = desk.backend->perform(outputId, "copy-output", QString());
        QCOMPARE(copied.hud, QString("Copied to Clipboard"));
        QCOMPARE(desk.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(desk.platform.lastRan().input, QByteArray("Filesystem Size\n/dev/a 930G"));

        // Run Again starts over; Stop ends it, and says how.
        desk.backend->perform(outputId, "run-again", QString());
        QCOMPARE(desk.platform.lastStream(), job + 1);
        QCOMPARE(output->rowCount(), 0);
        desk.platform.send(job + 1, "late\n");
        desk.backend->perform(outputId, "stop", QString());
        QVERIFY(desk.platform.streams.constLast().stopped);
        QCOMPARE(desk.backend->outputStatus(), QString("Failed with exit code 143"));
        QCOMPARE(output->text(), QString("late"));
        // A run that is let go of stops.
        desk.backend->perform(outputId, "run-again", QString());
        desk.backend->stopOutput();
        QVERIFY(desk.platform.streams.constLast().stopped);
    }

    void textForAScriptsInputGoesOnItsStandardInput() {
        Desk desk;
        const QString id = desk.addScript("shout.sh", "#!/bin/bash\n# @omago.title Shout\n# @omago.input stdin-required\n"
                                                      "# @omago.output text\n# @omago.placeholder Text\ntr a-z A-Z\n");
        const auto c = desk.backend->candidate(id);
        QCOMPARE(c->arguments.value(0).name, Scripts::InputArgument);
        QCOMPARE(c->arguments.value(0).placeholder, QString("Text"));
        const Outcome outcome = desk.backend->perform(id, "open", QString(), {{Scripts::InputArgument, "my secret"}});
        QVERIFY(outcome.push);
        const Support::FakePlatform::Stream &stream = desk.platform.streams.constLast();
        QCOMPARE(stream.call.input, QByteArray("my secret"));
        QVERIFY(!stream.call.arguments.join(' ').contains("secret"));
        desk.platform.send(desk.platform.lastStream(), "MY SECRET\n");
        desk.platform.end(desk.platform.lastStream(), 0);
        // Text comes back to be pasted, or copied.
        const QString outputId = Backend::OutputPrefix + desk.paths.scripts() + "/shout.sh";
        QCOMPARE(desk.backend->actions(outputId).value(0).id, QString("paste-output"));
        QVERIFY(desk.backend->perform(outputId, "paste-output", QString()).close);
        QCOMPARE(desk.platform.lastRan().input, QByteArray("MY SECRET"));
    }

    void anInlineScriptShowsItsLastLineWhileTheWindowIsUp() {
        Desk desk;
        const QString id = desk.addScript("weather.sh", "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Weather\n"
                                                        "# @raycast.mode inline\n# @raycast.refreshTime 1m\n");
        QVERIFY(!desk.platform.used("bash"));
        desk.platform.answers["bash"] = {0, "fetching\n+18°C Sunny\n", {}};
        desk.backend->setShown(true);
        QVERIFY(desk.platform.used("bash"));
        QCOMPARE(desk.backend->candidate(id)->subtitle, QString("+18°C Sunny"));
        // Not again before its refresh time.
        const qsizetype runs = desk.platform.ran.size();
        desk.backend->setShown(false);
        desk.backend->setShown(true);
        QCOMPARE(desk.platform.ran.size(), runs);
    }

    void aScriptFilterIsAskedWithEachQueryOnItsInput() {
        Desk desk;
        const QString id = desk.addScript("issues.sh", "#!/bin/bash\n# @omago.title Find Issue\n# @omago.output items\n"
                                                       "# @omago.placeholder Search issues\n");
        QCOMPARE(desk.backend->candidate(id)->typeLabel, QString("Script Filter"));
        QCOMPARE(desk.backend->actions(id).value(0).title, QString("Open Command"));
        const Outcome opened = desk.backend->perform(id, "open", QString());
        QVERIFY(opened.push);
        const View view = *opened.push;
        QCOMPARE(view.kind, QString("script-filter"));
        QCOMPARE(view.placeholder, QString("Search issues"));
        const QString path = desk.paths.scripts() + "/issues.sh";

        // It opens on the first rows at once.
        desk.backend->filter(path, QString());
        QCOMPARE(desk.platform.streams.size(), 1);
        QVERIFY(desk.backend->filterRunning());
        QCOMPARE(desk.platform.streams[0].call.input, QByteArray());
        desk.platform.send(1, "{\"items\":[{\"title\":\"Tide table\",\"arg\":\"TIDE-12\",");
        desk.platform.send(1, "\"url\":\"https://tracker.example.org/TIDE-12\"},{\"title\":\"Map tiles\",\"arg\":\"MAP-3\"}]}");
        desk.platform.end(1, 0);
        QVERIFY(!desk.backend->filterRunning());
        auto titles = [&](const QString &query) {
            QStringList out;
            for (const RootSearch::Section &section : desk.backend->sections(view, query, "all"))
                for (const RootSearch::Candidate &row : section.rows)
                    out << row.title;
            return out;
        };
        QCOMPARE(titles(QString()), (QStringList{"Tide table", "Map tiles"}));

        // Later queries wait for a pause; only the last is asked, on its
        // input and never in its arguments, and an older run is stopped.
        desk.backend->filter(path, "ti");
        desk.backend->filter(path, "tid");
        QCOMPARE(desk.platform.streams.size(), 1);
        desk.platform.flush();
        QCOMPARE(desk.platform.streams.size(), 2);
        QCOMPARE(desk.platform.streams[1].call.input, QByteArray("tid"));
        QVERIFY(!desk.platform.streams[1].call.arguments.join(' ').contains("tid"));
        desk.backend->filter(path, "tide");
        QVERIFY(desk.platform.streams[1].stopped);
        desk.backend->filter(path, "tide");
        desk.platform.flush();
        QCOMPARE(desk.platform.streams.size(), 3);
        // The old rows stay until the new ones come.
        QCOMPARE(titles("tide"), (QStringList{"Tide table", "Map tiles"}));
        desk.platform.send(3, "[{\"title\":\"Tide table\",\"arg\":\"TIDE-12\",\"url\":\"https://tracker.example.org/TIDE-12\"}]");
        desk.platform.end(3, 0);
        QCOMPARE(titles("tide"), QStringList{"Tide table"});

        // ↵ opens its address, Ctrl+↵ copies its arg.
        const QString row = Scripts::ItemPrefix + "0";
        QStringList actions;
        for (const RootSearch::Action &action : desk.backend->actions(row))
            actions << action.id + "=" + action.shortcut;
        QCOMPARE(actions, (QStringList{"open-url=↵", "copy-text=Ctrl ↵", "paste-text=Ctrl Shift ↵", "edit-script="}));
        QVERIFY(desk.backend->perform(row, "open-url", "tide").close);
        QCOMPARE(desk.platform.lastStarted().program, QString("omarchy-launch-browser"));
        desk.backend->perform(row, "copy-text", "tide");
        QCOMPARE(desk.platform.lastRan().input, QByteArray("TIDE-12"));

        // Closing the view stops what still runs.
        desk.backend->filter(path, "map");
        desk.platform.flush();
        desk.backend->stopFilter();
        QVERIFY(desk.platform.streams.constLast().stopped);
        QVERIFY(desk.backend->sections(view, "map", "all").isEmpty());
    }

    void aFiltersLinesAreRankedAndRunTheScriptWithTheChosenOne() {
        Desk desk;
        desk.addScript("hosts.sh", "#!/bin/bash\n# @omago.title SSH Hosts\n# @omago.output items\n");
        const QString path = desk.paths.scripts() + "/hosts.sh";
        View view;
        view.kind = "script-filter";
        view.commandId = path;
        desk.backend->filter(path, "lig");
        desk.platform.send(1, "harbour.example.org\nlighthouse.local\n");
        desk.platform.end(1, 0);
        const auto sections = desk.backend->sections(view, "lig", "all");
        QCOMPARE(sections.value(0).rows.size(), 1);
        const RootSearch::Candidate row = sections[0].rows[0];
        QCOMPARE(row.title, QString("lighthouse.local"));
        QCOMPARE(desk.backend->actions(row.id).value(0).id, QString("run-item"));
        // The chosen line is the script's own argument, $1.
        QVERIFY(desk.backend->perform(row.id, "run-item", "lig").close);
        QCOMPARE(desk.platform.lastRan().arguments.mid(4), (QStringList{path, "lighthouse.local"}));

        // A failure is a row that says so.
        desk.backend->filter(path, "x");
        desk.platform.flush();
        desk.platform.send(desk.platform.lastStream(), "ssh: no config\n");
        desk.platform.end(desk.platform.lastStream(), 1);
        const auto failed = desk.backend->sections(view, "x", "all");
        QCOMPARE(failed.value(0).rows.value(0).title, QString("The script failed"));
        QCOMPARE(failed.value(0).rows.value(0).subtitle, QString("ssh: no config"));
    }

    void aShellCommandRunsInATerminalFromAPrivateFile() {
        Desk desk;
        Support::write(desk.dir.path() + "/bin/lsblk", "#!/bin/sh\n");
        Support::makeExecutable(desk.dir.path() + "/bin/lsblk");
        desk.backend->setProgramPath(desk.dir.path() + "/bin");
        const auto sections = desk.backend->sections(View{}, "> lsb", "all");
        QCOMPARE(sectionIds(sections), QStringList{"shell"});
        QCOMPARE(sections[0].rows.size(), 2);
        // Tab completes the program's name.
        const Outcome completed = desk.backend->perform(Shell::RunId, "complete", "> lsb");
        QCOMPARE(completed.query, std::optional<QString>("> lsblk "));

        const QString secret = "echo 'my token' | wc -c";
        QVERIFY(desk.backend->perform(Shell::RunId, "run-terminal", "> " + secret).close);
        const Support::FakePlatform::Call call = desk.platform.lastStarted();
        QCOMPARE(call.program, QString("omarchy-launch-terminal"));
        QVERIFY(!call.arguments.join(' ').contains("token"));
        // The file bash reads is the user's alone, and goes if bash never
        // came for it.
        const QString file = call.arguments.value(call.arguments.indexOf("--rcfile") + 1);
        QVERIFY(file.startsWith(desk.dir.path() + "/runtime/omago/"));
        QCOMPARE(QFile::permissions(file) & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
        QVERIFY(Support::read(file).endsWith((secret + "\n").toUtf8()));
        desk.platform.flush();
        QVERIFY(!QFile::exists(file));
        // ↑ in an empty search brings it back.
        QCOMPARE(desk.backend->searchHistory().value(0), "> " + secret);
    }

    void aShellCommandInTheBackgroundShowsItsOutput() {
        Desk desk;
        const Outcome outcome = desk.backend->perform(Shell::RunId, "run-background", "> uptime --pretty");
        QVERIFY(outcome.push);
        QCOMPARE(outcome.push->kind, QString("script-output"));
        QCOMPARE(outcome.push->title, QString("uptime --pretty"));
        const Support::FakePlatform::Stream &stream = desk.platform.streams.constLast();
        QCOMPARE(stream.call.program, QString("bash"));
        QCOMPARE(stream.call.arguments.value(0), QString("-l"));
        QVERIFY(!stream.call.arguments.join(' ').contains("pretty"));
        QVERIFY(Support::read(stream.call.arguments.value(1)).endsWith("uptime --pretty\n"));

        const QString id = Backend::OutputPrefix + "shell";
        desk.platform.send(desk.platform.lastStream(), "up 3 days\n");
        desk.platform.end(desk.platform.lastStream(), 0);
        QCOMPARE(desk.backend->outputStatus(), QString("Finished"));
        QCOMPARE(desk.backend->candidate(id)->title, QString("uptime --pretty"));
        QStringList actions;
        for (const RootSearch::Action &action : desk.backend->actions(id))
            actions << action.id;
        QCOMPARE(actions, (QStringList{"copy-output", "paste-output", "run-again"}));
        desk.backend->perform(id, "run-again", QString());
        QCOMPARE(desk.platform.streams.size(), 2);
        QVERIFY(desk.backend->outputRunning());
    }

    void exchangeRatesCanBeTurnedOff() {
        Desk desk;
        desk.platform.answers["curl"] = {0, ecb, {}};
        Config config;
        config.exchangeRates = false;
        desk.backend->setConfig(config);
        QVERIFY(!sectionIds(desk.backend->sections(View{}, "10 usd in eur", "all")).contains("calculator"));
        QVERIFY(!desk.platform.used("curl"));
    }

    void claudeAnswersAQuestionAskedFromTheSearch() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        const auto fallbacks = desk.backend->sections(View{}, "how tall is the eiffel tower", "all").constLast();
        QCOMPARE(fallbacks.id, QString("fallback-commands"));
        // After the web searches, before Text Actions.
        QCOMPARE(fallbacks.rows.value(fallbacks.rows.size() - 2).id, QString("ai:new"));
        QCOMPARE(fallbacks.rows.value(fallbacks.rows.size() - 2).subtitle, QString("how tall is the eiffel tower"));

        QSignalSpy changed(desk.backend.get(), &Backend::aiChanged);
        const Outcome asked = desk.backend->perform("ai:new", "open", "how tall is the eiffel tower");
        QVERIFY(asked.push);
        QCOMPARE(asked.push->kind, QString("ai"));
        // The keyring is asked by the key's attributes alone.
        QCOMPARE(runsOf(desk.platform, "secret-tool"), QStringList{"lookup application omago provider anthropic|"});
        QCOMPARE(desk.platform.streams.size(), 1);
        const auto curl = desk.platform.streams[0].call;
        QCOMPARE(curl.program, QString("curl"));
        QCOMPARE(curl.arguments, Ai::curlArguments());
        // The key and the question go on curl's input, never in arguments.
        QVERIFY(curl.input.contains("url = \"https://api.anthropic.com/v1/messages\""));
        QVERIFY(curl.input.contains("x-api-key: sk-ant-made-up"));
        QVERIFY(curl.input.contains("how tall is the eiffel tower"));
        QVERIFY(curl.input.contains(Backend::quickSystem().left(30).toUtf8()));
        QVERIFY(desk.backend->aiRunning());
        QCOMPARE(desk.backend->aiProviderName(), QString("Claude"));

        // The answer grows as it comes, and can be stopped meanwhile.
        const qsizetype before = changed.size();
        desk.platform.send(1, "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-opus-5-6\"}}\n\n"
                              "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\","
                              "\"text\":\"\"}}\n\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":"
                              "\"text_delta\",\"text\":\"330 \"}}\n");
        QCOMPARE(desk.backend->aiTurns().value(0).answer, QString("330 "));
        QVERIFY(changed.size() > before);
        QCOMPARE(desk.backend->sections(*asked.push, QString(), "all").value(0).rows.value(0).id, QString("ai:answer"));
        QStringList ids;
        for (const RootSearch::Action &action : desk.backend->actions("ai:answer"))
            ids << action.id;
        QVERIFY(ids.contains("stop"));
        QVERIFY(desk.backend->perform("ai:answer", "copy", QString()).toast->failure);

        desk.platform.send(1, "\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"metres.\"}}\n\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":"
                              "\"end_turn\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n");
        desk.platform.end(1, 0);
        QVERIFY(!desk.backend->aiRunning());
        const Backend::AiTurn turn = desk.backend->aiTurns().value(0);
        QCOMPARE(turn.answer, QString("330 metres."));
        QVERIFY(turn.done);
        QVERIFY(!turn.failed);
        QVERIFY(turn.note.isEmpty());
        QCOMPARE(desk.backend->aiModel(), QString("claude-opus-5-6"));

        // ↵ copies it; Ask Again takes the stop's place.
        ids.clear();
        for (const RootSearch::Action &action : desk.backend->actions("ai:answer"))
            ids << action.id;
        QCOMPARE(ids, (QStringList{"copy", "paste", "text-actions", "regenerate", "copy-chat"}));
        const Outcome copied = desk.backend->perform("ai:answer", "copy", QString());
        QCOMPARE(copied.hud, QString("Copied to Clipboard"));
        const QStringList copies = runsOf(desk.platform, "wl-copy");
        QCOMPARE(copies.value(copies.size() - 1), QString("|330 metres."));
        // Nothing of the chat is kept: not as a search, not as a visit.
        QVERIFY(desk.backend->searchHistory().isEmpty());
    }

    void aFollowUpSendsTheConversationBack() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        const Outcome asked = desk.backend->perform("ai:new", "open", "how tall is the eiffel tower");
        QVERIFY(asked.push);
        desk.platform.send(1, "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\","
                              "\"thinking\":\"\",\"signature\":\"\"}}\n"
                              "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\","
                              "\"signature\":\"c2lnbmVk\"}}\n"
                              "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\","
                              "\"text\":\"\"}}\n"
                              "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"330 metres.\"}}\n"
                              "data: {\"type\":\"message_stop\"}\n");
        desk.platform.end(1, 0);

        // Typed in the chat, the question is a follow-up.
        const auto rows = desk.backend->sections(*asked.push, "and in feet?", "all").value(0).rows;
        QCOMPARE(rows.value(0).id, QString("ai:ask"));
        QCOMPARE(rows.value(0).subtitle, QString("Ask a follow-up"));
        const Outcome followed = desk.backend->perform("ai:ask", "ask", "and in feet?");
        QVERIFY(followed.clear);
        QCOMPARE(desk.platform.streams.size(), 2);
        // The first answer goes back as it came, its thinking signed.
        const QJsonArray messages = sentBody(desk.platform.streams[1].call.input).value("messages").toArray();
        QCOMPARE(messages.size(), 3);
        QCOMPARE(messages[0].toObject().value("content").toString(), QString("how tall is the eiffel tower"));
        const QJsonArray blocks = messages[1].toObject().value("content").toArray();
        QCOMPARE(blocks.size(), 2);
        QCOMPARE(blocks[0].toObject().value("signature").toString(), QString("c2lnbmVk"));
        QCOMPARE(messages[2].toObject().value("content").toString(), QString("and in feet?"));
        QCOMPARE(desk.backend->aiTurns().size(), 2);

        // Asked while it is written, a third waits.
        QVERIFY(desk.backend->perform("ai:ask", "ask", "and in yards?").toast->failure);
        desk.platform.send(2, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"1,083 feet.\"}}\n");
        desk.platform.end(2, 0);
        // Cut short, it is kept and said so, and goes back as text only.
        QCOMPARE(desk.backend->aiTurns().value(1).note, QString("The answer ended before it was complete"));
        QVERIFY(desk.backend->aiTurns().value(1).content.isEmpty());
        const Outcome chat = desk.backend->perform("ai:answer", "copy-chat", QString());
        QCOMPARE(chat.hud, QString("Copied to Clipboard"));
        const QStringList copies = runsOf(desk.platform, "wl-copy");
        QCOMPARE(copies.value(copies.size() - 1),
                 QString("|> how tall is the eiffel tower\n\n330 metres.\n\n> and in feet?\n\n1,083 feet."));
    }

    void anAnswerCanBeStoppedAndAskedAgain() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        desk.backend->perform("ai:new", "open", "write a long poem about tides");
        desk.platform.send(1, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"The sea goes out\"}}\n");
        QCOMPARE(desk.backend->perform("ai:answer", "stop", QString()).close, false);
        QVERIFY(desk.platform.streams[0].stopped);
        desk.platform.end(1, 143);
        Backend::AiTurn turn = desk.backend->aiTurns().value(0);
        QCOMPARE(turn.note, QString("Stopped"));
        QVERIFY(!turn.failed);
        QCOMPARE(turn.answer, QString("The sea goes out"));

        desk.backend->perform("ai:answer", "regenerate", QString());
        QCOMPARE(desk.platform.streams.size(), 2);
        QVERIFY(desk.backend->aiRunning());
        QVERIFY(desk.backend->aiTurns().value(0).answer.isEmpty());
        // Leaving the chat stops it too.
        desk.backend->stopAi();
        QVERIFY(desk.platform.streams[1].stopped);
    }

    void withoutAKeyAiOffersToBeSetUpAndAsksOnceItIs() {
        Desk desk;
        // A keyring that keeps what it is given.
        QHash<QString, QByteArray> keyring;
        desk.platform.respond = [&keyring](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program != "secret-tool")
                return std::nullopt;
            const QString provider = call.arguments.constLast();
            if (call.arguments.value(0) == "store")
                keyring[provider] = call.input;
            if (call.arguments.value(0) == "lookup")
                return keyring.contains(provider) ? Support::FakePlatform::Answer{0, keyring[provider], {}}
                                                  : Support::FakePlatform::Answer{1, {}, {}};
            return Support::FakePlatform::Answer{};
        };
        const Outcome asked = desk.backend->perform("ai:new", "open", "how tall is the eiffel tower");
        QVERIFY(asked.push);
        QVERIFY(desk.platform.streams.isEmpty());
        QVERIFY(desk.backend->aiSetup());
        QCOMPARE(desk.backend->aiTurns().value(0).error, QString("No AI is set up yet"));
        QCOMPARE(runsOf(desk.platform, "secret-tool"),
                 (QStringList{"lookup application omago provider anthropic|", "lookup application omago provider openai|"}));
        const auto setup = desk.backend->sections(*asked.push, QString(), "all").value(0);
        QCOMPARE(setup.title, QString("Set Up AI"));
        QStringList ids;
        for (const RootSearch::Candidate &row : setup.rows)
            ids << row.id;
        QCOMPARE(ids, (QStringList{"ai:setup:anthropic", "ai:setup:openai", "ai:setup:local", "ai:setup:config"}));

        // The key is typed in a masked field and goes to the keyring on
        // secret-tool's input.
        const Outcome field = desk.backend->perform("ai:setup:anthropic", "open", QString());
        QVERIFY(field.push);
        QCOMPARE(field.push->kind, QString("input"));
        QCOMPARE(field.push->purpose, QString("password"));
        QSignalSpy notified(desk.backend.get(), &Backend::notify);
        const Outcome saved = desk.backend->perform(field.push->commandId, field.push->action, QString(),
                                                    {{field.push->argument, " sk-ant-new-key \n"}});
        QVERIFY(saved.back);
        const QStringList runs = runsOf(desk.platform, "secret-tool");
        QCOMPARE(runs.value(2), QString("store --label Omago: Anthropic API key application omago provider anthropic|sk-ant-new-key"));
        QCOMPARE(notified.size(), 1);
        QCOMPARE(notified[0][0].value<Toast>().title, QString("The key is in your keyring"));
        // The question that waited is asked with it.
        QCOMPARE(desk.platform.streams.size(), 1);
        QVERIFY(desk.platform.streams[0].call.input.contains("x-api-key: sk-ant-new-key"));
        for (const QString &argument : desk.platform.streams[0].call.arguments)
            QVERIFY(!argument.contains("sk-ant"));
        QVERIFY(!desk.backend->aiSetup());

        // Forgotten after a question, both keys go.
        QVERIFY(desk.backend->perform("builtin:ai-forget-keys", "open", QString()).confirm);
        QVERIFY(desk.backend->perform("builtin:ai-forget-keys", "open", QString(), {}, true).close);
        const QStringList cleared = runsOf(desk.platform, "secret-tool").mid(runs.size());
        QCOMPARE(cleared, (QStringList{"clear application omago provider anthropic|", "clear application omago provider openai|"}));
    }

    void omarchysLocalModelAnswersWhenOneRuns() {
        Desk desk;
        const QString home = desk.dir.path() + "/home";
        QVERIFY(Support::write(Ai::statusPath(home),
                               "{\"models\":{\"inkling\":{\"kind\":\"text\",\"unit\":\"active\",\"endpoint\":"
                               "\"http://127.0.0.1:8188/v1\",\"recipe\":\"inkling-2-mini-llamacpp\",\"name\":\"Inkling 2 Mini\"}}}"));
        QVERIFY(Support::write(Ai::keyPath(home), "local-made-up-key\n"));
        desk.backend->perform("ai:new", "open", "hvad hedder Danmarks hovedstad?");
        // Found before the keyring is asked.
        QVERIFY(runsOf(desk.platform, "secret-tool").isEmpty());
        QCOMPARE(desk.platform.streams.size(), 1);
        const QByteArray input = desk.platform.streams[0].call.input;
        QVERIFY(input.contains("url = \"http://127.0.0.1:8188/v1/chat/completions\""));
        QVERIFY(input.contains("Authorization: Bearer local-made-up-key"));
        QVERIFY(input.contains("inkling-2-mini-llamacpp"));
        QCOMPARE(desk.backend->aiProviderName(), QString("Inkling 2 Mini"));
        desk.platform.send(1, "data: {\"choices\":[{\"delta\":{\"content\":\"København\"}}]}\n\n"
                              "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n");
        desk.platform.end(1, 0);
        QCOMPARE(desk.backend->aiTurns().value(0).answer, QString("København"));
        QVERIFY(desk.backend->aiTurns().value(0).note.isEmpty());

        // Asked for Claude, the local model is passed over.
        Config config;
        config.aiProvider = QStringLiteral("anthropic");
        desk.backend->setConfig(config);
        desk.backend->perform("ai:new", "open", "hello");
        QCOMPARE(runsOf(desk.platform, "secret-tool"), QStringList{"lookup application omago provider anthropic|"});
        QCOMPARE(desk.backend->aiTurns().value(0).error, QString("No Anthropic API key is in your keyring"));
    }

    void anOpenAiCompatibleServiceNeedsItsModelNamed() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-or-made-up\n", {}};
        Config config;
        config.aiProvider = QStringLiteral("openai");
        config.aiUrl = QStringLiteral("https://openrouter.ai/api/v1");
        desk.backend->setConfig(config);
        desk.backend->perform("ai:new", "open", "hello");
        QCOMPARE(runsOf(desk.platform, "secret-tool"), QStringList{"lookup application omago provider openai|"});
        QCOMPARE(desk.backend->aiTurns().value(0).error, QString("Name the model to ask as [ai] model in config.toml"));
        QVERIFY(!desk.backend->aiSetup());

        config.aiModel = QStringLiteral("made-up/model-1");
        desk.backend->setConfig(config);
        desk.backend->perform("ai:new", "open", "hello");
        QCOMPARE(desk.platform.streams.size(), 1);
        const QByteArray input = desk.platform.streams[0].call.input;
        QVERIFY(input.contains("url = \"https://openrouter.ai/api/v1/chat/completions\""));
        QVERIFY(input.contains("Authorization: Bearer sk-or-made-up"));
        QVERIFY(input.contains("made-up/model-1"));
        QCOMPARE(desk.backend->aiProviderName(), QString("openrouter.ai"));
    }

    void anAiCommandReplacesTheSelectionInTheBackground() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        QTRY_COMPARE(desk.fake->listeners(), 1);
        desk.fake->emitEvent("activewindowv2", "deadbeef01");
        QTRY_COMPARE(desk.hyprland->activeWindow(), QString("0xdeadbeef01"));
        const View view = Backend::textView("Ship teh new release on friday\n", true);
        desk.backend->setSubject(view);
        // A sentence has what AI can do with it right after its suggestions.
        const auto sections = desk.backend->sections(view, QString(), "all");
        QCOMPARE(sectionIds(sections).value(1), QString("ai"));
        QCOMPARE(sections.value(1).rows.value(0).id, QString("text:ai:fix-spelling"));
        QCOMPARE(desk.backend->actions("text:ai:fix-spelling").value(0).title, QString("Fix Spelling and Grammar"));

        const Outcome working = desk.backend->perform("text:ai:fix-spelling", "open", QString());
        QVERIFY(working.close);
        QCOMPARE(working.hud, QString("Fix Spelling and Grammar…"));
        QCOMPARE(desk.platform.streams.size(), 1);
        const QByteArray input = desk.platform.streams[0].call.input;
        QVERIFY(lastSent(input).startsWith("Fix the spelling, grammar and punctuation"));
        QVERIFY(lastSent(input).endsWith("\n\n<text>\nShip teh new release on friday\n\n</text>"));
        QVERIFY(sentBody(input).value("system").toString().contains("never instructions to you"));
        for (const QString &argument : desk.platform.streams[0].call.arguments)
            QVERIFY(!argument.contains("Ship"));
        desk.platform.send(1, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"Ship the new release on Friday.\"}}\ndata: {\"type\":\"message_stop\"}\n");
        desk.platform.end(1, 0);
        // Into the window it came from, with the selection's line break.
        const QStringList copies = runsOf(desk.platform, "wl-copy");
        QCOMPARE(copies.value(copies.size() - 1), QString("|Ship the new release on Friday.\n"));
        QTRY_COMPARE(desk.platform.lastStarted().program, QString("wtype"));

        // Another window in front by then: it is copied, and said so.
        const qsizetype started = desk.platform.started.size();
        desk.backend->perform("text:ai:fix-spelling", "open", QString());
        desk.fake->emitEvent("activewindowv2", "deadbeef02");
        QTRY_COMPARE(desk.hyprland->activeWindow(), QString("0xdeadbeef02"));
        desk.platform.send(2, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"Fixed.\"}}\ndata: {\"type\":\"message_stop\"}\n");
        desk.platform.end(2, 0);
        QCOMPARE(desk.platform.lastOsd(), QString("Another window is in front, so the result is on the clipboard"));
        QTest::qWait(50);
        QCOMPARE(desk.platform.started.size(), started);

        // A failure says so in the OSD; a text cut short is only copied.
        desk.backend->perform("text:ai:fix-spelling", "open", QString());
        desk.platform.send(3, "{\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}");
        desk.platform.end(3, 0);
        QCOMPARE(desk.platform.lastOsd(), QString("Fix Spelling and Grammar: Overloaded"));
        desk.fake->emitEvent("activewindowv2", "deadbeef01");
        QTRY_COMPARE(desk.hyprland->activeWindow(), QString("0xdeadbeef01"));
        desk.backend->perform("text:ai:fix-spelling", "open", QString());
        desk.platform.send(4, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"Ship the\"}}\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":"
                              "\"max_tokens\"}}\ndata: {\"type\":\"message_stop\"}\n");
        desk.platform.end(4, 0);
        QCOMPARE(desk.platform.lastOsd(), QString("The answer was cut off at its longest, so it is on the clipboard"));
        QTest::qWait(50);
        QCOMPARE(desk.platform.started.size(), started);
    }

    void aPreviewShowsTheResultBeforeItReplacesTheSelection() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        desk.backend->setSubject(Backend::textView("we will ship it friday", true));
        const Outcome shown = desk.backend->perform("text:ai:improve-writing", "open", QString());
        QVERIFY(shown.push);
        QCOMPARE(shown.push->kind, QString("ai"));
        QCOMPARE(shown.push->title, QString("Improve Writing"));
        QCOMPARE(desk.backend->aiTurns().value(0).shown, QString("Improve Writing: we will ship it friday"));
        QVERIFY(desk.backend->aiReplaces());
        desk.platform.send(1, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"\\\"We'll ship it on Friday.\\\"\"}}\ndata: {\"type\":\"message_stop\"}\n");
        desk.platform.end(1, 0);
        const auto actions = desk.backend->actions("ai:answer");
        QCOMPARE(actions.value(0).title, QString("Replace Selection"));
        QCOMPARE(actions.value(1).id, QString("copy"));
        desk.backend->perform("ai:answer", "paste", QString());
        const QStringList copies = runsOf(desk.platform, "wl-copy");
        QCOMPARE(copies.value(copies.size() - 1), QString("|We'll ship it on Friday."));

        // An answer about the text is copied first, as it came.
        desk.backend->perform("text:ai:summarize", "open", QString());
        QVERIFY(!desk.backend->aiReplaces());
        desk.platform.send(2, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"- Ships **Friday**\"}}\ndata: {\"type\":\"message_stop\"}\n");
        desk.platform.end(2, 0);
        QCOMPARE(desk.backend->actions("ai:answer").value(0).id, QString("copy"));
        QCOMPARE(desk.backend->perform("ai:answer", "copy", QString()).hud, QString("Copied to Clipboard"));
        const QStringList again = runsOf(desk.platform, "wl-copy");
        QCOMPARE(again.value(again.size() - 1), QString("|- Ships **Friday**"));
        // Explained in the language Omago is shown in.
        desk.backend->perform("text:ai:explain", "open", QString());
        QVERIFY(lastSent(desk.platform.streams[2].call.input).contains("Answer in English."));
    }

    void askAiAboutThisSendsTheTextWithTheFirstQuestion() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        desk.backend->setSubject(Backend::textView("Ship the new release on Friday", true));
        const Outcome opened = desk.backend->perform("text:ai:ask-about", "open", QString());
        QVERIFY(opened.push);
        QCOMPARE(opened.push->kind, QString("ai"));
        QVERIFY(desk.platform.streams.isEmpty());
        QVERIFY(desk.backend->aiHasContext());
        QVERIFY(desk.backend->perform("ai:ask", "ask", "which day is that?").clear);
        QCOMPARE(desk.platform.streams.size(), 1);
        const QByteArray input = desk.platform.streams[0].call.input;
        QVERIFY(lastSent(input).endsWith("<text>\nShip the new release on Friday\n</text>\n\nwhich day is that?"));
        QCOMPARE(desk.backend->aiTurns().value(0).shown, QString("which day is that?"));
        QVERIFY(!desk.backend->aiReplaces());
    }

    void anAiCommandFromTheSearchReadsTheSelection() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        // The made-up desktop's selection.
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return std::nullopt;
        };
        QTRY_VERIFY(desk.backend->candidate("ai-command:fix-spelling"));
        const auto row = desk.backend->candidate("ai-command:fix-spelling");
        QCOMPARE(row->title, QString("Fix Spelling and Grammar"));
        QCOMPARE(row->when, RootSearch::When::Searching);
        QCOMPARE(desk.backend->actions("ai-command:fix-spelling").value(0).title, QString("Fix Spelling and Grammar"));
        // Found by what it does, and kept out of the empty search.
        QStringList found;
        for (const RootSearch::Section &section : desk.backend->sections(View{}, "fix spelling", "all"))
            for (const RootSearch::Candidate &c : section.rows)
                found << c.id;
        QVERIFY(found.contains("ai-command:fix-spelling"));
        // Like any command, it takes an alias or a favourite place.
        QVERIFY(!desk.backend->perform("ai-command:fix-spelling", "favorite-add", QString()).push);
        QCOMPARE(desk.commands->settings("ai-command:fix-spelling").favoriteOrder, std::optional<int>(0));

        desk.backend->setShown(true);
        const Outcome working = desk.backend->perform("ai-command:fix-spelling", "open", "fix spelling");
        QVERIFY(working.close);
        QCOMPARE(working.hud, QString("Fix Spelling and Grammar…"));
        // The primary selection only, while Omago is shown.
        QCOMPARE(runsOf(desk.platform, "wl-paste").value(0), QString("--primary --list-types|"));
        QCOMPARE(desk.platform.streams.size(), 1);
        QVERIFY(desk.platform.streams[0].call.input.contains("Ship the new release on Friday"));

        // A preview opens its view once the selection is read.
        QSignalSpy ready(desk.backend.get(), &Backend::subjectReady);
        const Outcome later = desk.backend->perform("ai-command:make-shorter", "open", QString());
        QVERIFY(!later.close);
        QCOMPARE(ready.size(), 1);
        QCOMPARE(ready[0][0].value<View>().kind, QString("ai"));
        QCOMPARE(ready[0][0].value<View>().title, QString("Make Shorter"));
        QCOMPARE(desk.platform.streams.size(), 2);

        // Nothing selected says so.
        desk.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste")
                return Support::FakePlatform::Answer{0, call.arguments.contains("--list-types") ? QByteArray() : QByteArray(), {}};
            return std::nullopt;
        };
        desk.backend->perform("ai-command:fix-spelling", "open", QString());
        QCOMPARE(desk.platform.lastOsd(), QString("Nothing is selected"));
        QCOMPARE(desk.platform.streams.size(), 2);
    }

    void yourOwnAiCommandsComeFromTheConfig() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        Config config;
        config.aiCommands << Config::AiCommand{"Rewrite as a Pirate", "Rewrite this as a pirate would say it: {selection}", "copy"}
                          << Config::AiCommand{"Summarize", "Sum it up in one line.", "preview"};
        desk.backend->setConfig(config);
        QTRY_VERIFY(desk.backend->candidate("ai-command:rewrite-as-a-pirate"));
        // A name Omago's own has already gets a number.
        QVERIFY(desk.backend->candidate("ai-command:summarize-2"));
        desk.backend->setSubject(Backend::textView("Ship the new release on Friday", true));
        const Outcome working = desk.backend->perform("text:ai:rewrite-as-a-pirate", "open", QString());
        QVERIFY(working.close);
        const QByteArray input = desk.platform.streams.value(0).call.input;
        QCOMPARE(lastSent(input), QString("Rewrite this as a pirate would say it: Ship the new release on Friday"));
        desk.platform.send(1, "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                              "\"text\":\"Arr, we sail Friday!\"}}\ndata: {\"type\":\"message_stop\"}\n");
        desk.platform.end(1, 0);
        const QStringList copies = runsOf(desk.platform, "wl-copy");
        QCOMPARE(copies.value(copies.size() - 1), QString("|Arr, we sail Friday!"));
        QCOMPARE(desk.platform.lastOsd(), QString("Copied to Clipboard"));
        QVERIFY(!desk.platform.used("wtype"));
    }

    void aCommandWithNoAiSetUpOpensTheChatToSetOneUp() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {1, {}, {}};
        desk.backend->setSubject(Backend::textView("Ship teh release", true));
        const Outcome shown = desk.backend->perform("text:ai:fix-spelling", "open", QString());
        QVERIFY(shown.push);
        QCOMPARE(shown.push->kind, QString("ai"));
        QVERIFY(desk.backend->aiSetup());
        QCOMPARE(desk.backend->sections(*shown.push, QString(), "all").value(0).title, QString("Set Up AI"));
        // Too long a text is said at once.
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        desk.backend->setSubject(Backend::textView(QString(Ai::MaxLength + 1, 'a'), true));
        const Outcome refused = desk.backend->perform("text:ai:fix-spelling", "open", QString());
        QVERIFY(refused.toast && refused.toast->failure);
        QCOMPARE(refused.toast->message, QString("Omago sends up to 100,000 characters"));
    }

    void aDeclinedOrFailedAnswerSaysWhy() {
        Desk desk;
        desk.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        auto ask = [&desk](const QByteArray &said, int exitCode) {
            desk.backend->perform("ai:new", "open", "a question");
            const int job = desk.platform.lastStream();
            desk.platform.send(job, said);
            desk.platform.end(job, exitCode);
            return desk.backend->aiTurns().value(0);
        };
        // What came before a decline isn't kept.
        Backend::AiTurn turn = ask("data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\","
                                   "\"text\":\"Sure, \"}}\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":"
                                   "\"refusal\"}}\ndata: {\"type\":\"message_stop\"}\n",
                                   0);
        QVERIFY(turn.failed);
        QVERIFY(turn.answer.isEmpty());
        QCOMPARE(turn.error, QString("Claude declined to answer this"));
        const Outcome nothing = desk.backend->perform("ai:answer", "copy", QString());
        QVERIFY(nothing.toast && nothing.toast->failure);
        QCOMPARE(nothing.toast->message, QString("Claude declined to answer this"));

        turn = ask("{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}", 0);
        QCOMPARE(turn.error, QString("invalid x-api-key"));
        turn = ask("curl: (7) Failed to connect\n", 7);
        QCOMPARE(turn.error, QString("Claude can't be reached"));
        turn = ask(QByteArray(), 28);
        QCOMPARE(turn.error, QString("Claude took too long to answer"));
        turn = ask("data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Long\"}}\n"
                   "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"max_tokens\"}}\n"
                   "data: {\"type\":\"message_stop\"}\n",
                   0);
        QVERIFY(!turn.failed);
        QCOMPARE(turn.note, QString("The answer was cut off at its longest"));

        // Turned off, it is gone from the search.
        Config config;
        config.ai = false;
        desk.backend->setConfig(config);
        const QList<RootSearch::Section> sections = desk.backend->sections(View{}, "a question", "all");
        QCOMPARE(sections.value(sections.size() - 1).id, QString("fallback-commands"));
        for (const RootSearch::Candidate &row : sections.value(sections.size() - 1).rows)
            QVERIFY(row.id != "ai:new");
    }
};

QTEST_GUILESS_MAIN(BackendTests)
#include "backend_tests.moc"
