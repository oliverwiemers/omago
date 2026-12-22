#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "platform.h"

// The system platform's own ways out: the Omarchy shell's socket, and
// programs whose output streams. Only sh and sleep run, never anything on
// the desktop.
class PlatformTests : public QObject {
    Q_OBJECT

private slots:
    void theShellsSocketIsFoundAsOmarchyShellFindsIt() {
        // omarchy-shell names it from md5("$OMARCHY_PATH/shell\n$WAYLAND_DISPLAY").
        QCOMPARE(SystemPlatform::shellSocket({{"OMARCHY_PATH", "/usr/share/omarchy"},
                                              {"WAYLAND_DISPLAY", "wayland-1"},
                                              {"XDG_RUNTIME_DIR", "/run/user/1000"}}),
                 QString("/run/user/1000/omarchy-shell-db8682d4cd3e5536.sock"));
        QCOMPARE(SystemPlatform::shellSocket({{"WAYLAND_DISPLAY", "wayland-1"}, {"XDG_RUNTIME_DIR", "/run/user/1000"}}),
                 QString());
    }

    void aShellCallGoesOverTheSocketAndNotIntoArguments() {
        QTemporaryDir runtime;
        qputenv("OMARCHY_PATH", "/made/up/omarchy");
        qputenv("WAYLAND_DISPLAY", "wayland-9");
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        const QString path = SystemPlatform::shellSocket(
            {{"OMARCHY_PATH", "/made/up/omarchy"}, {"WAYLAND_DISPLAY", "wayland-9"}, {"XDG_RUNTIME_DIR", runtime.path()}});

        SystemPlatform platform;
        // No shell, nothing sent.
        QVERIFY(!platform.shell({"osd", "show", "{}"}));

        QLocalServer server;
        QVERIFY(server.listen(path));
        QByteArray received;
        connect(&server, &QLocalServer::newConnection, &server, [&] {
            QLocalSocket *client = server.nextPendingConnection();
            connect(client, &QLocalSocket::readyRead, client, [&received, client] {
                received += client->readAll();
                if (received.endsWith('\x1e'))
                    client->write("OK\x1f\x1e");
            });
        });
        QVERIFY(platform.shell({"osd", "show", "{\"message\":\"secret ä\"}"}));
        QTRY_COMPARE(received, QByteArray("osd\x1fshow\x1f{\"message\":\"secret \xc3\xa4\"}\x1e"));
        // A separator in a field would split it: refused.
        QVERIFY(!platform.shell({"osd", "show", QString("a") + QChar(0x1e)}));
    }

    void aStreamGivesItsOutputAsItComesAndItsExitCode() {
        SystemPlatform platform;
        QByteArray output;
        int code = -2;
        platform.stream("sh", {"-c", "cat; printf err >&2; exit 3"}, "in\n",
                        [&](const QByteArray &data) { output += data; }, [&](int exit) { code = exit; });
        QTRY_COMPARE(code, 3);
        QCOMPARE(output, QByteArray("in\nerr"));
    }

    void aStoppedStreamEndsAndSaysSo() {
        SystemPlatform platform;
        int code = -2;
        const int job = platform.stream("sleep", {"30"}, QByteArray(), [](const QByteArray &) {}, [&](int exit) { code = exit; });
        platform.stop(job);
        QTRY_COMPARE(code, 128 + 15);

        // One that never starts ends at once with -1.
        int missing = -2;
        platform.stream("omago-no-such-program", {}, QByteArray(), [](const QByteArray &) {}, [&](int exit) { missing = exit; });
        QTRY_COMPARE(missing, -1);
    }
};

QTEST_GUILESS_MAIN(PlatformTests)
#include "platform_tests.moc"
