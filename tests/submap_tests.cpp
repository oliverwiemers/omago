#include <QDir>
#include <QKeyEvent>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include "fakehyprland.h"
#include "hyprland.h"
#include "submap.h"

namespace {

const char *withSubmap = "[{\"modmask\":64,\"submap\":\"\",\"key\":\"SPACE\",\"dispatcher\":\"exec\",\"arg\":\"omago toggle\"},"
                         "{\"modmask\":64,\"submap\":\"omago\",\"key\":\"F24\",\"dispatcher\":\"\",\"arg\":\"\"}]";
const char *withoutSubmap = "[{\"modmask\":64,\"submap\":\"\",\"key\":\"SPACE\",\"dispatcher\":\"exec\",\"arg\":\"omago toggle\"}]";

struct Desk {
    QTemporaryDir dir;
    std::unique_ptr<FakeHyprland> fake;
    std::unique_ptr<Hyprland> hyprland;

    explicit Desk(const char *binds) {
        fake = std::make_unique<FakeHyprland>(dir.path());
        fake->answers["binds"] = binds;
        hyprland = std::make_unique<Hyprland>(dir.path());
    }

    QStringList dispatches() const {
        QStringList out;
        for (const QString &request : fake->received)
            if (request.startsWith("/dispatch "))
                out << request.mid(QStringLiteral("/dispatch ").size());
        return out;
    }
};

} // namespace

class SubmapTests : public QObject {
    Q_OBJECT

private slots:
    void entersOnceAndResetsOnce() {
        Desk desk(withSubmap);
        Submap submap(desk.hyprland.get());
        QTRY_VERIFY(submap.available());
        submap.enter();
        submap.enter();
        QTRY_COMPARE(desk.dispatches(), QStringList{"hl.dsp.submap(\"omago\")"});
        submap.leave();
        submap.leave();
        QTRY_COMPARE(desk.dispatches(), (QStringList{"hl.dsp.submap(\"omago\")", "hl.dsp.submap(\"reset\")"}));
    }

    void onlyWhileShownAndSuperIsHeld() {
        // Anything else the submap would take from Hyprland: the Print key,
        // the volume keys.
        Desk desk(withSubmap);
        Submap submap(desk.hyprland.get());
        QObject window;
        submap.watch(&window);
        QTRY_VERIFY(submap.available());
        auto key = [&window](QEvent::Type type, int code) {
            QKeyEvent event(type, code, Qt::NoModifier);
            QCoreApplication::sendEvent(&window, &event);
        };
        key(QEvent::KeyPress, Qt::Key_Super_L);
        QVERIFY(!submap.entered());
        key(QEvent::KeyRelease, Qt::Key_Super_L);
        submap.setShown(true);
        QVERIFY(!submap.entered());
        key(QEvent::KeyPress, Qt::Key_Print);
        key(QEvent::KeyRelease, Qt::Key_Print);
        QVERIFY(!submap.entered());
        key(QEvent::KeyPress, Qt::Key_Super_L);
        QVERIFY(submap.entered());
        key(QEvent::KeyPress, Qt::Key_J);
        key(QEvent::KeyRelease, Qt::Key_J);
        QVERIFY(submap.entered());
        key(QEvent::KeyRelease, Qt::Key_Super_L);
        QVERIFY(!submap.entered());
        QTRY_COMPARE(desk.dispatches(), (QStringList{"hl.dsp.submap(\"omago\")", "hl.dsp.submap(\"reset\")"}));

        // Super may come up where Omago doesn't see it.
        key(QEvent::KeyPress, Qt::Key_Super_R);
        QVERIFY(submap.entered());
        QFocusEvent out(QEvent::FocusOut);
        QCoreApplication::sendEvent(&window, &out);
        QVERIFY(!submap.entered());
        key(QEvent::KeyPress, Qt::Key_Meta);
        QVERIFY(submap.entered());
        submap.setShown(false);
        QVERIFY(!submap.entered());
        QTRY_COMPARE(desk.dispatches().size(), 6);
    }

    void neverEntersASubmapTheConfigLacks() {
        // Entering it would leave every other binding dead.
        Desk desk(withoutSubmap);
        Submap submap(desk.hyprland.get());
        QTRY_VERIFY(desk.fake->received.contains("j/binds"));
        QTest::qWait(50);
        QVERIFY(!submap.available());
        submap.enter();
        QTest::qWait(50);
        QVERIFY(desk.dispatches().isEmpty());
    }

    void aReloadIsFollowed() {
        Desk desk(withoutSubmap);
        Submap submap(desk.hyprland.get());
        QSignalSpy changed(&submap, &Submap::availableChanged);
        QTRY_VERIFY(desk.hyprland->connected());
        desk.fake->answers["binds"] = withSubmap;
        desk.fake->emitEvent("configreloaded", "");
        QTRY_VERIFY(submap.available());
        submap.enter();
        QTRY_COMPARE(desk.dispatches().size(), 1);
        // Taken out of the config while in it: out at once.
        desk.fake->answers["binds"] = withoutSubmap;
        desk.fake->emitEvent("configreloaded", "");
        QTRY_VERIFY(!submap.available());
        QVERIFY(!submap.entered());
        QTRY_COMPARE(desk.dispatches().last(), QString("hl.dsp.submap(\"reset\")"));
        QCOMPARE(changed.size(), 2);
    }

    void anOlderHyprlandGetsTheClassicForm() {
        Desk desk(withSubmap);
        desk.fake->refused << "hl.dsp";
        Submap submap(desk.hyprland.get());
        QTRY_VERIFY(submap.available());
        submap.enter();
        QTRY_COMPARE(desk.dispatches().size(), 2);
        QCOMPARE(desk.dispatches().last(), QString("submap omago"));
    }

    void quittingWhileShownLeavesTheSubmap() {
        Desk desk(withSubmap);
        {
            Submap submap(desk.hyprland.get());
            QTRY_VERIFY(submap.available());
            submap.enter();
            QTRY_COMPARE(desk.dispatches().size(), 1);
        }
        // Sent without waiting for the event loop; the fake reads it once it runs.
        QTRY_VERIFY(desk.dispatches().contains("hl.dsp.submap(\"reset\")"));
    }

    void withoutHyprlandNothingHappens() {
        Hyprland none{QString()};
        Submap submap(&none);
        submap.enter();
        QVERIFY(!submap.entered());
        Submap nothing(nullptr);
        nothing.enter();
        nothing.leave();
    }
};

QTEST_MAIN(SubmapTests)
#include "submap_tests.moc"
