#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "demo.h"
#include "fakehyprland.h"
#include "hyprland.h"

// Hyprland's two sockets, played by a made-up Hyprland in a temp folder.
class HyprlandTests : public QObject {
    Q_OBJECT

    static QByteArray monitors(const QString &focused) {
        return QStringLiteral("[{\"name\":\"DP-1\",\"width\":2560,\"height\":1440,\"scale\":1.25,\"transform\":0,\"focused\":%1},"
                              "{\"name\":\"eDP-1\",\"width\":1600,\"height\":2560,\"scale\":2,\"transform\":1,\"focused\":%2}]")
            .arg(focused == "DP-1" ? "true" : "false", focused == "eDP-1" ? "true" : "false")
            .toUtf8();
    }

private slots:
    void requestsGetTheirAnswers() {
        QTemporaryDir dir;
        FakeHyprland fake(dir.path());
        QVERIFY(fake.listening());
        fake.answers["version"] = "Hyprland 0.57.2";
        Hyprland hyprland(dir.path());

        bool done = false;
        QByteArray reply;
        hyprland.request("/version", [&](bool ok, const QByteArray &answer) {
            QVERIFY(ok);
            reply = answer;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(reply, QByteArray("Hyprland 0.57.2"));
        QVERIFY(fake.received.contains("/version"));
    }

    void withoutHyprlandEveryRequestFails() {
        Hyprland hyprland{QString()};
        QVERIFY(!hyprland.available());
        bool answered = false;
        hyprland.request("j/monitors", [&](bool ok, const QByteArray &) {
            QVERIFY(!ok);
            answered = true;
        });
        // On the event loop, never inside the call.
        QVERIFY(!answered);
        QTRY_VERIFY(answered);
    }

    void aSilentSocketTimesOut() {
        QTemporaryDir dir;
        QLocalServer silent;
        QVERIFY(silent.listen(dir.path() + "/.socket.sock"));
        Hyprland hyprland(dir.path());
        bool answered = false, failed = false;
        hyprland.request("j/clients", [&](bool ok, const QByteArray &) {
            answered = true;
            failed = !ok;
        });
        QTRY_VERIFY_WITH_TIMEOUT(answered, Hyprland::requestTimeoutMs + 1000);
        QVERIFY(failed);
    }

    void dispatchTriesTheLuaFormFirstThenTheClassicOne() {
        QTemporaryDir dir;
        FakeHyprland fake(dir.path());
        Hyprland hyprland(dir.path());

        bool result = false, done = false;
        hyprland.dispatch("hl.dsp.focus({ window = \"address:0xdeadbeef00\" })", "focuswindow address:0xdeadbeef00",
                          [&](bool ok) {
                              result = ok;
                              done = true;
                          });
        QTRY_VERIFY(done);
        QVERIFY(result);
        // The slash keeps "dispatch" from being read as flags.
        QCOMPARE(fake.received.filter("dispatch"),
                 QStringList{"/dispatch hl.dsp.focus({ window = \"address:0xdeadbeef00\" })"});

        // An older Hyprland doesn't know the Lua form.
        fake.received.clear();
        fake.refused << "hl.dsp.";
        done = false;
        hyprland.dispatch("hl.dsp.focus({ window = \"address:0xdeadbeef00\" })", "focuswindow address:0xdeadbeef00",
                          [&](bool ok) {
                              result = ok;
                              done = true;
                          });
        QTRY_VERIFY(done);
        QVERIFY(result);
        QCOMPARE(fake.received.filter("dispatch").size(), 2);
        QCOMPARE(fake.received.filter("dispatch").last(), QString("/dispatch focuswindow address:0xdeadbeef00"));
    }

    void eventsKeepTheFocusedMonitorAndActiveWindowCurrent() {
        QTemporaryDir dir;
        FakeHyprland fake(dir.path());
        fake.answers["monitors"] = monitors("DP-1");
        fake.answers["activewindow"] = "{\"address\":\"0xdeadbeef01\"}";
        Hyprland hyprland(dir.path());
        QSignalSpy focused(&hyprland, &Hyprland::focusedMonitorChanged);

        // Asked once the event socket is up.
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("DP-1"));
        QTRY_COMPARE(hyprland.activeWindow(), QString("0xdeadbeef01"));
        QVERIFY(hyprland.connected());
        const Hyprland::Monitor dp = hyprland.monitor("DP-1");
        QCOMPARE(dp.scale, 1.25);
        QCOMPARE(dp.size, QSizeF(2048, 1152));
        // Turned a quarter, a portrait panel is wider than tall.
        QCOMPARE(hyprland.monitor("eDP-1").size, QSizeF(1280, 800));

        // Events arrive in pieces; only whole lines count.
        QTRY_VERIFY(fake.listeners() == 1);
        fake.emitEvent("workspace", "2");
        fake.emitEvent("focusedmon", "eDP-1,3");
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("eDP-1"));
        QVERIFY(hyprland.monitor("eDP-1").focused);
        QVERIFY(!hyprland.monitor("DP-1").focused);
        fake.emitEvent("activewindowv2", "deadbeef02");
        QTRY_COMPARE(hyprland.activeWindow(), QString("0xdeadbeef02"));
        fake.emitEvent("activewindowv2", "");
        QTRY_COMPARE(hyprland.activeWindow(), QString());
        QCOMPARE(focused.count(), 2);
    }

    void aReloadAsksForTheMonitorsAgain() {
        QTemporaryDir dir;
        FakeHyprland fake(dir.path());
        fake.answers["monitors"] = monitors("DP-1");
        Hyprland hyprland(dir.path());
        QTRY_COMPARE(hyprland.monitor("DP-1").scale, 1.25);
        QSignalSpy reloaded(&hyprland, &Hyprland::configReloaded);
        // A scale change has no event of its own; a reload comes with it.
        fake.answers["monitors"] = QByteArray(monitors("DP-1")).replace("1.25", "1.5");
        fake.emitEvent("configreloaded", "");
        QTRY_COMPARE(hyprland.monitor("DP-1").scale, 1.5);
        QCOMPARE(reloaded.count(), 1);
    }

    void aDroppedEventSocketIsReconnected() {
        QTemporaryDir dir;
        auto fake = std::make_unique<FakeHyprland>(dir.path());
        fake->answers["monitors"] = monitors("DP-1");
        Hyprland hyprland(dir.path());
        QTRY_VERIFY(hyprland.connected());
        fake.reset();
        QTRY_VERIFY(!hyprland.connected());
        // Hyprland restarted, on another monitor.
        fake = std::make_unique<FakeHyprland>(dir.path());
        fake->answers["monitors"] = monitors("eDP-1");
        QTRY_VERIFY_WITH_TIMEOUT(hyprland.connected(), 5000);
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("eDP-1"));
    }

    void theDemosHyprlandIsMadeUp() {
        QTemporaryDir dir;
        const auto fake = Demo::hyprland(dir.path());
        Hyprland hyprland(dir.path());
        QTRY_COMPARE(hyprland.focusedMonitor(), QString("DP-1"));
        QCOMPARE(hyprland.monitors().size(), 2);
        bool done = false;
        hyprland.request("j/clients", [&](bool ok, const QByteArray &reply) {
            QVERIFY(ok);
            // Every address is made up, so nothing could reach a real window.
            QVERIFY(reply.contains("0xdeadbeef01"));
            QVERIFY(!reply.contains("\"address\":\"0x5"));
            done = true;
        });
        QTRY_VERIFY(done);
    }

    void theDefaultDirectoryNeedsHyprland() {
        const QByteArray signature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
        const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        QCOMPARE(Hyprland::defaultDirectory(), QString());
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "abc_123");
        qputenv("XDG_RUNTIME_DIR", "/run/user/1000");
        QCOMPARE(Hyprland::defaultDirectory(), QString("/run/user/1000/hypr/abc_123"));
        if (signature.isNull())
            qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        else
            qputenv("HYPRLAND_INSTANCE_SIGNATURE", signature);
        if (runtime.isNull())
            qunsetenv("XDG_RUNTIME_DIR");
        else
            qputenv("XDG_RUNTIME_DIR", runtime);
    }
};

QTEST_GUILESS_MAIN(HyprlandTests)
#include "hyprland_tests.moc"
