#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <csignal>
#include <sys/types.h>

#include "support.h"

// `omago` as a key binding runs it: the built client and daemon, each in a
// made-up home with its own runtime directory, offscreen, and a stand-in for
// uwsm-app that writes down what it was asked and then does it.
class ClientTests : public QObject {
    Q_OBJECT

    struct Result {
        int exitCode = -1;
        QString output;
        QString errors;
    };

    QTemporaryDir m_home;
    QProcessEnvironment m_environment;

    QString runtime() const { return m_home.path() + "/run"; }
    QString uwsmLog() const { return m_home.path() + "/uwsm.log"; }
    QString osdLog() const { return m_home.path() + "/osd.log"; }
    QString notifyLog() const { return m_home.path() + "/notify.log"; }

    Result omago(const QStringList &arguments, int timeoutMs = 15000) {
        QProcess process;
        process.setProcessEnvironment(m_environment);
        process.start(OMAGO_BINARY, arguments);
        Result result;
        if (!process.waitForFinished(timeoutMs)) {
            process.kill();
            process.waitForFinished();
            return result;
        }
        result.exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
        result.output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
        result.errors = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return result;
    }

    QJsonObject state() { return QJsonDocument::fromJson(omago({"call", "window.state"}).output.toUtf8()).object(); }

    // The daemons the stand-in uwsm-app started, by process id.
    QList<qint64> started() const {
        QList<qint64> pids;
        for (const QByteArray &line : Support::read(uwsmLog()).split('\n'))
            if (!line.isEmpty())
                pids << line.split(' ').constFirst().toLongLong();
        return pids;
    }

    // A detached daemon belongs to PID 1 once its parent is gone, and in a
    // container PID 1 may never reap it: a zombie has quit all the same.
    static bool alive(qint64 pid) {
        QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
        if (!stat.open(QIODevice::ReadOnly))
            return false;
        const QByteArray line = stat.readAll();
        const qsizetype name = line.lastIndexOf(')');
        return name > 0 && line.size() > name + 2 && line.at(name + 2) != 'Z';
    }

private slots:
    void initTestCase() {
        QVERIFY(m_home.isValid());
        QVERIFY(QDir().mkpath(runtime()));
        QFile::setPermissions(runtime(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        // uwsm-app's stand-in: it notes its process id and arguments, then
        // becomes what it was asked to run, as the real one does in a scope.
        QVERIFY(Support::write(m_home.path() + "/bin/uwsm-app",
                               "#!/bin/bash\necho \"$$ $*\" >> '" + uwsmLog().toUtf8() + "'\nshift\nexec \"$@\"\n"));
        QVERIFY(Support::makeExecutable(m_home.path() + "/bin/uwsm-app"));
        // The OSD's: it notes what it was asked to show, and shows nothing.
        QVERIFY(Support::write(m_home.path() + "/bin/omarchy-shell", "#!/bin/bash\necho \"$*\" >> '" + osdLog().toUtf8() + "'\n"));
        QVERIFY(Support::makeExecutable(m_home.path() + "/bin/omarchy-shell"));
        // The clipboard watcher's: never the real clipboard, which the
        // made-up home has no Wayland display for anyway.
        QVERIFY(Support::write(m_home.path() + "/bin/wl-paste", "#!/bin/bash\nexit 1\n"));
        QVERIFY(Support::makeExecutable(m_home.path() + "/bin/wl-paste"));
        // Omarchy's notifications and its words: noted, never shown.
        QVERIFY(Support::write(m_home.path() + "/bin/omarchy-notification-send",
                               "#!/bin/bash\necho \"$*\" >> '" + notifyLog().toUtf8() + "'\n"));
        QVERIFY(Support::makeExecutable(m_home.path() + "/bin/omarchy-notification-send"));
        QVERIFY(Support::write(m_home.path() + "/bin/omarchy-i18n", "#!/bin/bash\necho \"$*\"\n"));
        QVERIFY(Support::makeExecutable(m_home.path() + "/bin/omarchy-i18n"));

        m_environment = QProcessEnvironment::systemEnvironment();
        // No session bus either, so no daemon here sends the desktop a notification.
        for (const char *name : {"HYPRLAND_INSTANCE_SIGNATURE", "WAYLAND_DISPLAY", "DISPLAY", "OMARCHY_LOOK_SCREENSHOT",
                                 "DBUS_SESSION_BUS_ADDRESS",
                                 "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
            m_environment.remove(name);
        m_environment.insert("HOME", m_home.path());
        m_environment.insert("XDG_RUNTIME_DIR", runtime());
        m_environment.insert("QT_QPA_PLATFORM", "offscreen");
        m_environment.insert("PATH", m_home.path() + "/bin:" + m_environment.value("PATH"));
    }

    void cleanup() {
        omago({"quit"});
        for (qint64 pid : started()) {
            if (!QTest::qWaitFor([pid] { return !alive(pid); }, 5000))
                ::kill(pid_t(pid), SIGKILL);
        }
        QFile::remove(uwsmLog());
    }

    void sayItsVersionAndHelp() {
        const Result version = omago({"--version"});
        QCOMPARE(version.exitCode, 0);
        QCOMPARE(version.output, QString("omago " OMAGO_VERSION));
        const Result help = omago({"--help"});
        QCOMPARE(help.exitCode, 0);
        QVERIFY(help.output.contains("toggle"));
        QVERIFY(help.output.contains("--demo"));
    }

    void refuseWhatIsNotACommand() {
        const Result unknown = omago({"stage"});
        QCOMPARE(unknown.exitCode, 2);
        QVERIFY(unknown.errors.contains("there is no command 'stage'"));
        QCOMPARE(omago({"call"}).exitCode, 2);
        QCOMPARE(omago({"show", "extra"}).exitCode, 2);
        const Result view = omago({"toggle", "stage"});
        QCOMPARE(view.exitCode, 2);
        QVERIFY(view.errors.contains("there is no view 'stage'; there are clipboard, emoji, themes, windows"));
        QCOMPARE(omago({"toggle", "emoji", "extra"}).exitCode, 2);
        QCOMPARE(omago({"hide", "emoji"}).exitCode, 2);
        QCOMPARE(omago({"run"}).exitCode, 2);
        QCOMPARE(omago({"run", "a", "b"}).exitCode, 2);
        QCOMPARE(omago({"run", "a", "--arg"}).exitCode, 2);
        QCOMPARE(omago({"deeplink"}).exitCode, 2);
        QCOMPARE(omago({"deeplink", "https://example.com"}).exitCode, 2);
        QCOMPARE(omago({"deeplink", "omago://search", "extra"}).exitCode, 2);
        QCOMPARE(omago({"doctor", "--yes"}).exitCode, 2);
        QCOMPARE(omago({"setup"}).exitCode, 2);
        QCOMPARE(omago({"setup", "sway"}).exitCode, 2);
        QCOMPARE(omago({"setup", "hyprland", "--force"}).exitCode, 2);
        QVERIFY(started().isEmpty());
    }

    void doctorSaysWhatIsMissingAndStartsNothing() {
        const Result alone = omago({"doctor"});
        QCOMPARE(alone.exitCode, 1);
        QVERIFY2(alone.output.startsWith("Omago\n  \u2717 Omago is not running"), qPrintable(alone.output));
        QVERIFY(alone.output.contains("No key in Hyprland's config opens Omago"));
        QVERIFY(started().isEmpty());

        QCOMPARE(omago({"show"}).exitCode, 0);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        const Result running = omago({"doctor"});
        QVERIFY2(running.output.contains("\u2713 Omago " OMAGO_VERSION " is running"), qPrintable(running.output));
        // The made-up home has no Hyprland, which the daemon says too.
        QVERIFY(running.output.contains("This is not a Hyprland session"));
        QVERIFY(running.output.contains("No config.toml, so every setting is at its default"));
        const Result json = omago({"doctor", "--json"});
        const QJsonArray checks = QJsonDocument::fromJson(json.output.toUtf8()).array();
        QVERIFY(!checks.isEmpty());
        QCOMPARE(checks[0].toObject().value("state").toString(), QString("ok"));
        QCOMPARE(json.exitCode, 1);
    }

    void setupHyprlandWritesOnlyItsOwnFileOnceAsked() {
        const QString hypr = m_home.path() + "/.config/hypr";
        QVERIFY(Support::write(hypr + "/hyprland.lua", "require(\"hypr.bindings\")\n"));
        const Result printed = omago({"setup", "hyprland", "--print"});
        QCOMPARE(printed.exitCode, 0);
        QVERIFY(printed.output.contains("Omago would write ~/.config/hypr/omago.lua with:"));
        QVERIFY(printed.output.contains("o.launch_on_start(\"omago daemon\")"));
        QVERIFY(!QFileInfo::exists(hypr + "/omago.lua"));
        // Not on a terminal, it doesn't ask: it writes nothing.
        const Result unasked = omago({"setup", "hyprland"});
        QCOMPARE(unasked.exitCode, 1);
        QVERIFY(unasked.errors.contains("pass --yes"));
        QVERIFY(!QFileInfo::exists(hypr + "/omago.lua"));
        const Result written = omago({"setup", "hyprland", "--yes"});
        QCOMPARE(written.exitCode, 0);
        QVERIFY(Support::read(hypr + "/omago.lua").contains("omago toggle"));
        QCOMPARE(Support::read(hypr + "/hyprland.lua"), QByteArray("require(\"hypr.bindings\")\n"));
        QVERIFY(started().isEmpty());
        QVERIFY(QDir(hypr).removeRecursively());
    }

    void hideAndQuitStartNothing() {
        QCOMPARE(omago({"hide"}).exitCode, 0);
        QCOMPARE(omago({"quit"}).exitCode, 0);
        QVERIFY(started().isEmpty());
        QVERIFY(!QFileInfo::exists(runtime() + "/omago.sock"));
        const Result call = omago({"call", "ping"});
        QCOMPARE(call.exitCode, 1);
        QVERIFY(call.errors.contains("not running"));
    }

    void showStartsTheDaemonThroughUwsmAndItAnswers() {
        const Result show = omago({"show"});
        QCOMPARE(show.exitCode, 0);
        // Started once, as uwsm-app -- <daemon> daemon, then told to show.
        const QByteArray log = Support::read(uwsmLog());
        QCOMPARE(started().size(), 1);
        QVERIFY2(log.contains(QByteArray("-- ") + OMAGO_DAEMON_BINARY + " daemon"), log.constData());

        QVERIFY(state().value("shown").toBool());
        QVERIFY(state().value("contentVisible").toBool());
        QCOMPARE(state().value("mode").toString(), QString("keep-mapped"));
        QCOMPARE(omago({"call", "ping"}).output, QString("pong %1").arg(started().constFirst()));

        QCOMPARE(omago({"hide"}).exitCode, 0);
        QVERIFY(!state().value("shown").toBool());
        QVERIFY(!state().value("contentVisible").toBool());
        QCOMPARE(omago({"toggle"}).exitCode, 0);
        QVERIFY(state().value("shown").toBool());
        QCOMPARE(omago({"toggle"}).exitCode, 0);
        QVERIFY(!state().value("shown").toBool());

        // A view by name opens over the root, and its own toggle hides it.
        QCOMPARE(omago({"toggle", "emoji"}).exitCode, 0);
        QVERIFY(state().value("shown").toBool());
        QCOMPARE(state().value("view").toString(), QString("emoji"));
        QCOMPARE(omago({"toggle", "clipboard"}).exitCode, 0);
        QCOMPARE(state().value("view").toString(), QString("clipboard"));
        QCOMPARE(omago({"show", "clipboard"}).exitCode, 0);
        QVERIFY(state().value("shown").toBool());
        QCOMPARE(omago({"toggle", "clipboard"}).exitCode, 0);
        QVERIFY(!state().value("shown").toBool());
        // Within the pop-to-root timeout, the plain key comes back to it.
        QCOMPARE(omago({"toggle"}).exitCode, 0);
        QCOMPARE(state().value("view").toString(), QString("clipboard"));
        QCOMPARE(omago({"hide"}).exitCode, 0);

        const Result unknown = omago({"call", "nothing"});
        QCOMPARE(unknown.exitCode, 1);
        QVERIFY(unknown.errors.contains("there is no method 'nothing'"));

        // Quitting takes the socket with it.
        const qint64 pid = started().constFirst();
        QCOMPARE(omago({"quit"}).exitCode, 0);
        QTRY_VERIFY_WITH_TIMEOUT(!alive(pid), 5000);
        QVERIFY(!QFileInfo::exists(runtime() + "/omago.sock"));
    }

    void theClientsClockReachesTheTimings() {
        QCOMPARE(omago({"show"}).exitCode, 0);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        QCOMPARE(omago({"show"}).exitCode, 0);
        const QJsonArray timings = QJsonDocument::fromJson(omago({"call", "window.timings"}).output.toUtf8()).array();
        QCOMPARE(timings.size(), 2);
        const QJsonObject last = timings.last().toObject();
        QVERIFY(last.value("client").toString().toLongLong() > 0);
        const double reached = last.value("clientToRequestMs").toDouble();
        QVERIFY2(reached >= 0 && reached < 1000, qPrintable(QString::number(reached)));
        // Kept mapped: only the first show of all maps the surface.
        QVERIFY(!last.value("remapped").toBool());
    }

    void twoPressesAtOnceLeaveOneDaemon() {
        QProcess first, second;
        for (QProcess *press : {&first, &second}) {
            press->setProcessEnvironment(m_environment);
            press->start(OMAGO_BINARY, {"show"});
        }
        QVERIFY(first.waitForFinished(15000));
        QVERIFY(second.waitForFinished(15000));
        QCOMPARE(first.exitCode(), 0);
        QCOMPARE(second.exitCode(), 0);
        QVERIFY(!started().isEmpty());
        // Each press may have started one; only the one with the lock stays.
        auto running = [this] {
            const QList<qint64> pids = started();
            return int(std::count_if(pids.begin(), pids.end(), alive));
        };
        QTRY_COMPARE_WITH_TIMEOUT(running(), 1, 5000);
        QVERIFY(state().value("shown").toBool());
    }

    void daemonBecomesTheDaemon() {
        // As autostart runs it: the process itself stays, as the daemon.
        QProcess daemon;
        daemon.setProcessEnvironment(m_environment);
        daemon.start(OMAGO_BINARY, {"daemon"});
        QVERIFY(daemon.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(omago({"call", "ping"}).output, QString("pong %1").arg(daemon.processId()), 10000);
        QVERIFY(started().isEmpty());
        // Started, it waits hidden for the key.
        QVERIFY(!state().value("shown").toBool());

        // A second one finds it and leaves.
        const Result again = omago({"daemon"});
        QCOMPARE(again.exitCode, 0);
        QCOMPARE(daemon.state(), QProcess::Running);
        QProcess direct;
        direct.setProcessEnvironment(m_environment);
        direct.start(OMAGO_DAEMON_BINARY, {"daemon"});
        QVERIFY(direct.waitForFinished(5000));
        QCOMPARE(direct.exitCode(), 0);

        QCOMPARE(omago({"quit"}).exitCode, 0);
        QVERIFY(daemon.waitForFinished(5000));
        QCOMPARE(daemon.exitCode(), 0);
    }

    void aWindowCommandRunsHiddenAndSaysWhatWentWrong() {
        QCOMPARE(omago({"show"}).exitCode, 0);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        // No Hyprland here: the reason comes back, and goes to the OSD.
        const Result result = omago({"run", "builtin:window-management.leftHalf"});
        QCOMPARE(result.exitCode, 1);
        QCOMPARE(result.errors, QString("omago: Hyprland can't be reached"));
        QVERIFY(!state().value("shown").toBool());
        QTRY_VERIFY(Support::read(osdLog()).contains("Hyprland can't be reached"));
        const Result unknown = omago({"run", "builtin:sideways"});
        QCOMPARE(unknown.exitCode, 1);
        QVERIFY(unknown.errors.contains("There is no command builtin:sideways"));
        QVERIFY(!state().value("shown").toBool());
        // A link reaches it the same way, and says what is wrong with it.
        const Result link = omago({"deeplink", "omago://elsewhere"});
        QCOMPARE(link.exitCode, 1);
        QVERIFY(link.errors.contains("omago://search and omago://run"));
        QCOMPARE(omago({"deeplink", "omago://search?query=hello"}).exitCode, 0);
        QVERIFY(state().value("shown").toBool());
        QCOMPARE(omago({"hide"}).exitCode, 0);
    }

    void runFillsAScriptsArgumentsInOrder() {
        const QString scripts = m_home.path() + "/.config/omago/scripts";
        QVERIFY(Support::write(scripts + "/note.sh",
                               "#!/bin/bash\n# @raycast.schemaVersion 1\n# @raycast.title Note\n# @raycast.mode silent\n"
                               "# @raycast.argument1 {\"type\":\"text\",\"placeholder\":\"First\"}\n"
                               "# @raycast.argument2 {\"type\":\"text\",\"placeholder\":\"Second\",\"optional\":true}\n"
                               "printf '%s|%s' \"$1\" \"$2\" > \"$HOME/note.txt\"\necho noted\n"));
        QVERIFY(Support::makeExecutable(scripts + "/note.sh"));
        const QString id = "script:" + scripts + "/note.sh";
        const Result result = omago({"run", id, "--arg", "one", "--arg", "two words"});
        QCOMPARE(result.exitCode, 0);
        QTRY_COMPARE(Support::read(m_home.path() + "/note.txt"), QByteArray("one|two words"));
        // No shell socket here: the OSD says it in Omago's words, never
        // with what the script printed in omarchy-shell's arguments.
        QTRY_VERIFY(Support::read(osdLog()).contains("The script finished"));
        QVERIFY(!Support::read(osdLog()).contains("noted"));
        QVERIFY(!state().value("shown").toBool());

        // A missing one says which; one too many, how many there are.
        const Result missing = omago({"run", id});
        QCOMPARE(missing.exitCode, 1);
        QVERIFY(missing.errors.contains("Fill in “First” first"));
        const Result many = omago({"run", id, "--arg", "a", "--arg", "b", "--arg", "c"});
        QCOMPARE(many.exitCode, 1);
        QVERIFY(many.errors.contains("Note takes 2 arguments"));
    }

    void theDemoRunsApartFromTheRealOne() {
        QCOMPARE(omago({"show"}).exitCode, 0);
        QProcess demo;
        demo.setProcessEnvironment(m_environment);
        demo.start(OMAGO_BINARY, {"--demo", "daemon"});
        QVERIFY(demo.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(omago({"--demo", "call", "ping"}).output == QString("pong %1").arg(demo.processId()), 10000);
        // Each answers for itself.
        QCOMPARE(omago({"--demo", "show"}).exitCode, 0);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        QVERIFY(QJsonDocument::fromJson(omago({"--demo", "call", "window.state"}).output.toUtf8()).object().value("shown").toBool());
        QVERIFY(!state().value("shown").toBool());
        QCOMPARE(omago({"--demo", "quit"}).exitCode, 0);
        QVERIFY(demo.waitForFinished(5000));
    }

    void pickPrintsNothingAndFailsWhenClosedWithoutAPick() {
        // An option it doesn't take, or nothing to pick from: nothing starts.
        const Result wrong = omago({"pick", "--sideways"});
        QCOMPARE(wrong.exitCode, 2);
        QVERIFY(wrong.errors.contains("not '--sideways'"));
        QProcess empty;
        empty.setProcessEnvironment(m_environment);
        empty.start(OMAGO_BINARY, {"pick"});
        empty.closeWriteChannel();
        QVERIFY(empty.waitForFinished(5000));
        QCOMPARE(empty.exitCode(), 1);
        QVERIFY(started().isEmpty());

        // The lines go on standard input and over the socket.
        QCOMPARE(omago({"show"}).exitCode, 0);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        QProcess pick;
        pick.setProcessEnvironment(m_environment);
        pick.start(OMAGO_BINARY, {"pick", "--prompt", "Branch", "--multi"});
        pick.write("main\nfix/focus\n\nrelease/0.2\n");
        pick.closeWriteChannel();
        QTRY_COMPARE_WITH_TIMEOUT(state().value("view").toString(), QString("pick"), 5000);
        QVERIFY(state().value("shown").toBool());
        QCOMPARE(state().value("rows").toInt(), 3);
        QCOMPARE(pick.state(), QProcess::Running);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        QVERIFY(pick.waitForFinished(5000));
        QCOMPARE(pick.exitCode(), 1);
        QVERIFY(pick.readAllStandardOutput().isEmpty());
        QCOMPARE(state().value("view").toString(), QString("root"));

        // One that gives up takes its pick with it.
        QProcess gone;
        gone.setProcessEnvironment(m_environment);
        gone.start(OMAGO_BINARY, {"pick"});
        gone.write("a\nb\n");
        gone.closeWriteChannel();
        QTRY_COMPARE_WITH_TIMEOUT(state().value("view").toString(), QString("pick"), 5000);
        gone.kill();
        QVERIFY(gone.waitForFinished(5000));
        QTRY_VERIFY(!state().value("shown").toBool());
        QCOMPARE(state().value("view").toString(), QString("root"));
    }

    void theDemoPicksFromTheLinesItWasGiven() {
        QProcess pick;
        pick.setProcessEnvironment(m_environment);
        pick.start(OMAGO_BINARY, {"--demo", "pick", "--files"});
        pick.write("README.md\nsrc/\n");
        pick.closeWriteChannel();
        auto demoState = [this] {
            return QJsonDocument::fromJson(omago({"--demo", "call", "window.state"}).output.toUtf8()).object();
        };
        QTRY_COMPARE_WITH_TIMEOUT(demoState().value("view").toString(), QString("pick"), 10000);
        QCOMPARE(demoState().value("rows").toInt(), 2);
        // The real one was never asked.
        QVERIFY(started().isEmpty());
        QCOMPARE(omago({"--demo", "hide"}).exitCode, 0);
        QVERIFY(pick.waitForFinished(5000));
        QCOMPARE(pick.exitCode(), 1);
        QVERIFY(pick.readAllStandardOutput().isEmpty());
    }

    void importOmacastAddsItsSettingsThroughTheDaemon() {
        QCOMPARE(omago({"import"}).exitCode, 2);
        QCOMPARE(omago({"import", "tuna"}).exitCode, 2);
        QCOMPARE(omago({"import", "omacast", "a", "b"}).exitCode, 2);
        QVERIFY(started().isEmpty());

        // Nothing of omacast's yet: said, and a failure.
        const Result nothing = omago({"import", "omacast"});
        QCOMPARE(nothing.exitCode, 1);
        QVERIFY(nothing.errors.contains("There is nothing of omacast's in " + m_home.path() + "/.local/share/omacast"));

        const QString db = m_home.path() + "/.local/share/omacast/db";
        QVERIFY(Support::write(db + "/settings.json",
                               "{\"schemaVersion\": 1, \"commands\": {\"app:firefox\": {\"alias\": \"ff\"}}}"));
        const Result imported = omago({"import", "omacast"});
        QCOMPARE(imported.exitCode, 0);
        QVERIFY2(imported.output.contains("  1 command settings"), qPrintable(imported.output));
        const QJsonObject commands =
            QJsonDocument::fromJson(Support::read(m_home.path() + "/.config/omago/commands.json")).object();
        QCOMPARE(commands.value("commands").toObject().value("app:firefox").toObject().value("alias").toString(),
                 QString("ff"));
        // Shown nowhere: an import needs no window.
        QVERIFY(!state().value("shown").toBool());
        QFile::remove(db + "/settings.json");

        // A folder of its own, given relative to where it is run.
        QVERIFY(Support::write(m_home.path() + "/copy/db/settings.json",
                               "{\"commands\": {\"app:foot\": {\"enabled\": false}}}"));
        QProcess process;
        process.setProcessEnvironment(m_environment);
        process.setWorkingDirectory(m_home.path());
        process.start(OMAGO_BINARY, {"import", "omacast", "copy"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(process.readAllStandardOutput().contains("Imported from " + m_home.path().toUtf8() + "/copy:"));
        QVERIFY(omago({"import", "omacast", "--demo"}).errors.contains("the demo imports nothing"));
    }

    void snippetsAndQuicklinksComeInAndGoOutThroughTheDaemon() {
        QCOMPARE(omago({"import", "snippets"}).exitCode, 2);
        QCOMPARE(omago({"import", "quicklinks", "a", "b"}).exitCode, 2);
        QCOMPARE(omago({"export"}).exitCode, 2);
        QCOMPARE(omago({"export", "snippets", "yaml"}).exitCode, 2);
        QCOMPARE(omago({"export", "quicklinks", "espanso"}).exitCode, 2);
        QVERIFY(started().isEmpty());

        // A file given relative to where it is run; the daemon reads it.
        QVERIFY(Support::write(m_home.path() + "/match.yml",
                               "matches:\n  - trigger: \";sig\"\n    label: Signature\n    replace: \"Best,\\n$|$\"\n"));
        QProcess process;
        process.setProcessEnvironment(m_environment);
        process.setWorkingDirectory(m_home.path());
        process.start(OMAGO_BINARY, {"import", "snippets", "match.yml"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()).trimmed(),
                 "Imported 1 snippets from " + m_home.path() + "/match.yml");
        QVERIFY(QFile::exists(m_home.path() + "/.config/omago/snippets/signature.md"));
        // Printed for espanso, and for Raycast.
        QTRY_VERIFY(omago({"export", "snippets", "espanso"}).output.contains("replace: \"Best,\\n$|$\""));
        const QJsonArray raycast = QJsonDocument::fromJson(omago({"export", "snippets"}).output.toUtf8()).array();
        QCOMPARE(raycast.size(), 1);
        QCOMPARE(raycast[0].toObject().value("text").toString(), QString("Best,\n{cursor}"));

        QVERIFY(Support::write(m_home.path() + "/links.json", "[{\"name\": \"Board\", \"link\": \"https://board.example.com\"}]"));
        const Result links = omago({"import", "quicklinks", m_home.path() + "/links.json"});
        QCOMPARE(links.exitCode, 0);
        QVERIFY(links.output.startsWith("Imported 1 quicklinks"));
        QTRY_VERIFY(omago({"export", "quicklinks"}).output.contains("\"link\": \"https://board.example.com\""));
        // Nothing there is said, and a failure.
        const Result missing = omago({"import", "quicklinks", m_home.path() + "/none.json"});
        QCOMPARE(missing.exitCode, 1);
        QVERIFY(missing.errors.contains("none.json could not be read"));
    }

    void aReminderGoesToOmagoOrSaysOnlyThatTheTimeIsUp() {
        QCOMPARE(omago({"reminder"}).exitCode, 2);
        QCOMPARE(omago({"reminder", "omarchy-reminder-10m-1/../x"}).exitCode, 2);
        QCOMPARE(omago({"reminder", "omarchy-reminder-10m-1766580000", "extra"}).exitCode, 2);
        QCOMPARE(omago({"--demo", "reminder", "omarchy-reminder-10m-1766580000"}).exitCode, 1);

        // Without Omago, Omarchy's words for the time, and nothing of the message.
        const QString unit = "omarchy-reminder-10m-1766580000";
        const QString message = runtime() + "/omarchy-reminders/" + unit + ".message";
        QVERIFY(Support::write(message, "call Ada"));
        QCOMPARE(omago({"reminder", unit}).exitCode, 0);
        QVERIFY(started().isEmpty());
        const QByteArray sent = Support::read(notifyLog());
        QVERIFY2(sent.contains("reminder.title --count 10 reminder.minutesUp 10"), sent.constData());
        QVERIFY(!sent.contains("Ada"));
        QVERIFY(!QFileInfo::exists(message));
        QTRY_VERIFY(Support::read(osdLog()).contains("omarchy.indicators refresh"));

        // With Omago running, it reads the message itself.
        QFile::remove(notifyLog());
        QCOMPARE(omago({"show"}).exitCode, 0);
        QCOMPARE(omago({"hide"}).exitCode, 0);
        QVERIFY(Support::write(message, "call Ada"));
        QCOMPARE(omago({"reminder", unit}).exitCode, 0);
        QVERIFY(!QFileInfo::exists(message));
        QVERIFY(!QFileInfo::exists(notifyLog()));
    }

    void theClientLoadsQtCoreAndNothingElseOfQt() {
        // Each library is time before the daemon hears the key; QtGui and
        // the rest cost about 10 ms.
        QProcess readelf;
        readelf.start("readelf", {"-d", OMAGO_BINARY});
        QVERIFY(readelf.waitForFinished());
        const QString needed = QString::fromUtf8(readelf.readAllStandardOutput());
        QVERIFY(needed.contains("libQt6Core"));
        QVERIFY2(!needed.contains("libQt6Gui") && !needed.contains("libQt6Network") && !needed.contains("libQt6Qml"),
                 qPrintable(needed));
    }
};

QTEST_GUILESS_MAIN(ClientTests)
#include "client_tests.moc"
