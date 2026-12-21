#include <QDir>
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
    void entersOnShowAndResetsOnHide() {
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

QTEST_GUILESS_MAIN(SubmapTests)
#include "submap_tests.moc"
