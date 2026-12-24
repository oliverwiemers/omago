#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>
#include <qpa/qwindowsysteminterface.h>

#include "apps.h"
#include "backend.h"
#include "bookmarks.h"
#include "clipboardstore.h"
#include "emojistore.h"
#include "deeplink.h"
#include "demo.h"
#include "exchangerates.h"
#include "fakehyprland.h"
#include "hyprland.h"
#include "media.h"
#include "icons.h"
#include "jsonstore.h"
#include "launcher.h"
#include "omarchymenu.h"
#include "paths.h"
#include "pick.h"
#include "scripts.h"
#include "quicklinks.h"
#include "snippets.h"
#include "scriptsource.h"
#include "shell.h"
#include "stores.h"
#include "files.h"
#include "support.h"
#include "surface.h"
#include "theme.h"
#include "themes.h"
#include "translator.h"
#include "windowmanager.h"

namespace {

// The window's item with this objectName. What a ListView or Repeater makes
// isn't a QObject child of the window, so walk the items instead.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// Stands in for the layer-shell surface: it writes down what it is told,
// and gives the window the keyboard as the compositor would.
class FakeRole : public Surface::Role {
public:
    explicit FakeRole(QWindow *window, bool fills) : m_window(window), m_fills(fills) {}
    void setKeyboard(bool exclusive) override {
        keyboard << exclusive;
        // As Hyprland does: the keyboard enters when the layer asks for it
        // and leaves when it lets it go.
        if (exclusive)
            m_window->requestActivate();
        else if (m_window->isActive())
            QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(
                nullptr, Qt::ActiveWindowFocusReason);
    }
    void setScreen(QScreen *screen) override {
        screens << screen;
        // A layer surface anchored on all sides covers its output; offscreen,
        // a window's screen is wherever its geometry lies.
        m_window->setScreen(screen);
        m_window->setGeometry(screen->geometry());
    }
    bool fillsScreen() const override { return m_fills; }
    void setGrab(bool active) override { grabs << active; }

    QList<bool> keyboard;
    QList<QScreen *> screens;
    QList<bool> grabs;

private:
    QWindow *m_window;
    bool m_fills;
};

// The real Main.qml with a temp language and theme, and the real backend
// over the demo's made-up desktop, so it never depends on the machine it
// runs on. Nothing is started: the platform writes it down.
struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<Translator> translator;
    std::unique_ptr<Theme> theme;
    Icons icons;
    Support::FakePlatform platform;
    Paths paths;
    std::unique_ptr<AppSource> apps;
    std::unique_ptr<MenuSource> menu;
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
    std::unique_ptr<FileIndex> fileIndex;
    std::unique_ptr<Thumbnailer> thumbnails;
    QString home;
    std::unique_ptr<MediaPlayers> media = std::make_unique<MediaPlayers>();
    std::unique_ptr<Backend> backend;
    std::unique_ptr<JsonStore> state;
    Launcher launcher;
    QQmlApplicationEngine engine;
    QStringList warnings;
    QQuickWindow *window = nullptr;
    std::unique_ptr<FakeRole> role;
    std::unique_ptr<Surface> surface;

    explicit Fixture(Surface::Mode mode = Surface::Mode::KeepMapped, bool fillsScreen = false,
                     const QString &language = "en", Hyprland *hyprland = nullptr) {
        Support::write(dir.path() + "/language", language.toUtf8() + "\n");
        translator = std::make_unique<Translator>(dir.path() + "/language");
        QCoreApplication::installTranslator(translator.get());
        theme = std::make_unique<Theme>(dir.path() + "/theme");

        // The made-up desktop's programs answer as the demo's do.
        platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program != "bash" && call.program != "omarchy-theme-switcher")
                return std::nullopt;
            return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
        };
        paths = Paths::under(dir.path() + "/omago");
        Demo::Files files = Demo::populate(dir.path() + "/desktop", paths);
        // Never the installed Omarchy's translations.
        files.menu.catalogs = dir.path() + "/i18n";
        apps = std::make_unique<AppSource>(files.applications, files.hides);
        menu = std::make_unique<MenuSource>(files.menu, &platform);
        auto followLanguage = [this] {
            apps->setLanguage(translator->language());
            menu->setLanguage(translator->language());
        };
        followLanguage();
        QObject::connect(translator.get(), &Translator::changed, translator.get(), followLanguage);
        commands = std::make_unique<CommandStore>(paths.config);
        frecency = std::make_unique<FrecencyStore>(paths.data);
        calculator = std::make_unique<CalculatorStore>(paths.data);
        rates = std::make_unique<ExchangeRates>(&platform, paths.cache);
        windows = std::make_unique<WindowManager>(hyprland, files.workspaces);
        themes = std::make_unique<ThemeSource>(&platform, files.themeName);
        clipboard = std::make_unique<ClipboardStore>(paths.data);
        emoji = std::make_unique<EmojiStore>(paths.data, Support::emojiKeywords(dir.path()));
        scripts = std::make_unique<ScriptSource>(paths.scripts());
        snippets = std::make_unique<SnippetSource>(paths.snippets());
        quicklinks = std::make_unique<QuicklinkStore>(paths.config);
        bookmarks = std::make_unique<BookmarkSource>(files.home, files.configHome, dir.path() + "/runtime/omago",
                                                     paths.cache + "/favicons");
        // The made-up home's files; no tool makes pictures of them.
        home = files.home;
        fileIndex = std::make_unique<FileIndex>(files.home, paths.cache + "/files.idx", files.recentFile);
        thumbnails = std::make_unique<Thumbnailer>(paths.cache);
        thumbnails->setProgramPath(dir.path() + "/no-tools");
        backend = std::make_unique<Backend>(Backend::Sources{apps.get(), menu.get(), commands.get(), frecency.get(),
                                                             calculator.get(), rates.get(), windows.get(), themes.get(),
                                                             clipboard.get(), emoji.get(), scripts.get(), snippets.get(), quicklinks.get(),
                                                             bookmarks.get(), fileIndex.get(), thumbnails.get(),
                                                             media.get()},
                                            &platform, hyprland, dir.path() + "/runtime");
        backend->setProgramPath(files.programs);
        backend->setMimeapps(files.mimeapps);
        // The made-up browsers' bookmarks and the home's index, read before
        // the window opens.
        bookmarks->wait();
        fileIndex->wait();
        backend->rebuild();
        launcher.setBackend(backend.get());
        state = std::make_unique<JsonStore>(paths.data, paths.database() + "/state.json", 1);
        launcher.setStateStore(state.get());

        QObject::connect(translator.get(), &Translator::changed, &launcher, &Launcher::retranslate);
        QObject::connect(translator.get(), &Translator::changed, &engine, &QQmlEngine::retranslate);
        QObject::connect(&engine, &QQmlEngine::warnings, [this](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.addImageProvider("icon", new IconProvider);
        engine.rootContext()->setContextProperty("translator", translator.get());
        engine.rootContext()->setContextProperty("theme", theme.get());
        engine.rootContext()->setContextProperty("icons", &icons);
        engine.rootContext()->setContextProperty("launcher", &launcher);
        engine.rootContext()->setContextProperty("overlay", false);
        engine.load(QUrl("qrc:/Main.qml"));
        if (engine.rootObjects().isEmpty())
            return;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        role = std::make_unique<FakeRole>(window, fillsScreen);
        surface = std::make_unique<Surface>(window, role.get(), hyprland, mode);
        launcher.setSurface(surface.get());
    }

    ~Fixture() { QCoreApplication::removeTranslator(translator.get()); }

    QQuickItem *find(const QString &name) const { return item(window->contentItem(), name); }
    QString search() const { return find("search")->property("text").toString(); }
    double opacity() const { return window->contentItem()->opacity(); }
    QString row(int index, int role = RowsModel::IdRole) {
        RowsModel *rows = launcher.rows();
        return rows->data(rows->index(index), role).toString();
    }
    // Shown, with the keyboard.
    bool open() {
        surface->prepare();
        launcher.show();
        return QTest::qWaitForWindowActive(window);
    }
};

// QTest types whole strings into widgets only; a window gets one key at a time.
void type(QWindow *window, const QString &text) {
    for (const QChar c : text)
        QTest::keyClick(window, c.toLatin1());
}

// The last run of the script command in `file`, or an empty call.
Support::FakePlatform::Call lastScript(const Support::FakePlatform &platform, const QString &file) {
    for (auto call = platform.ran.crbegin(); call != platform.ran.crend(); ++call)
        if (call->program == "bash" && call->arguments.value(2) == "script" && call->arguments.value(4).endsWith("/" + file))
            return *call;
    return {};
}

} // namespace

class WindowTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void theSurfaceIsMappedOnceAndHiddenInPlace() {
        Fixture f;
        QVERIFY(f.window);
        QVERIFY(!f.window->isVisible());
        f.surface->prepare();
        // Mapped at start, hidden: nothing drawn, no input, no keyboard.
        QVERIFY(f.window->isVisible());
        QCOMPARE(f.role->keyboard, QList<bool>{false});
        QVERIFY(f.window->flags().testFlag(Qt::WindowTransparentForInput));
        QCOMPARE(f.opacity(), 0.0);
        QVERIFY(QTest::qWaitForWindowExposed(f.window));

        QSignalSpy mapped(f.window, &QWindow::visibleChanged);
        for (int round = 0; round < 3; ++round) {
            f.launcher.show();
            QVERIFY(f.surface->shown());
            QVERIFY(f.surface->contentVisible());
            QCOMPARE(f.opacity(), 1.0);
            QCOMPARE(f.role->keyboard.last(), true);
            QVERIFY(!f.window->flags().testFlag(Qt::WindowTransparentForInput));

            f.launcher.hide();
            QVERIFY(!f.surface->contentVisible());
            QCOMPARE(f.opacity(), 0.0);
            QCOMPARE(f.role->keyboard.last(), false);
            QVERIFY(f.window->flags().testFlag(Qt::WindowTransparentForInput));
        }
        // Never unmapped, never mapped again.
        QCOMPARE(mapped.count(), 0);
        QVERIFY(f.window->isVisible());
        QCOMPARE(f.surface->timings().size(), 3);
        for (const Surface::Timing &timing : f.surface->timings())
            QVERIFY(!timing.remapped);
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void theRemapWayMapsOnEveryShow() {
        Fixture f(Surface::Mode::Remap);
        f.surface->prepare();
        QVERIFY(!f.window->isVisible());
        f.launcher.show();
        QVERIFY(f.window->isVisible());
        f.launcher.hide();
        QVERIFY(!f.window->isVisible());
        f.launcher.show();
        QVERIFY(f.window->isVisible());
        QCOMPARE(f.surface->timings().size(), 2);
        QVERIFY(f.surface->timings().last().remapped);
    }

    void keysTypedBeforeTheFirstFrameLandInTheSearchField() {
        // Filling a screen it hasn't got the size of yet: the card stays
        // transparent, as it does until the monitor's scale has landed.
        Fixture f(Surface::Mode::KeepMapped, true);
        f.window->resize(640, 400);
        f.surface->prepare();
        QVERIFY(QTest::qWaitForWindowExposed(f.window));
        f.launcher.show();
        f.launcher.setQuery("left from before");
        f.launcher.hide();

        // The hotkey, then keys at once: no frame, no event loop in between.
        // The query from before is still there, selected, so they replace it.
        f.launcher.show();
        QVERIFY(!f.surface->contentVisible());
        QCOMPARE(f.search(), QString("left from before"));
        QCOMPARE(f.find("search")->property("selectedText").toString(), QString("left from before"));
        type(f.window, "fir");
        QCOMPARE(f.search(), QString("fir"));
        QCOMPARE(f.launcher.query(), QString("fir"));
        QVERIFY(!f.surface->contentVisible());

        // The size and scale land; what was typed is still there.
        f.window->resize(f.window->screen()->size());
        QTRY_VERIFY(f.surface->contentVisible());
        type(f.window, "e");
        QCOMPARE(f.search(), QString("fire"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void theCardShowsAnywayIfTheScaleNeverMatches() {
        Fixture f(Surface::Mode::KeepMapped, true);
        f.window->resize(300, 200);
        f.surface->prepare();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("never matched its monitor"));
        f.launcher.show();
        QVERIFY(!f.surface->contentVisible());
        QTRY_VERIFY_WITH_TIMEOUT(f.surface->contentVisible(), 1000);
        QCOMPARE(f.opacity(), 1.0);
    }

    void eachShowIsTimedToItsFirstFrame() {
        Fixture f;
        f.surface->prepare();
        QVERIFY(QTest::qWaitForWindowExposed(f.window));
        f.launcher.show(1);
        QTRY_VERIFY(f.surface->timings().last().frame > 0);
        const Surface::Timing timing = f.surface->timings().last();
        QCOMPARE(timing.client, 1);
        QVERIFY(timing.keyboard >= timing.request);
        QVERIFY(timing.frame >= timing.request);
        const QJsonObject json = f.surface->timingsJson().last().toObject();
        QVERIFY(json.value("requestToFrameMs").toDouble() >= 0);
        QVERIFY(json.value("requestToFrameMs").toDouble() < 5000);
    }

    void aLargeIconIsDrawnFromTheThemesScalablePicture() {
        // A theme with a 16 px picture in red and a scalable one in blue:
        // the detail pane's large icon has an address of its own, at its own
        // size, and comes from the scalable picture, never the small one
        // blown up.
        QTemporaryDir dir;
        const QString theme = dir.path() + "/omago-test";
        QVERIFY(QDir().mkpath(theme + "/16x16/places") && QDir().mkpath(theme + "/scalable/places"));
        QFile index(theme + "/index.theme");
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write("[Icon Theme]\nName=omago-test\nDirectories=16x16/places,scalable/places\n\n"
                    "[16x16/places]\nSize=16\nType=Fixed\n\n"
                    "[scalable/places]\nSize=128\nMinSize=8\nMaxSize=512\nType=Scalable\n");
        index.close();
        QImage small(16, 16, QImage::Format_ARGB32);
        small.fill(Qt::red);
        QVERIFY(small.save(theme + "/16x16/places/folder.png"));
        QFile svg(theme + "/scalable/places/folder.svg");
        QVERIFY(svg.open(QIODevice::WriteOnly));
        svg.write("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"128\" height=\"128\">"
                  "<rect width=\"128\" height=\"128\" fill=\"#0000ff\"/></svg>");
        svg.close();

        const QStringList paths = QIcon::themeSearchPaths();
        const QString name = QIcon::themeName();
        QIcon::setThemeSearchPaths({dir.path()});
        QIcon::setThemeName("omago-test");
        Icons icons;
        QCOMPARE(icons.source("folder"), QStringLiteral("image://icon/folder"));
        QCOMPARE(icons.source("x-nothing-here|folder", 64), QStringLiteral("image://icon/folder?64"));
        IconProvider provider;
        QSize size;
        const QImage large = provider.requestPixmap("folder?64", &size, QSize()).toImage();
        QIcon::setThemeSearchPaths(paths);
        QIcon::setThemeName(name);
        QCOMPARE(size, QSize(64, 64));
        QCOMPARE(QColor(large.pixel(32, 32)), QColor(Qt::blue));
    }

    void theKeysMoveTheSelectionAndRun() {
        Fixture f;
        QVERIFY(f.open());
        // The heading is passed over: the first favourite.
        QCOMPARE(f.launcher.selected(), 1);
        QCOMPARE(f.launcher.selectedId(), QString("omarchy:system.lock"));
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.selectedId(), QString("app:omawrite"));
        // The next heading is passed over too.
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.selected(), 4);
        QTest::keyClick(f.window, Qt::Key_Up);
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(f.launcher.selected(), 1);
        QTest::keyClick(f.window, Qt::Key_PageDown);
        QVERIFY(f.launcher.selected() > 8);

        type(f.window, "omacalc");
        QCOMPARE(f.launcher.selectedId(), QString("app:omacalc"));
        auto *action = f.find("primaryAction");
        QVERIFY(action);
        QCOMPARE(action->property("text").toString(), QString("Open Application"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.platform.lastStarted().program, QString("uwsm-app"));
        QCOMPARE(f.platform.lastStarted().arguments, (QStringList{"--", "gtk-launch", "--", "omacalc.desktop"}));
        QVERIFY(!f.launcher.shown());
        // Opened after typing "omacalc": learned.
        const QList<Ranker::SearchTerm> terms = f.frecency->items().value("app:omacalc").searchTerms;
        QVERIFY(std::any_of(terms.begin(), terms.end(), [](const Ranker::SearchTerm &t) { return t.term == "omacalc"; }));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void theRootListsFavoritesSuggestionsCommandsAndApps() {
        Fixture f;
        QVERIFY(f.open());
        QStringList sections;
        for (const Row &row : f.launcher.rows()->rows())
            if (row.kind == Row::Section)
                sections << row.title;
        QCOMPARE(sections, (QStringList{"Favorites", "Suggestions", "Commands", "Applications"}));
        QCOMPARE(f.row(0, RowsModel::KindRole), QString("section"));
        // The alias as a chip on its row.
        type(f.window, "th");
        QCOMPARE(f.launcher.selectedId(), QString("builtin:switch-theme"));
        QCOMPARE(f.row(f.launcher.selected(), RowsModel::AccessoryRole), QString("th"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void theActionPanelFiltersAndRuns() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "folio");
        QCOMPARE(f.launcher.selectedId(), QString("app:folio"));
        QTest::keyClick(f.window, Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(f.launcher.panel(), QString("actions"));
        auto *panel = f.find("actionPanel");
        QVERIFY(panel && panel->isVisible());
        auto *filter = f.find("panelFilter");
        QTRY_VERIFY(filter->hasActiveFocus());
        // What is typed now narrows the actions, not the search.
        type(f.window, "desktop");
        QCOMPARE(f.launcher.query(), QString("folio"));
        QCOMPARE(f.launcher.panelItems().size(), 1);
        QCOMPARE(f.launcher.panelItems().constFirst().toMap().value("id").toString(), QString("copy-id"));
        QTest::keyClick(f.window, Qt::Key_Return);
        // On the clipboard through wl-copy's input, never its arguments.
        QCOMPARE(f.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(f.platform.lastRan().arguments, QStringList());
        QCOMPARE(f.platform.lastRan().input, QByteArray("folio.desktop"));
        // Done, said in Omarchy's OSD.
        QCOMPARE(f.launcher.panel(), QString());
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastOsd(), QString("Copied to Clipboard"));

        // Esc closes the panel before anything else, and typing goes back
        // to the search.
        f.launcher.show();
        QTRY_VERIFY(f.find("search")->hasActiveFocus());
        type(f.window, "folio");
        QTest::keyClick(f.window, Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(f.launcher.panel(), QString("actions"));
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.launcher.panel(), QString());
        QCOMPARE(f.launcher.query(), QString("folio"));
        QTRY_VERIFY(f.find("search")->hasActiveFocus());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void theActionPanelTakesTheListKeys() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "folio");
        QTest::keyClick(f.window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(f.find("panelFilter")->hasActiveFocus());
        QCOMPARE(f.launcher.panelSelected(), 0);
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.panelSelected(), 1);
        QTest::keyClick(f.window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(f.launcher.panelSelected(), 2);
        // Emacs's up, inside a panel.
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.panelSelected(), 1);
        QCOMPARE(f.launcher.filter(), QString("all"));
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(f.launcher.panelSelected(), 0);
        // The list behind stays where it was.
        QCOMPARE(f.launcher.selectedId(), QString("app:folio"));
        // Ctrl+K again closes it, even from its field.
        QTest::keyClick(f.window, Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(f.launcher.panel(), QString());
        QTRY_VERIFY(f.find("search")->hasActiveFocus());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void vimMotionsMoveWithCtrlJK() {
        Fixture f;
        Config config;
        config.navigation = "vim";
        f.launcher.setConfig(config, {});
        QVERIFY(f.open());
        QCOMPARE(f.launcher.selected(), 1);
        QTest::keyClick(f.window, Qt::Key_J, Qt::ControlModifier);
        QCOMPARE(f.launcher.selected(), 2);
        QTest::keyClick(f.window, Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(f.launcher.selected(), 1);
        QCOMPARE(f.launcher.panel(), QString());
        // The actions move to Alt+K.
        QTest::keyClick(f.window, Qt::Key_K, Qt::AltModifier);
        QCOMPARE(f.launcher.panel(), QString("actions"));
        QTest::keyClick(f.window, Qt::Key_J, Qt::ControlModifier);
        QCOMPARE(f.launcher.panelSelected(), 1);
        // Super+J/K, as they arrive inside Omago's submap.
        QTest::keyClick(f.window, Qt::Key_Escape);
        QTest::keyClick(f.window, Qt::Key_J, Qt::MetaModifier);
        QCOMPARE(f.launcher.selected(), 2);
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void theAboutPanelAndTheShortcutsShow() {
        Fixture f;
        QVERIFY(f.open());
        QTest::keyClick(f.window, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(f.launcher.panel(), QString("about"));
        QVERIFY(f.find("aboutPanel")->isVisible());
        QVERIFY(!f.launcher.aboutItems().isEmpty());
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.launcher.panel(), QString());

        QTest::keyClick(f.window, Qt::Key_F1);
        QVERIFY(f.launcher.helpShown());
        QVERIFY(f.find("help")->isVisible());
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.helpShown());
        QVERIFY(f.launcher.shown());
        // ? in an empty field shows them too; in a query it is typed.
        type(f.window, "?");
        QVERIFY(f.launcher.helpShown());
        QCOMPARE(f.launcher.query(), QString());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aCalculationIsACardAndTabGoesOnFromItsAnswer() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "6*7");
        QCOMPARE(f.row(0, RowsModel::KindRole), QString("section"));
        QCOMPARE(f.row(1, RowsModel::KindRole), QString("calculator"));
        QCOMPARE(f.launcher.selectedId(), RootSearch::CalculatorId);
        QTRY_VERIFY(f.find("calculatorCard") && f.find("calculatorCard")->isVisible());
        QCOMPARE(f.find("question")->property("text").toString(), QString("6*7"));
        QCOMPARE(f.find("answer")->property("text").toString(), QString("42"));
        QCOMPARE(f.find("primaryAction")->property("text").toString(), QString("Copy Answer"));

        // Tab: the answer is the new query, with the cursor after it.
        QTest::keyClick(f.window, Qt::Key_Tab);
        QCOMPARE(f.launcher.query(), QString("42"));
        QCOMPARE(f.search(), QString("42"));
        type(f.window, "+8");
        QCOMPARE(f.launcher.query(), QString("42+8"));
        QTRY_COMPARE(f.find("answer")->property("text").toString(), QString("50"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(f.platform.lastRan().input, QByteArray("50"));
        QCOMPARE(f.calculator->history().first().query, QString("42+8"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aColourAnswerShowsItsSwatch() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "#7aa2f7");
        QCOMPARE(f.launcher.selectedId(), RootSearch::CalculatorId);
        QCOMPARE(f.row(1, RowsModel::SwatchRole), QString("#7aa2f7"));
        QTRY_VERIFY(f.find("swatch") && f.find("swatch")->isVisible());
        QCOMPARE(f.find("swatch")->property("color").value<QColor>(), QColor("#7aa2f7"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void calculatorHistoryListsDeletesAndEmpties() {
        Fixture f;
        QVERIFY(f.open());
        const int saved = int(f.calculator->history().size());
        QVERIFY(saved >= 5);
        type(f.window, "calculator history");
        QCOMPARE(f.launcher.selectedId(), QString("builtin:calculator-history"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("calculator-history"));
        QCOMPARE(f.launcher.placeholder(), QString("Search calculations…"));
        QCOMPARE(f.search(), QString());
        int items = 0;
        QStringList sections;
        for (const Row &row : f.launcher.rows()->rows())
            row.kind == Row::Item ? void(++items) : void(sections << row.title);
        QCOMPARE(items, saved);
        QCOMPARE(sections, (QStringList{"Today", "Earlier"}));

        // Ctrl+D takes the selected entry, even from the search field.
        const QString first = f.launcher.selectedId();
        QTest::keyClick(f.window, Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(f.calculator->history().size(), saved - 1);
        QVERIFY(f.launcher.selectedId() != first);
        QCOMPARE(f.launcher.toastTitle(), QString("Entry deleted"));

        // Ctrl+Shift+D asks first.
        QTest::keyClick(f.window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(f.launcher.alertShown());
        QCOMPARE(f.launcher.alertPrimary(), QString("Delete All"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(f.calculator->history().isEmpty());
        QCOMPARE(f.launcher.rows()->rowCount(), 0);
        QTRY_VERIFY(f.find("empty")->isVisible());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aPasswordIsCopiedFromTheVaultAndClearedAfter() {
        Fixture f;
        f.platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program != "rbw")
                return std::nullopt;
            return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
        };
        QVERIFY(f.open());
        type(f.window, "search passwords");
        QTRY_COMPARE(f.launcher.selectedId(), QString("builtin:search-passwords"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("passwords"));
        QCOMPARE(f.launcher.placeholder(), QString("Search passwords…"));
        // The demo's made-up vault, in rbw.
        QTRY_COMPARE(f.launcher.selectedId(), QString("password:rbw:4d5e6f7a-8b9c-4d0e-1f2a-3b4c5d6e7f8a"));
        type(f.window, "harb");
        QTRY_COMPARE(f.launcher.selectedId(), QString("password:rbw:0d5e3c1a-7f2b-4e8d-9a61-3b2c4d5e6f70"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(!f.launcher.shown());
        QTRY_COMPARE(f.platform.streams.size(), 1);
        QCOMPARE(f.platform.streams[0].call.arguments, (QStringList{"--foreground", "--sensitive"}));
        QCOMPARE(f.platform.streams[0].call.input, QByteArray("made-up-0d5e3c1a"));
        f.platform.flush();
        QVERIFY(f.platform.streams[0].stopped);
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aLinkSearchesOrOpensButAsksBeforeItRunsAnything() {
        Fixture f;
        // A search, typed in the window.
        QCOMPARE(f.launcher.openLink("omago://search?query=omacalc"), QString());
        QVERIFY(f.launcher.shown());
        QCOMPARE(f.launcher.query(), QString("omacalc"));
        QTRY_COMPARE(f.launcher.selectedId(), QString("app:omacalc"));
        f.launcher.hide();

        // An app opens at once, and so does a view.
        QCOMPARE(f.launcher.openLink("omago://run/app:omacalc"), QString());
        QVERIFY(!f.launcher.alertShown());
        QCOMPARE(f.platform.lastStarted().arguments, (QStringList{"--", "gtk-launch", "--", "omacalc.desktop"}));
        QCOMPARE(f.launcher.openLink("omago://run/builtin:clipboard-history"), QString());
        QVERIFY(f.launcher.shown());
        QCOMPARE(f.launcher.viewKind(), QString("clipboard"));
        f.launcher.hide();

        // A script asks first, whatever the page that opened the link wanted.
        const QString script = "script:" + f.paths.scripts() + "/open-project.sh";
        const auto ranProject = [&f] {
            for (const auto &call : f.platform.started + f.platform.ran)
                if (call.arguments.contains("lisbon-trip"))
                    return true;
            return false;
        };
        QCOMPARE(f.launcher.openLink(Deeplink::forCommand(script, {{"argument1", "lisbon-trip"}})), QString());
        QVERIFY(f.launcher.shown());
        QTRY_VERIFY(f.window->isActive());
        QVERIFY(f.launcher.alertShown());
        QCOMPARE(f.launcher.alertTitle(), QString("Run Open Project?"));
        QTRY_VERIFY(f.find("alert")->isVisible());
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.alertShown());
        QVERIFY(!ranProject());
        // ↵ runs it, with the link's argument.
        QCOMPARE(f.launcher.openLink(Deeplink::forCommand(script, {{"argument1", "lisbon-trip"}})), QString());
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(!f.launcher.alertShown());
        QTRY_VERIFY(ranProject());

        // What can't be found, or isn't a link, is said.
        QCOMPARE(f.launcher.openLink("omago://run/builtin:sideways"), QString("There is no command builtin:sideways"));
        QCOMPARE(f.launcher.openLink(Deeplink::forCommand(script, {{"colour", "red"}})),
                 QString("Open Project has no argument colour"));
        QVERIFY(f.launcher.openLink("omago://elsewhere").contains("no link Omago knows"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void shuttingDownAsksFirst() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "shutdown");
        QCOMPARE(f.launcher.selectedId(), QString("omarchy:system.shutdown"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(f.launcher.alertShown());
        QVERIFY(f.find("alert")->isVisible());
        QCOMPARE(f.platform.started.size(), 0);
        // Esc answers no.
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.alertShown());
        QVERIFY(f.launcher.shown());
        QCOMPARE(f.platform.started.size(), 0);
        // ↵ answers yes.
        QTest::keyClick(f.window, Qt::Key_Return);
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.platform.lastStarted().program, QString("bash"));
        QCOMPARE(f.platform.lastStarted().arguments, (QStringList{"-lc", "omarchy-system shutdown"}));
        QVERIFY(!f.launcher.shown());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aSubmenuOpensInPlaceAndBackspaceGoesBack() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "system");
        QCOMPARE(f.launcher.selectedId(), QString("omarchy:system"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(f.launcher.shown());
        QCOMPARE(f.launcher.viewKind(), QString("menu"));
        QCOMPARE(f.launcher.viewTitle(), QString("System"));
        QVERIFY(f.find("viewChip")->isVisible());
        QCOMPARE(f.search(), QString());
        QCOMPARE(f.launcher.selectedId(), QString("omarchy:system.lock"));
        type(f.window, "re");
        QCOMPARE(f.launcher.selectedId(), QString("omarchy:system.reboot"));
        // Backspace empties the field, then goes back with the query as it was.
        QTest::keyClick(f.window, Qt::Key_Backspace);
        QTest::keyClick(f.window, Qt::Key_Backspace);
        QCOMPARE(f.launcher.viewKind(), QString("menu"));
        QTest::keyClick(f.window, Qt::Key_Backspace);
        QCOMPARE(f.launcher.viewKind(), QString("root"));
        QCOMPARE(f.search(), QString("system"));
        QVERIFY(!f.find("viewChip")->isVisible());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aToastOffersUndoOnCtrlT() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "btop");
        QCOMPARE(f.launcher.selectedId(), QString("app:btop"));
        QTest::keyClick(f.window, Qt::Key_D, Qt::AltModifier | Qt::ShiftModifier);
        QVERIFY(f.launcher.toastShown());
        QCOMPARE(f.launcher.toastTitle(), QString("btop disabled"));
        QVERIFY(f.launcher.toastHasActions());
        QVERIFY(f.launcher.selectedId() != "app:btop");
        QTest::keyClick(f.window, Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(f.launcher.panel(), QString("toast"));
        QVERIFY(f.find("actionPanel")->isVisible());
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.panel(), QString());
        QCOMPARE(f.launcher.toastTitle(), QString("btop enabled"));
        QTRY_VERIFY(std::any_of(f.launcher.rows()->rows().begin(), f.launcher.rows()->rows().end(),
                                [](const Row &row) { return row.id == "app:btop"; }));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void upInAnEmptySearchWalksTheHistory() {
        Fixture f;
        QVERIFY(f.open());
        QCOMPARE(f.launcher.selected(), 1);
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(f.launcher.query(), f.frecency->searchHistory().value(0));
        QCOMPARE(f.search(), f.launcher.query());
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(f.launcher.query(), f.frecency->searchHistory().value(1));
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.query(), f.frecency->searchHistory().value(0));
    }

    void ctrlNumberOpensThatRow() {
        Fixture f;
        QVERIFY(f.open());
        QTest::keyClick(f.window, Qt::Key_2, Qt::ControlModifier);
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastStarted().arguments, (QStringList{"--", "gtk-launch", "--", "omawrite.desktop"}));
    }

    void theZoomIsRemembered() {
        Fixture f;
        QVERIFY(f.open());
        QCOMPARE(f.launcher.zoom(), 1.0);
        QTest::keyClick(f.window, Qt::Key_Equal, Qt::ControlModifier);
        QCOMPARE(f.launcher.zoom(), 1.1);
        QVERIFY(f.state->flush());
        QCOMPARE(JsonStore(f.paths.data, f.paths.database() + "/state.json", 1).data().value("zoom").toDouble(), 1.1);
        QTest::keyClick(f.window, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(f.launcher.zoom(), 1.0);
    }

    void ctrlPNarrowsTheRootWhenTheSettingAllows() {
        Fixture f;
        Config config;
        config.rootFilter = true;
        f.launcher.setConfig(config, {});
        QVERIFY(f.open());
        QVERIFY(!f.find("filterChip")->isVisible());
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("applications"));
        QVERIFY(f.find("filterChip")->isVisible());
        for (const Row &row : f.launcher.rows()->rows())
            QVERIFY2(row.kind == Row::Section || row.id.startsWith("app:"), qPrintable(row.id));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void escapeClearsTheQueryThenHides() {
        Fixture f;
        f.surface->prepare();
        f.launcher.show();
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        type(f.window, "mpv");
        QCOMPARE(f.launcher.query(), QString("mpv"));
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.launcher.query(), QString());
        QCOMPARE(f.search(), QString());
        QVERIFY(f.launcher.shown());
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.shown());
    }

    void aClickBesideTheCardHidesUnlessTheSettingSaysNot() {
        Fixture f;
        f.surface->prepare();
        f.launcher.show();
        QVERIFY(QTest::qWaitForWindowExposed(f.window));
        auto *card = f.find("card");
        QVERIFY(card);
        // On the card: it stays.
        QTest::mouseClick(f.window, Qt::LeftButton, {}, card->mapToScene(QPointF(20, 20)).toPoint());
        QVERIFY(f.launcher.shown());
        Config config;
        config.keepVisibleOnFocusLoss = true;
        f.launcher.setConfig(config, {});
        QTest::mouseClick(f.window, Qt::LeftButton, {}, QPoint(5, 5));
        QVERIFY(f.launcher.shown());
        f.launcher.setConfig(Config(), {});
        QTest::mouseClick(f.window, Qt::LeftButton, {}, QPoint(5, 5));
        QVERIFY(!f.launcher.shown());
    }

    // The window covers only its own monitor; a click on another one ends
    // Hyprland's focus grab instead, and the window clicked gets the keyboard.
    void aClickOnAnotherMonitorHidesAndFocusesTheWindowThere() {
        QTemporaryDir hypr;
        // The pointer is over the terminal on HDMI-A-1.
        const std::unique_ptr<FakeHyprland> fake = Demo::hyprland(hypr.path());
        Hyprland hyprland(hypr.path());
        Fixture f(Surface::Mode::KeepMapped, false, "en", &hyprland);
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("DP-1"));
        // Grabbed once the window has the keyboard, let go when it hides.
        QVERIFY(f.open());
        QCOMPARE(f.surface->monitor(), QString("DP-1"));
        QCOMPARE(f.role->grabs, QList<bool>{true});
        f.launcher.hide();
        QCOMPARE(f.role->grabs, (QList<bool>{true, false}));
        QVERIFY(fake->received.filter("dispatch").isEmpty());

        // The compositor ended it: nothing is left to let go.
        f.role->grabs.clear();
        QVERIFY(f.open());
        f.role->grabCleared();
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.role->grabs, QList<bool>{true});
        QTRY_COMPARE(fake->received.filter("dispatch").size(), 2);
        QCOMPARE(fake->received.filter("dispatch"),
                 (QStringList{"/dispatch hl.dsp.focus({ window = \"address:0xdeadbeef03\" })",
                              "/dispatch hl.dsp.cursor.move({ x = 2500, y = 500 })"}));

        // On the launcher's own monitor the keyboard is already where it was.
        fake->received.clear();
        fake->answers["cursorpos"] = R"({"x": 300, "y": 300})";
        QVERIFY(f.open());
        f.role->grabCleared();
        QVERIFY(!f.launcher.shown());
        QTRY_VERIFY(fake->received.contains("j/clients"));
        QTest::qWait(50);
        QVERIFY(fake->received.filter("dispatch").isEmpty());

        // Kept open when the setting says so; a grab ended while hidden says nothing.
        Config config;
        config.keepVisibleOnFocusLoss = true;
        f.launcher.setConfig(config, {});
        QVERIFY(f.open());
        f.role->grabCleared();
        QVERIFY(f.launcher.shown());
        f.launcher.setConfig(Config(), {});
        f.launcher.hide();
        f.role->grabCleared();
        QVERIFY(!f.launcher.shown());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void compactModeIsOnlyTheSearchFieldUntilTyping() {
        Fixture f;
        Config config;
        config.mode = "compact";
        f.launcher.setConfig(config, {});
        f.surface->prepare();
        f.launcher.show();
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        auto *card = f.find("card");
        auto *rows = f.find("rows");
        QVERIFY(!rows->isVisible());
        const double compactHeight = card->height();
        type(f.window, "h");
        QVERIFY(rows->isVisible());
        QVERIFY(card->height() > compactHeight);
    }

    void theCardScalesWithZoomAndTextSize() {
        Fixture f;
        f.surface->prepare();
        f.launcher.show();
        QVERIFY(QTest::qWaitForWindowExposed(f.window));
        f.window->resize(1600, 1000);
        auto *card = f.find("card");
        QTRY_COMPARE(card->width(), 750.0);
        QCOMPARE(card->height(), 475.0);
        Config config;
        config.zoom = 1.2;
        f.launcher.setConfig(config, {});
        QCOMPARE(card->width(), 900.0);
        // A quarter down the screen, centred.
        QTRY_COMPARE(card->x(), (1600 - 900) / 2.0);
        QTRY_COMPARE(card->y(), 250.0);
        // Never larger than the screen leaves room for.
        f.window->resize(700, 500);
        QTRY_VERIFY(card->width() <= 700 - 2 * 16);
        QVERIFY(card->y() + card->height() <= 500);
    }

    void aConfigMistakeShowsInTheFooter() {
        Fixture f;
        f.surface->prepare();
        f.launcher.show();
        auto *status = f.find("status");
        QCOMPARE(status->property("text").toString(), QString("Omago"));
        f.launcher.setConfig(Config(), {"config.toml line 2: window.zoom should be between 0.8 and 1.5"});
        QCOMPARE(status->property("text").toString(), QString("config.toml line 2: window.zoom should be between 0.8 and 1.5"));
    }

    void theRowsFollowTheLanguage() {
        Fixture f(Surface::Mode::KeepMapped, false, "da");
        QVERIFY(f.open());
        QCOMPARE(f.row(0, RowsModel::TitleRole), QString("Favoritter"));
        type(f.window, "omacalc");
        QCOMPARE(f.row(f.launcher.selected(), RowsModel::TypeRole), QString("Program"));
        QCOMPARE(f.find("primaryAction")->property("text").toString(), QString("Åbn program"));
        QVERIFY(Support::write(f.dir.path() + "/language", "de\n"));
        QTRY_COMPARE(f.row(0, RowsModel::TitleRole), QString("Ergebnisse"));
        QTRY_COMPARE(f.find("primaryAction")->property("text").toString(), QString("Anwendung öffnen"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void rightToLeftMirrorsTheCard() {
        Fixture f(Surface::Mode::KeepMapped, false, "ar");
        f.surface->prepare();
        f.launcher.show();
        QVERIFY(QTest::qWaitForWindowExposed(f.window));
        auto *search = f.find("search");
        auto *card = f.find("card");
        // The field starts at the right, past the logo.
        QVERIFY(search->mapToItem(card, QPointF(search->width(), 0)).x() < card->width() - 30);
        QVERIFY(search->mapToItem(card, QPointF(0, 0)).x() > 10);
        QCoreApplication::processEvents();
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void switchThemeShowsThePreviewBesideTheListAndApplies() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "switch theme");
        QCOMPARE(f.launcher.selectedId(), QString("builtin:switch-theme"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("themes"));
        // It opens on the theme in use, its picture beside the list.
        QTRY_COMPARE(f.launcher.selectedId(), QString("theme:tokyo-night"));
        QQuickItem *detail = f.find("detail");
        QVERIFY(detail && detail->isVisible());
        QVERIFY(f.find("rows")->width() < detail->width());
        QVERIFY(f.launcher.preview().endsWith("/tokyo-night.png"));
        QCOMPARE(f.find("previewTitle")->property("text").toString(), QString("Tokyo Night"));
        QVERIFY(f.launcher.previewCurrent());
        QTest::keyClick(f.window, Qt::Key_Up);
        QVERIFY(f.launcher.preview().endsWith("/rose-pine.png"));
        QVERIFY(!f.launcher.previewCurrent());
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.platform.lastStarted().program, QString("omarchy-theme-set"));
        QCOMPARE(f.platform.lastStarted().arguments, QStringList({"rose-pine"}));
        QVERIFY(!f.launcher.shown());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void snippetsAreFoundByKeywordAndShownWithTheirText() {
        QTemporaryDir hypr;
        const std::unique_ptr<FakeHyprland> fake = Demo::hyprland(hypr.path());
        Hyprland hyprland(hypr.path());
        Fixture f(Surface::Mode::KeepMapped, false, "en", &hyprland);
        QVERIFY(f.open());
        // A keyword finds its snippet first, as an alias does.
        type(f.window, ";addr");
        QTRY_COMPARE(f.launcher.selectedId(), QString("snippet:home-address.md"));
        QTRY_COMPARE(f.launcher.primaryAction(), QString("Paste to Chromium"));

        // Search Snippets: by name, the text beside the list.
        f.launcher.setQuery(QString());
        type(f.window, "search snippets");
        QCOMPARE(f.launcher.selectedId(), QString("builtin:search-snippets"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("snippets"));
        QCOMPARE(f.launcher.placeholder(), QString("Search by name or keyword…"));
        QTRY_VERIFY(f.find("detail") && f.find("detail")->isVisible());
        QCOMPARE(f.launcher.selectedId(), QString("snippet:bug-report.md"));
        QVERIFY(f.find("clipboardText")->property("text").toString().startsWith("## Steps\n{cursor}"));

        // A snippet with arguments asks for them in pills before it pastes.
        type(f.window, "meeting");
        QTRY_COMPARE(f.launcher.selectedId(), QString("snippet:meeting-reply.md"));
        QCOMPARE(f.launcher.arguments().size(), 2);
        // The dropdown starts on its first option.
        QCOMPARE(f.launcher.argumentValues().value("Answer").toString(), QString("I'll be there"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.argumentFocus(), 0);
        QVERIFY(f.launcher.shown());
    }

    void theSelectionOpensWhatCanBeDoneWithIt() {
        Fixture f;
        QVERIFY(f.window);
        // The made-up desktop's selection and clipboard.
        const auto previous = f.platform.respond;
        f.platform.respond = [previous](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return previous(call);
        };
        f.surface->prepare();
        f.launcher.openSelection(0, false);
        QTRY_VERIFY(f.launcher.shown());
        QTRY_COMPARE(f.launcher.viewKind(), QString("text"));
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        QCOMPARE(f.row(0, RowsModel::KindRole), QString("section"));
        // A sentence is offered for translation first, then what AI can do
        // with it, then its transforms.
        QCOMPARE(f.row(1), QString("text:translate"));
        QCOMPARE(f.row(3), QString("text:ai:fix-spelling"));
        QTest::keyClick(f.window, Qt::Key_Down);
        QTRY_COMPARE(f.launcher.selectedId(), QString("text:ai:fix-spelling"));
        QCOMPARE(f.launcher.primaryAction(), QString("Fix Spelling and Grammar"));
        int upper = -1;
        for (int i = 0; i < f.launcher.rows()->rowCount() && upper < 0; ++i)
            if (f.row(i) == "text:upper")
                upper = i;
        QVERIFY(upper > 3);
        f.launcher.select(upper);
        QTRY_COMPARE(f.launcher.selectedId(), QString("text:upper"));
        QTRY_VERIFY(f.find("detail")->isVisible());
        QCOMPARE(f.launcher.detail().value("text").toString(), QString("SHIP THE NEW RELEASE ON FRIDAY"));
        QCOMPARE(f.launcher.primaryAction(), QString("Replace Selection"));

        // Typed, the rows narrow; Tab goes on with the result.
        type(f.window, "snake");
        QTRY_COMPARE(f.row(0), QString("text:snake"));
        QTest::keyClick(f.window, Qt::Key_Tab);
        QTRY_COMPARE(f.launcher.depth(), 2);
        QCOMPARE(f.search(), QString());
        QTRY_COMPARE(f.launcher.detail().value("text").toString(), QString("SHIP_THE_NEW_RELEASE_ON_FRIDAY"));

        // ↵ puts the result in the selection's place.
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        Support::FakePlatform::Call copied;
        for (const auto &call : f.platform.ran)
            if (call.program == "wl-copy")
                copied = call;
        QCOMPARE(copied.input, QByteArray("SHIP_THE_NEW_RELEASE_ON_FRIDAY"));
        QTRY_COMPARE(f.platform.lastStarted().program, QString("wtype"));
        QVERIFY(f.warnings.isEmpty());
    }

    void theSelectionIsTranslatedAndReplaced() {
        Fixture f;
        QVERIFY(f.window);
        // The made-up desktop's selection, and Google's made-up answers.
        const auto previous = f.platform.respond;
        f.platform.respond = [previous](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste" || call.program == "curl")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return previous(call);
        };
        f.surface->prepare();
        f.launcher.openSelection(0, false);
        QTRY_COMPARE(f.launcher.viewKind(), QString("text"));
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        QCOMPARE(f.row(1), QString("text:translate"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("translate"));
        QTRY_COMPARE(f.row(1), QString("translate:result"));
        // The text went on curl's input, never in its arguments.
        Support::FakePlatform::Call asked;
        for (const auto &call : f.platform.ran)
            if (call.program == "curl")
                asked = call;
        QCOMPARE(asked.input, QByteArray("q=Ship%20the%20new%20release%20on%20Friday"));
        QVERIFY(!asked.arguments.join(' ').contains("Ship"));

        // Another language is picked by its name, in this view's place.
        type(f.window, "german");
        QTRY_COMPARE(f.row(1), QString("translate:to:de"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.depth(), 2);
        QTRY_COMPARE(f.row(1), QString("translate:result"));
        QCOMPARE(f.search(), QString());
        QTRY_VERIFY(f.find("detail")->isVisible());
        QTRY_COMPARE(f.launcher.detail().value("text").toString(), QString("Das neue Release am Freitag ausliefern"));
        QCOMPARE(f.launcher.primaryAction(), QString("Replace Selection"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        Support::FakePlatform::Call copied;
        for (const auto &call : f.platform.ran)
            if (call.program == "wl-copy")
                copied = call;
        QCOMPARE(copied.input, QByteArray("Das neue Release am Freitag ausliefern"));
        QVERIFY(f.warnings.isEmpty());
    }

    void aWifiPasswordIsMaskedAndNeverShown() {
        Fixture f;
        const auto previous = f.platform.respond;
        f.platform.respond = [previous](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "omarchy-network-wifi")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return previous(call);
        };
        QVERIFY(f.open());
        f.launcher.run("builtin:wifi");
        QTRY_COMPARE(f.launcher.viewKind(), QString("wifi"));
        type(f.window, "tidewater");
        QTRY_COMPARE(f.row(0), Backend::NetworkPrefix + "Tidewater 5G");
        QCOMPARE(f.launcher.primaryAction(), QString("Connect with Password…"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(f.launcher.secret());
        // TextInput.Password and TextInput.Normal.
        auto *field = f.find("search");
        QCOMPARE(field->property("echoMode").toInt(), 2);
        type(f.window, "hunter22");
        QTRY_COMPARE(f.row(0, RowsModel::TitleRole), QString("Password for Tidewater 5G"));
        for (int i = 0; i < f.launcher.rows()->rowCount(); ++i) {
            QVERIFY(!f.row(i, RowsModel::TitleRole).contains("hunter22"));
            QVERIFY(!f.row(i, RowsModel::SubtitleRole).contains("hunter22"));
        }
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        Support::FakePlatform::Call connect;
        for (const auto &call : f.platform.ran)
            if (call.program == "omarchy-network-wifi" && call.arguments.contains("--password-stdin"))
                connect = call;
        QCOMPARE(connect.input, QByteArray("hunter22\n"));
        QVERIFY(!connect.arguments.join(' ').contains("hunter22"));
        QCOMPARE(field->property("echoMode").toInt(), 0);
        QCOMPARE(f.search(), QString());
        QVERIFY(f.warnings.isEmpty());
    }

    void aTimerIsSetFromTheSearchField() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "timer 10 tea");
        // Below its section's header.
        QTRY_COMPARE(f.row(1), Backend::ReminderId);
        QCOMPARE(f.row(1, RowsModel::TitleRole), QString("tea"));
        QCOMPARE(f.launcher.primaryAction(), QString("Set Reminder"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        Support::FakePlatform::Call run;
        for (const auto &call : f.platform.ran)
            if (call.program == "systemd-run")
                run = call;
        QVERIFY(run.arguments.contains("--on-active=10m"));
        QVERIFY(!run.arguments.join(' ').contains("tea"));
        QVERIFY(f.warnings.isEmpty());
    }

    void aQueryNamingALanguageShowsItsTranslation() {
        Fixture f;
        const auto previous = f.platform.respond;
        f.platform.respond = [previous](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "curl")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return previous(call);
        };
        QVERIFY(f.open());
        type(f.window, "hello in german");
        QTRY_COMPARE(f.row(1), Backend::TranslationId);
        QTRY_COMPARE(f.row(1, RowsModel::TitleRole), QString("Hallo"));
        QTRY_VERIFY(f.find("calculatorCard") && f.find("calculatorCard")->isVisible());
        QCOMPARE(f.find("answer")->property("text").toString(), QString("Hallo"));
        QCOMPARE(f.find("question")->property("text").toString(), QString("hello"));
        // Asked for once, after the last key.
        int asked = 0;
        for (const auto &call : f.platform.ran)
            asked += call.program == "curl";
        QCOMPARE(asked, 1);
        QCOMPARE(f.launcher.primaryAction(), QString("Copy Translation"));
        QVERIFY(f.warnings.isEmpty());
    }

    void filesAreFoundOpenedAndBrowsedInTheWindow() {
        Fixture f;
        QVERIFY(f.open());
        // Up to five in the root search, below the results.
        type(f.window, "invoice");
        const QString invoice = Files::Prefix + f.home + "/Downloads/invoice-1042.pdf";
        const QString report = Files::Prefix + f.home + "/Documents/Reports/quarterly-report.pdf";
        QTRY_COMPARE(f.launcher.selectedId(), invoice);
        QCOMPARE(f.launcher.primaryAction(), QString("Open"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.platform.lastStarted().program, QString("xdg-open"));
        QCOMPARE(f.platform.lastStarted().arguments, QStringList{invoice.mid(Files::Prefix.size())});
        QTRY_VERIFY(!f.launcher.shown());

        // Search Files opens on the recent files, the one just opened first,
        // with the detail beside.
        QVERIFY(f.open());
        f.launcher.setQuery(QString());
        type(f.window, "search files");
        QTRY_COMPARE(f.launcher.selectedId(), QString("builtin:search-files"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("files"));
        QCOMPARE(f.launcher.placeholder(), QString("Search files, or type a path…"));
        QCOMPARE(f.row(0, RowsModel::TitleRole), QString("Recent Files"));
        QTRY_COMPARE(f.launcher.selectedId(), invoice);
        QCOMPARE(f.row(2), report);
        QTRY_VERIFY(f.find("detail")->isVisible());
        QCOMPARE(f.launcher.detail().value("category").toString(), QString("file"));
        QVERIFY(f.launcher.detail().value("info").toList().size() >= 4);
        // The notes show their text.
        type(f.window, "notes");
        QTRY_COMPARE(f.launcher.selectedId(), Files::Prefix + f.home + "/Documents/notes.md");
        QCOMPARE(f.launcher.detail().value("category").toString(), QString("text"));
        QVERIFY(f.launcher.detail().value("text").toString().startsWith("# Notes"));
        // Ctrl+P narrows it to one kind.
        f.launcher.setQuery(QString());
        type(f.window, "rep");
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filterTitle(), QString("Folders"));
        QTRY_VERIFY(f.find("filterChip")->isVisible());
        QTRY_COMPARE(f.launcher.selectedId(), Files::Prefix + f.home + "/Documents/Reports");
        // Tab lists the folder, and Esc comes back.
        QTest::keyClick(f.window, Qt::Key_Tab);
        QCOMPARE(f.search(), QString("~/Documents/Reports/"));
        QTRY_COMPARE(f.launcher.selectedId(), report);
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.search(), QString("rep"));
        QCOMPARE(f.launcher.filterTitle(), QString("Folders"));
        // Round the kinds, back to all of them.
        QStringList kinds;
        for (int i = 0; i < 6; ++i) {
            QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
            kinds << f.launcher.filterTitle();
        }
        QCOMPARE(kinds, QStringList({"Documents", "Images", "Audio & Video", "PDFs", "Code", "All Files"}));
        QTRY_VERIFY(!f.find("filterChip")->isVisible());

        // A path typed lists it; Ctrl+O opens a file with another app.
        f.launcher.setQuery(QString());
        type(f.window, "~/Downloads/inv");
        QTRY_COMPARE(f.launcher.selectedId(), invoice);
        QCOMPARE(f.row(0, RowsModel::TitleRole), QString("~/Downloads"));
        QTest::keyClick(f.window, Qt::Key_O, Qt::ControlModifier);
        QCOMPARE(f.launcher.viewKind(), QString("open-with"));
        QCOMPARE(f.launcher.viewTitle(), QString("Open “invoice-1042.pdf” With"));
        QTRY_VERIFY(f.launcher.selectedId().startsWith(Backend::OpenWithPrefix));
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.launcher.viewKind(), QString("files"));

        // Ctrl+D asks before the trash; Esc keeps the file.
        QTest::keyClick(f.window, Qt::Key_D, Qt::ControlModifier);
        QVERIFY(f.launcher.alertShown());
        QCOMPARE(f.launcher.alertTitle(), QString("Move to Trash?"));
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.alertShown());
        QVERIFY(QFile::exists(f.home + "/Downloads/invoice-1042.pdf"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aSnippetIsWrittenAndEditedInTheWindow() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "create snippet");
        QTRY_COMPARE(f.launcher.selectedId(), QString("builtin:create-snippet"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("snippet-form"));
        QCOMPARE(f.launcher.viewTitle(), QString("Create Snippet"));
        QTRY_VERIFY(f.find("snippetForm")->isVisible());
        QVERIFY(!f.find("rows")->isVisible());
        QVERIFY(!f.find("empty")->isVisible());
        QCOMPARE(f.launcher.placeholder(), QString("Snippet name"));
        QCOMPARE(f.launcher.primaryAction(), QString("Save Snippet"));
        QCOMPARE(f.search(), QString());
        QTRY_VERIFY(f.find("search")->hasActiveFocus());
        type(f.window, "Greeting");
        QCOMPARE(f.search(), QString("Greeting"));

        // ↵ in the name goes on to the text, where it is a new line.
        QTest::keyClick(f.window, Qt::Key_Return);
        QQuickItem *text = f.find("snippetText");
        QTRY_VERIFY(text->hasActiveFocus());
        type(f.window, "Hi");
        QTest::keyClick(f.window, Qt::Key_Return);
        type(f.window, "there");
        QCOMPARE(text->property("text").toString(), QString("Hi\nthere"));
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(text->property("cursorPosition").toInt(), 2);
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.viewKind(), QString("snippet-form"));

        // Tab goes on to the keyword, and round to the name.
        QTest::keyClick(f.window, Qt::Key_Tab);
        QQuickItem *keyword = f.find("snippetKeyword");
        QTRY_VERIFY(keyword->hasActiveFocus());
        type(f.window, ";hi");
        QTest::keyClick(f.window, Qt::Key_Tab);
        QTRY_VERIFY(f.find("search")->hasActiveFocus());
        QTest::keyClick(f.window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY(keyword->hasActiveFocus());

        // Esc asks before what was written goes; Esc again keeps it.
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(f.launcher.alertShown());
        QCOMPARE(f.launcher.alertTitle(), QString("Discard Changes?"));
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.alertShown());
        QCOMPARE(f.launcher.viewKind(), QString("snippet-form"));
        QCOMPARE(f.search(), QString("Greeting"));

        // ↵ in the keyword saves, and the window goes back.
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("root"));
        QVERIFY(f.launcher.shown());
        QCOMPARE(f.launcher.toastTitle(), QString("Snippet saved"));
        const QString path = f.paths.snippets() + "/greeting.md";
        QCOMPARE(Support::read(path), QByteArray("---\nname: Greeting\nkeyword: ;hi\n---\nHi\nthere\n"));

        // Edited from Search Snippets with Ctrl+E, starting in its text.
        QCOMPARE(f.search(), QString("create snippet"));
        f.launcher.setQuery(QString());
        type(f.window, "search snippets");
        QTRY_COMPARE(f.launcher.selectedId(), QString("builtin:search-snippets"));
        QTest::keyClick(f.window, Qt::Key_Return);
        type(f.window, "greeting");
        QTRY_COMPARE(f.launcher.selectedId(), QString("snippet:greeting.md"));
        QTest::keyClick(f.window, Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(f.launcher.viewKind(), QString("snippet-form"));
        QCOMPARE(f.launcher.viewTitle(), QString("Edit Snippet"));
        QCOMPARE(f.search(), QString("Greeting"));
        QCOMPARE(text->property("text").toString(), QString("Hi\nthere"));
        QCOMPARE(keyword->property("text").toString(), QString(";hi"));
        QTRY_VERIFY(text->hasActiveFocus());
        type(f.window, "!");
        QTest::keyClick(f.window, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(f.launcher.viewKind(), QString("snippets"));
        QCOMPARE(f.search(), QString("greeting"));
        QTRY_COMPARE(f.launcher.selectedId(), QString("snippet:greeting.md"));
        QCOMPARE(Support::read(path), QByteArray("---\nname: Greeting\nkeyword: ;hi\n---\nHi\nthere!\n"));

        // Gone without a word (the window closed, the timeout passed), it
        // comes back as it was left.
        QTest::keyClick(f.window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(text->hasActiveFocus());
        type(f.window, "?");
        f.launcher.hide();
        f.launcher.popToRoot();
        QVERIFY(f.open());
        f.launcher.run("builtin:search-snippets");
        type(f.window, "greeting");
        QTRY_COMPARE(f.launcher.selectedId(), QString("snippet:greeting.md"));
        QTest::keyClick(f.window, Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(text->property("text").toString(), QString("Hi\nthere!?"));
        // Discarded on purpose, it is gone.
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(f.launcher.alertShown());
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("snippets"));
        QTest::keyClick(f.window, Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(text->property("text").toString(), QString("Hi\nthere!"));
        // Unchanged, it closes without asking.
        QTest::keyClick(f.window, Qt::Key_Escape);
        QVERIFY(!f.launcher.alertShown());
        QCOMPARE(f.launcher.viewKind(), QString("snippets"));
        QCOMPARE(Support::read(path), QByteArray("---\nname: Greeting\nkeyword: ;hi\n---\nHi\nthere!\n"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void clipboardHistoryShowsEachEntryBesideTheList() {
        QTemporaryDir hypr;
        const std::unique_ptr<FakeHyprland> fake = Demo::hyprland(hypr.path());
        Hyprland hyprland(hypr.path());
        Fixture f(Surface::Mode::KeepMapped, false, "en", &hyprland);
        QVERIFY(f.open());
        type(f.window, "clipboard history");
        QCOMPARE(f.launcher.selectedId(), QString("builtin:clipboard-history"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("clipboard"));
        // The pinned line first, its text in the pane beside the list.
        QTRY_VERIFY(f.find("detail") && f.find("detail")->isVisible());
        QCOMPARE(f.launcher.detail().value("text").toString(), QString("ssh harbour.example.org"));
        QCOMPARE(f.find("clipboardText")->property("text").toString(), QString("ssh harbour.example.org"));
        QTRY_COMPARE(f.launcher.primaryAction(), QString("Paste to Chromium"));

        // Ctrl+P narrows it to one type at a time.
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("text"));
        QVERIFY(f.find("filterChip")->isVisible());
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("image"));
        QVERIFY(!f.launcher.detail().value("image").toString().isEmpty());
        QTRY_VERIFY(f.find("clipboardImage")->isVisible());
        for (int i = 0; i < 4; ++i)
            QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("all"));
        QVERIFY(!f.find("filterChip")->isVisible());

        // Ctrl+Shift+P pins, Ctrl+D deletes, both in place.
        const int before = int(f.clipboard->entries().size());
        QTest::keyClick(f.window, Qt::Key_Down);
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(f.launcher.toastTitle(), QString("Pinned"));
        QTest::keyClick(f.window, Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(f.clipboard->entries().size(), before - 1);
        QVERIFY(f.launcher.shown());
        // Going back leaves the filter behind.
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QTest::keyClick(f.window, Qt::Key_Escape);
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.launcher.viewKind(), QString("root"));
        QCOMPARE(f.launcher.filter(), QString("all"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void emojiAndSymbolsIsAGridMovedWithTheArrowKeys() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "emoji");
        QCOMPARE(f.launcher.selectedId(), QString("builtin:emoji-picker"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.viewKind(), QString("emoji"));
        QVERIFY(f.launcher.grid());
        // The demo's pins first, then what it used most, eight to a line.
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:🌊"));
        QCOMPARE(f.launcher.rows()->rows().at(1).cells.size(), 2);
        QCOMPARE(f.launcher.rows()->rows().at(3).cells.size(), 7);
        QCOMPARE(f.launcher.rows()->rows().at(5).cells.size(), 8);
        QTRY_VERIFY(f.find("selectedCell") && f.find("selectedCell")->isVisible());
        QCOMPARE(f.find("status")->property("text").toString(), QString("Water Wave"));

        // ← and → go along a line and on to the next; ↑ and ↓ keep the column.
        QTest::keyClick(f.window, Qt::Key_Right);
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:⚓"));
        QTest::keyClick(f.window, Qt::Key_Right);
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:👍"));
        QCOMPARE(f.launcher.selectedColumn(), 0);
        QTest::keyClick(f.window, Qt::Key_Left);
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:⚓"));
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.selectedColumn(), 1);
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:😃"));
        QCOMPARE(f.find("status")->property("text").toString(), QString("Grinning Face With Big Eyes"));
        QCOMPARE(f.launcher.primaryAction(), QString("Paste to Active App"));

        // Ctrl+P shows one category at a time.
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("Smileys & Emotion"));
        QCOMPARE(f.launcher.filterTitle(), QString("Smileys & Emotion"));
        QVERIFY(f.find("filterChip")->isVisible());
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:😀"));
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("People & Body"));

        // A search lists the matches; Ctrl+Shift+P pins in place, ↵ pastes.
        type(f.window, "anchor");
        QCOMPARE(f.launcher.filter(), QString("People & Body"));
        QCOMPARE(f.launcher.rows()->rowCount(), 0);
        for (int i = 0; i < 8; ++i)
            QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.launcher.filter(), QString("all"));
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:⚓"));
        QTest::keyClick(f.window, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(f.launcher.toastTitle(), QString("Unpinned"));
        QCOMPARE(f.launcher.selectedId(), QString::fromUtf8("emoji:⚓"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(QString::fromUtf8(f.platform.lastRan().input), QString::fromUtf8("⚓"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void switchThemeWaitsForTheListThenOpensOnTheCurrentTheme() {
        Fixture f;
        f.surface->prepare();
        f.platform.holdRuns = true;
        QCOMPARE(f.launcher.run("builtin:switch-theme"), QString());
        QCOMPARE(f.launcher.rows()->rowCount(), 0);
        QTRY_VERIFY(f.find("empty")->isVisible());
        f.platform.answerPending();
        QTRY_COMPARE(f.launcher.selectedId(), QString("theme:tokyo-night"));
        QVERIFY(!f.find("empty")->isVisible());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void switchWindowsListsEveryWindowAndCtrlWClosesOne() {
        QTemporaryDir hypr;
        const std::unique_ptr<FakeHyprland> fake = Demo::hyprland(hypr.path());
        Hyprland hyprland(hypr.path());
        Fixture f(Surface::Mode::KeepMapped, false, "en", &hyprland);
        f.surface->prepare();
        // From a key binding, straight into the view.
        QCOMPARE(f.launcher.run("builtin:switch-windows"), QString());
        QVERIFY(f.launcher.shown());
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        QCOMPARE(f.launcher.viewKind(), QString("windows"));
        QTRY_COMPARE(f.launcher.selectedId(), QString("window:0xdeadbeef01"));
        QCOMPARE(f.launcher.rows()->rowCount(), 5);
        QCOMPARE(f.row(4, RowsModel::TypeRole), QString("Minimized"));
        QVERIFY(!f.find("detail")->isVisible());
        QTest::keyClick(f.window, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(fake->received.contains("/dispatch hl.dsp.window.close({ window = \"address:0xdeadbeef01\" })"));
        QVERIFY(f.launcher.shown());
        QVERIFY(f.launcher.toastShown());
        QVERIFY(f.search().isEmpty());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aScriptsArgumentsAreFilledInPillsBesideTheSearch() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "open pro");
        QTRY_COMPARE(f.row(f.launcher.selected()), Scripts::Prefix + f.paths.scripts() + "/open-project.sh");
        QTRY_VERIFY(f.find("pills")->isVisible());
        QVERIFY(f.find("pill0") && f.find("pill1"));

        // ↵ with the project not picked asks for it in its pill.
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(f.launcher.argumentFocus(), 0);
        QVERIFY(f.launcher.shown());
        QCOMPARE(lastScript(f.platform, "open-project.sh").program, QString());

        // ← → step through the choices, and a first letter jumps to one.
        QTest::keyClick(f.window, Qt::Key_Right);
        QCOMPARE(f.launcher.argumentValues().value("argument1").toString(), QString("tide-tables"));
        QTest::keyClick(f.window, Qt::Key_Right);
        QCOMPARE(f.launcher.argumentValues().value("argument1").toString(), QString("harbour-map"));
        QTest::keyClick(f.window, Qt::Key_Left);
        QCOMPARE(f.launcher.argumentValues().value("argument1").toString(), QString("tide-tables"));
        QTest::keyClick(f.window, Qt::Key_L);
        QCOMPARE(f.launcher.argumentValues().value("argument1").toString(), QString("lisbon-trip"));

        // Tab goes on to the branch, which is typed into; the search stays.
        QTest::keyClick(f.window, Qt::Key_Tab);
        QCOMPARE(f.launcher.argumentFocus(), 1);
        type(f.window, "dev");
        QCOMPARE(f.launcher.argumentValues().value("argument2").toString(), QString("dev"));
        QCOMPARE(f.search(), QString("open pro"));

        // Shift+Tab goes back, Esc to the search, which keeps its keys.
        QTest::keyClick(f.window, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(f.launcher.argumentFocus(), 0);
        QTest::keyClick(f.window, Qt::Key_Escape);
        QCOMPARE(f.launcher.argumentFocus(), -1);
        QTRY_VERIFY(f.find("search")->hasActiveFocus());
        QVERIFY(f.launcher.shown());

        // ↵ runs it with them, hidden, and says how it went.
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(lastScript(f.platform, "open-project.sh").arguments.mid(5), (QStringList{"lisbon-trip", "dev"}));
        QCOMPARE(f.platform.lastOsd(), QString("Opened lisbon-trip"));
        QVERIFY(f.launcher.argumentValues().isEmpty());
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aScriptsOutputShowsInItsOwnView() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "disk usage");
        QTRY_COMPARE(f.row(f.launcher.selected()), Scripts::Prefix + f.paths.scripts() + "/disk-usage.sh");
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("script-output"));
        QVERIFY(f.find("output")->isVisible());
        QVERIFY(!f.find("rows")->isVisible());
        QVERIFY(f.find("search")->property("readOnly").toBool());

        const int job = f.platform.lastStream();
        f.platform.send(job, "\x1b[1mFilesystem\x1b[0m Size\n/dev/a \x1b[31m89%\x1b[0m\n");
        QQuickItem *lines = f.find("outputLines");
        QTRY_COMPARE(lines->property("count").toInt(), 2);
        QCOMPARE(f.find("status")->property("text").toString(), QString("Running…"));

        // Ctrl+. stops it, Ctrl+R runs it again from the start.
        QTest::keyClick(f.window, Qt::Key_Period, Qt::ControlModifier);
        QVERIFY(f.platform.streams.constLast().stopped);
        QTRY_COMPARE(f.find("status")->property("text").toString(), QString("Failed with exit code 143"));
        QTest::keyClick(f.window, Qt::Key_R, Qt::ControlModifier);
        QCOMPARE(f.platform.lastStream(), job + 1);
        QTRY_COMPARE(lines->property("count").toInt(), 0);
        f.platform.send(job + 1, "again\n");
        f.platform.end(job + 1, 0);
        QTRY_COMPARE(f.find("status")->property("text").toString(), QString("Finished"));

        // Esc leaves the view and stops a run still going.
        QTest::keyClick(f.window, Qt::Key_R, Qt::ControlModifier);
        QTest::keyClick(f.window, Qt::Key_Escape);
        QTRY_COMPARE(f.launcher.viewKind(), QString("root"));
        QVERIFY(f.platform.streams.constLast().stopped);
        QVERIFY(f.find("rows")->isVisible());
        QVERIFY(!f.find("search")->property("readOnly").toBool());

        // Back on the search it came from; ↵ copies what it printed, and
        // closes.
        QCOMPARE(f.search(), QString("disk usage"));
        QTRY_COMPARE(f.row(f.launcher.selected()), Scripts::Prefix + f.paths.scripts() + "/disk-usage.sh");
        QTest::keyClick(f.window, Qt::Key_Return);
        f.platform.send(f.platform.lastStream(), "done\n");
        f.platform.end(f.platform.lastStream(), 0);
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(f.platform.lastRan().input, QByteArray("done"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aQuestionIsAnsweredInTheChatAsItIsWritten() {
        Fixture f;
        QVERIFY(f.open());
        f.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        type(f.window, "ask ai");
        QTRY_COMPARE(f.row(f.launcher.selected()), QString("builtin:ask-ai"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("ai"));
        QCOMPARE(f.launcher.placeholder(), QString("Ask anything…"));
        QVERIFY(!f.find("answerView")->isVisible());

        type(f.window, "how do I find big files");
        QTRY_COMPARE(f.row(f.launcher.selected()), QString("ai:ask"));
        QTest::keyClick(f.window, Qt::Key_Return);
        // Asked, the field empties for a follow-up and the chat shows.
        QTRY_COMPARE(f.platform.streams.size(), 1);
        QCOMPARE(f.search(), QString());
        QTRY_VERIFY(f.find("answerView")->isVisible());
        QVERIFY(!f.find("rows")->isVisible());
        QCOMPARE(f.find("aiQuestion")->property("text").toString(), QString("how do I find big files"));
        QCOMPARE(f.find("aiNote")->property("text").toString(), QString("Thinking…"));
        QCOMPARE(f.find("aiStatus")->property("text").toString(), QString("Claude is writing…"));
        QCOMPARE(f.launcher.placeholder(), QString("Ask a follow-up…"));

        // Claude's answer, as the demo makes it up, in two pieces.
        const Support::FakePlatform::Call curl = f.platform.streams[0].call;
        const QByteArray answer = Demo::output(curl.program, curl.arguments, curl.input);
        QVERIFY(!answer.isEmpty());
        f.platform.send(1, answer.left(answer.size() / 2));
        QTRY_VERIFY(f.find("aiAnswer")->property("text").toString().startsWith("Use `fd`"));
        f.platform.send(1, answer.mid(answer.size() / 2));
        f.platform.end(1, 0);
        QTRY_COMPARE(f.find("aiStatus")->property("text").toString(), QString("Claude · claude-opus-5-6"));
        QVERIFY(f.find("aiAnswer")->property("text").toString().endsWith("hidden folders too."));
        QVERIFY(f.find("aiNote")->property("text").toString().isEmpty());

        // Ctrl+R asks again; Esc leaves the chat and stops it.
        QTest::keyClick(f.window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(f.platform.streams.size(), 2);
        QTest::keyClick(f.window, Qt::Key_Escape);
        QTRY_COMPARE(f.launcher.viewKind(), QString("root"));
        QVERIFY(f.platform.streams[1].stopped);

        // Asked from the search, ↵ on the answer copies it and closes.
        type(f.window, "how do I find big files");
        auto askRow = [&f] {
            for (int i = 0; i < f.launcher.rows()->rowCount(); ++i)
                if (f.row(i) == "ai:new")
                    return i;
            return -1;
        };
        QTRY_VERIFY(askRow() >= 0);
        f.launcher.select(askRow());
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("ai"));
        QTRY_COMPARE(f.platform.streams.size(), 3);
        f.platform.send(3, answer);
        f.platform.end(3, 0);
        QTRY_COMPARE(f.row(f.launcher.selected()), QString("ai:answer"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastRan().program, QString("wl-copy"));
        QVERIFY(f.platform.lastRan().input.startsWith("Use `fd` with a size filter"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void anAiCommandOnTheSelectionShowsTheTextThatReplacesIt() {
        Fixture f;
        QVERIFY(f.window);
        // The made-up desktop's selection.
        const auto previous = f.platform.respond;
        f.platform.respond = [previous](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            if (call.program == "wl-paste")
                return Support::FakePlatform::Answer{0, Demo::output(call.program, call.arguments, call.input), {}};
            return previous(call);
        };
        f.platform.answers["secret-tool"] = {0, "sk-ant-made-up\n", {}};
        f.surface->prepare();
        f.launcher.openSelection(0, false);
        QTRY_COMPARE(f.launcher.viewKind(), QString("text"));
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        type(f.window, "improve");
        QTRY_COMPARE(f.row(0), QString("text:ai:improve-writing"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("ai"));
        QTRY_COMPARE(f.platform.streams.size(), 1);
        const Support::FakePlatform::Call curl = f.platform.streams[0].call;
        f.platform.send(1, Demo::output(curl.program, curl.arguments, curl.input));
        f.platform.end(1, 0);
        // Shown as the text it is, to replace the selection with ↵.
        QTRY_COMPARE(f.find("aiAnswer")->property("text").toString(), QString("Let's ship the new release on Friday."));
        QCOMPARE(f.find("aiAnswer")->property("textFormat").toInt(), 0);
        QCOMPARE(f.find("aiQuestion")->property("text").toString(), QString("Improve Writing: Ship the new release on Friday"));
        QTRY_COMPARE(f.launcher.primaryAction(), QString("Replace Selection"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastRan().program, QString("wl-copy"));
        QCOMPARE(f.platform.lastRan().input, QByteArray("Let's ship the new release on Friday."));
        QTRY_COMPARE(f.platform.lastStarted().program, QString("wtype"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aScriptFilterShowsItsRowsForEachQuery() {
        Fixture f;
        QVERIFY(f.open());
        // The made-up tracker answers as the demo's does.
        auto answer = [&f] {
            const Support::FakePlatform::Stream &last = f.platform.streams.constLast();
            const QByteArray output = Demo::output(last.call.program, last.call.arguments, last.call.input);
            f.platform.send(f.platform.lastStream(), output);
            f.platform.end(f.platform.lastStream(), 0);
        };
        type(f.window, "find iss");
        QTRY_COMPARE(f.row(f.launcher.selected()), Scripts::Prefix + f.paths.scripts() + "/find-issue.sh");
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(f.launcher.viewKind(), QString("script-filter"));
        QCOMPARE(f.launcher.placeholder(), QString("Search issues…"));
        QCOMPARE(f.search(), QString());
        QVERIFY(f.launcher.outputRunning());
        answer();
        QTRY_COMPARE(f.launcher.rows()->rowCount(), 4);

        // Typing asks again once it pauses, with only the last query.
        const qsizetype runs = f.platform.streams.size();
        type(f.window, "map");
        QCOMPARE(f.platform.streams.size(), runs);
        f.platform.flush();
        QCOMPARE(f.platform.streams.size(), runs + 1);
        QCOMPARE(f.platform.streams.constLast().call.input, QByteArray("map"));
        answer();
        QTRY_COMPARE(f.launcher.rows()->rowCount(), 2);
        QCOMPARE(f.row(0, RowsModel::TitleRole), QString("Harbour map tiles load slowly on 4G"));

        // ↵ opens the issue's page, and closes.
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastStarted().program, QString("omarchy-launch-browser"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aShellCommandCompletesOnTabAndShowsItsOutput() {
        Fixture f;
        QVERIFY(f.open());
        type(f.window, "> up");
        QTRY_COMPARE(f.row(f.launcher.selected()), Shell::RunId);
        QCOMPARE(f.row(f.launcher.selected() + 1), Shell::ExecPrefix + "uptime");
        QTest::keyClick(f.window, Qt::Key_Tab);
        QTRY_COMPARE(f.search(), QString("> uptime "));

        // Ctrl+↵ runs it in the background and shows what it prints.
        QTest::keyClick(f.window, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(f.launcher.viewKind(), QString("script-output"));
        const Support::FakePlatform::Stream &stream = f.platform.streams.constLast();
        f.platform.send(f.platform.lastStream(), Demo::output(stream.call.program, stream.call.arguments));
        f.platform.end(f.platform.lastStream(), 0);
        QTRY_COMPARE(f.find("outputLines")->property("count").toInt(), 1);
        QCOMPARE(f.find("status")->property("text").toString(), QString("Finished"));
        QCOMPARE(f.find("viewChip")->isVisible(), true);

        // Back on the command, ↵ runs it in a terminal.
        QTest::keyClick(f.window, Qt::Key_Escape);
        QTRY_COMPARE(f.search(), QString("> uptime "));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastStarted().program, QString("omarchy-launch-terminal"));
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void aPickListsItsLinesAndAnswersWithWhatWasPicked() {
        Fixture f;
        f.surface->prepare();
        int answers = 0;
        bool picked = false;
        QStringList values;
        auto done = [&](bool yes, const QStringList &lines) {
            ++answers;
            picked = yes;
            values = lines;
        };
        Pick::Request request;
        request.prompt = "Branch";
        request.multi = true;
        request.lines = {"main", "feature/pills", "feature/filters", "fix/focus"};
        f.launcher.pick(request, 0, done);
        QVERIFY(f.launcher.shown());
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        QCOMPARE(f.launcher.viewKind(), QString("pick"));
        QCOMPARE(f.find("viewChip")->isVisible(), true);
        QCOMPARE(f.launcher.placeholder(), QString("Type to filter…"));
        QTRY_COMPARE(f.row(f.launcher.selected()), QString("pick:0"));
        QCOMPARE(f.launcher.rows()->rowCount(), 4);

        // Typing narrows the lines; Tab marks one and goes to the next.
        type(f.window, "feat");
        QTRY_COMPARE(f.launcher.rows()->rowCount(), 2);
        QTest::keyClick(f.window, Qt::Key_Tab);
        QTest::keyClick(f.window, Qt::Key_Tab);
        QTRY_COMPARE(f.launcher.primaryAction(), QString("Pick 2 Marked"));
        QCOMPARE(f.row(0, RowsModel::CheckedRole), QString("true"));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(answers, 1);
        QVERIFY(picked);
        QCOMPARE(values, (QStringList{"feature/pills", "feature/filters"}));
        QCOMPARE(f.launcher.viewKind(), QString("root"));
        QVERIFY(!f.backend->picking());

        // Esc on an empty field closes it, unpicked.
        request.multi = false;
        f.launcher.pick(request, 0, done);
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        QTest::keyClick(f.window, Qt::Key_Down);
        QTest::keyClick(f.window, Qt::Key_Tab);
        QCOMPARE(f.launcher.primaryAction(), QString("Pick"));
        QTest::keyClick(f.window, Qt::Key_Escape);
        QTRY_VERIFY(!f.launcher.shown());
        QCOMPARE(answers, 2);
        QVERIFY(!picked);
        QCOMPARE(f.launcher.viewKind(), QString("root"));

        // A pick that comes while one is open ends that one; one whose
        // asker went away closes, and nobody is told.
        f.launcher.pick(request, 0, done);
        request.lines = {"other"};
        const int second = f.launcher.pick(request, 0, done);
        QCOMPARE(answers, 3);
        QVERIFY(!picked);
        QCOMPARE(f.launcher.rows()->rowCount(), 1);
        f.launcher.cancelPick(second - 1);
        QVERIFY(f.launcher.shown());
        f.launcher.cancelPick(second);
        QVERIFY(!f.launcher.shown());
        QCOMPARE(answers, 3);

        // ↵ picks the one selected, and the toggle key ends a pick too.
        f.launcher.pick(request, 0, done);
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        QTest::keyClick(f.window, Qt::Key_Return);
        QTRY_COMPARE(answers, 4);
        QCOMPARE(values, QStringList{"other"});
        f.launcher.pick(request, 0, done);
        f.launcher.toggle();
        QCOMPARE(answers, 5);
        QVERIFY(!picked);
        QVERIFY2(f.warnings.isEmpty(), qPrintable(f.warnings.join('\n')));
    }

    void runDoesWhatItCanWithoutTheWindow() {
        Fixture f;
        f.surface->prepare();
        // No Hyprland here: a window command fails, in the OSD, hidden.
        QCOMPARE(f.launcher.run("builtin:window-management.leftHalf"), QString());
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastOsd(), QString("Hyprland can't be reached"));
        QCOMPARE(f.launcher.run("builtin:nothing-like-it"), QString("There is no command builtin:nothing-like-it"));
        QVERIFY(!f.launcher.shown());
        // An app starts, hidden.
        QCOMPARE(f.launcher.run("app:omacalc"), QString());
        QVERIFY(!f.launcher.shown());
        QCOMPARE(f.platform.lastStarted().arguments, (QStringList{"--", "gtk-launch", "--", "omacalc.desktop"}));
        // A view opens the launcher on it.
        QCOMPARE(f.launcher.run("builtin:calculator-history"), QString());
        QVERIFY(f.launcher.shown());
        QCOMPARE(f.launcher.viewKind(), QString("calculator-history"));
    }

    void theSurfaceGoesToTheFocusedMonitor() {
        const QList<QScreen *> screens = QGuiApplication::screens();
        QCOMPARE(screens.size(), 2);
        QTemporaryDir hypr;
        FakeHyprland fake(hypr.path());
        fake.answers["monitors"] = "[{\"name\":\"DP-1\",\"width\":800,\"height\":600,\"scale\":1,\"focused\":true},"
                                   "{\"name\":\"HDMI-A-1\",\"width\":640,\"height\":480,\"scale\":1,\"focused\":false}]";
        Hyprland hyprland(hypr.path());
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("DP-1"));
        Fixture f(Surface::Mode::KeepMapped, false, "en", &hyprland);
        QCOMPARE(f.surface->focusedScreen(), screens[0]);
        f.surface->prepare();
        QCOMPARE(f.role->screens, QList<QScreen *>{screens[0]});

        // Shown where it already is: no new mapping.
        f.launcher.show();
        QVERIFY(!f.surface->timings().last().remapped);

        // While shown it stays put; once hidden, it follows the focus.
        fake.emitEvent("focusedmon", "HDMI-A-1,2");
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("HDMI-A-1"));
        QTest::qWait(Surface::followDelayMs * 2);
        QCOMPARE(f.role->screens.size(), 1);
        f.launcher.hide();
        QTRY_COMPARE(f.role->screens.size(), 2);
        QCOMPARE(f.role->screens.last(), screens[1]);
        QCOMPARE(f.window->screen(), screens[1]);
        QVERIFY(f.window->isVisible());
        f.launcher.show();
        QVERIFY(!f.surface->timings().last().remapped);

        // A monitor Qt doesn't know isn't one to move to.
        fake.emitEvent("focusedmon", "HDMI-A-9,3");
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("HDMI-A-9"));
        QCOMPARE(f.surface->focusedScreen(), nullptr);
    }
};

// Two named monitors, as Hyprland would have them, rather than the offscreen
// platform's one nameless screen.
int main(int argc, char *argv[]) {
    QTemporaryDir dir;
    const QString config = dir.filePath("screens.json");
    Support::write(config, "{\"screens\":["
                           "{\"name\":\"DP-1\",\"x\":0,\"y\":0,\"width\":800,\"height\":600},"
                           "{\"name\":\"HDMI-A-1\",\"x\":800,\"y\":0,\"width\":640,\"height\":480}]}");
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen:configfile=") + QFile::encodeName(config));
    QGuiApplication app(argc, argv);
    WindowTests tests;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&tests, argc, argv);
}
#include "window_tests.moc"
