#include <QGuiApplication>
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

#include "demo.h"
#include "fakehyprland.h"
#include "hyprland.h"
#include "icons.h"
#include "launcher.h"
#include "support.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"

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
        if (exclusive)
            m_window->requestActivate();
    }
    void setScreen(QScreen *screen) override {
        screens << screen;
        // A layer surface anchored on all sides covers its output; offscreen,
        // a window's screen is wherever its geometry lies.
        m_window->setScreen(screen);
        m_window->setGeometry(screen->geometry());
    }
    bool fillsScreen() const override { return m_fills; }

    QList<bool> keyboard;
    QList<QScreen *> screens;

private:
    QWindow *m_window;
    bool m_fills;
};

// The real Main.qml with a temp language, theme and the demo's rows, so it
// never depends on the desktop it runs on.
struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<Translator> translator;
    std::unique_ptr<Theme> theme;
    Icons icons;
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
        launcher.setRows(Demo::rows());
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
};

// QTest types whole strings into widgets only; a window gets one key at a time.
void type(QWindow *window, const QString &text) {
    for (const QChar c : text)
        QTest::keyClick(window, c.toLatin1());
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
        f.launcher.show();
        QVERIFY(!f.surface->contentVisible());
        QCOMPARE(f.search(), QString());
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

    void theKeysMoveTheSelectionAndRun() {
        Fixture f;
        f.surface->prepare();
        f.launcher.show();
        QVERIFY(QTest::qWaitForWindowActive(f.window));
        // The heading is passed over.
        QCOMPARE(f.launcher.selected(), 1);
        auto *action = f.find("primaryAction");
        QVERIFY(action);
        QCOMPARE(action->property("text").toString(), QString("Open Application"));
        QTest::keyClick(f.window, Qt::Key_Down);
        QTest::keyClick(f.window, Qt::Key_Down);
        QCOMPARE(f.launcher.selected(), 3);
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(f.launcher.selected(), 2);
        QTest::keyClick(f.window, Qt::Key_Up);
        QTest::keyClick(f.window, Qt::Key_Up);
        QCOMPARE(f.launcher.selected(), 1);
        QTest::keyClick(f.window, Qt::Key_PageDown);
        QCOMPARE(f.launcher.selected(), 9);

        QSignalSpy activated(&f.launcher, &Launcher::activated);
        QTest::keyClick(f.window, Qt::Key_Return);
        QCOMPARE(activated.count(), 1);
        QCOMPARE(activated.first().value(0).toString(), QString("app:signed"));
        QCOMPARE(activated.first().value(1).toString(), QString("open-application"));
        QVERIFY(!f.launcher.shown());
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
        f.surface->prepare();
        f.launcher.show();
        RowsModel *rows = f.launcher.rows();
        QCOMPARE(rows->data(rows->index(0), RowsModel::TitleRole).toString(), QString("Programmer"));
        QCOMPARE(rows->data(rows->index(1), RowsModel::TypeRole).toString(), QString("Program"));
        QCOMPARE(f.find("primaryAction")->property("text").toString(), QString("Åbn program"));
        QSignalSpy changed(rows, &QAbstractItemModel::dataChanged);
        QVERIFY(Support::write(f.dir.path() + "/language", "de\n"));
        QTRY_COMPARE(rows->data(rows->index(0), RowsModel::TitleRole).toString(), QString("Anwendungen"));
        QVERIFY(changed.count() >= 1);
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
