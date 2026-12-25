#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include "doctor.h"
#include "support.h"

// `omago doctor` over a made-up home: what it says with and without a
// daemon, and what it tells the user to do.
class DoctorTests : public QObject {
    Q_OBJECT

    struct Desk {
        QTemporaryDir dir;
        QSet<QString> missing;
        Doctor::Environment environment;

        Desk() {
            const QString home = dir.path() + "/home";
            environment.home = home;
            environment.omarchy = dir.path() + "/omarchy";
            environment.runtime = dir.path() + "/run";
            environment.paths = Paths::under(home + "/omago");
            environment.dataDirs = {home + "/.local/share", dir.path() + "/usr/share"};
            environment.version = "1.0.0";
            environment.passwordStore = home + "/.password-store";
            environment.hyprland = true;
            environment.now = 1798000000000;
            environment.hasProgram = [this](const QString &name) { return !missing.contains(name); };
            for (const QString &folder : {environment.paths.config, environment.paths.data, environment.paths.cache})
                Private::makeDirectory(folder, folder);
            Support::write(home + "/.config/hypr/hyprland.lua", "require(\"hypr.bindings\")\n");
            Support::write(home + "/.config/hypr/bindings.lua", "o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n"
                                                                 "hl.define_submap(\"omago\", function() end)\n");
            Support::write(home + "/.config/hypr/autostart.lua", "o.launch_on_start(\"omago daemon\")\n");
            Support::write(home + "/.local/state/omarchy/current/theme/colors.toml", "accent = \"#7aa2f7\"\n");
            Support::write(home + "/.local/share/applications/mimeinfo.cache",
                           "[MIME Cache]\nx-scheme-handler/omago=omago-deeplink.desktop;\n");
        }

        static Doctor::Daemon daemon() {
            Doctor::Daemon daemon;
            daemon.version = "1.0.0";
            daemon.pid = 4242;
            daemon.configFile = true;
            daemon.hyprland = true;
            daemon.submap = true;
            daemon.clipboard = true;
            daemon.recording = true;
            daemon.index = true;
            daemon.indexBuilt = 1798000000000 - 8 * 60000;
            daemon.indexed = 12345;
            return daemon;
        }

        QList<Doctor::Check> run(const std::optional<Doctor::Daemon> &daemon) { return Doctor::check(environment, daemon); }
    };

    static QStringList texts(const QList<Doctor::Check> &checks, Doctor::State state) {
        QStringList found;
        for (const Doctor::Check &check : checks)
            if (check.state == state)
                found << check.text;
        return found;
    }

private slots:
    void aWiredUpDesktopIsAllOk() {
        Desk desk;
        const QList<Doctor::Check> checks = desk.run(Desk::daemon());
        QVERIFY2(texts(checks, Doctor::State::Warning).isEmpty(), qPrintable(texts(checks, Doctor::State::Warning).join('\n')));
        QVERIFY(!Doctor::failed(checks));
        const QStringList ok = texts(checks, Doctor::State::Ok);
        QVERIFY(ok.contains("Omago 1.0.0 is running (process 4242)"));
        QVERIFY(ok.contains("~/omago/config/config.toml has no mistakes"));
        QVERIFY(ok.contains("Omago's folders and what it keeps are private"));
        QVERIFY(ok.contains("Hyprland answers Omago"));
        QVERIFY(ok.contains("ALT + SPACE opens Omago (bindings.lua:1)"));
        QVERIFY(ok.contains("omago daemon starts at login (autostart.lua:1)"));
        QVERIFY(ok.contains("Every program Omago uses is installed"));
        QVERIFY(ok.contains("omago:// links open Omago"));
        QVERIFY(ok.contains("Clipboard History is recording"));
        QVERIFY(ok.contains("Search Files has 12,345 files indexed (8 minutes ago)"));

        const QString text = Doctor::text(checks);
        QVERIFY(text.startsWith("Omago\n  \u2713 Omago 1.0.0 is running (process 4242)\n"));
        QVERIFY(text.contains("\nHyprland\n"));
        const QJsonArray json = QJsonDocument::fromJson(Doctor::json(checks)).array();
        QCOMPARE(json.size(), checks.size());
        QCOMPARE(json[0].toObject().value("state").toString(), QString("ok"));
        QCOMPARE(json[0].toObject().value("group").toString(), QString("Omago"));
    }

    void withoutADaemonItSaysSoAndChecksTheRest() {
        Desk desk;
        const QList<Doctor::Check> checks = desk.run(std::nullopt);
        QVERIFY(Doctor::failed(checks));
        QCOMPARE(texts(checks, Doctor::State::Failure), QStringList{"Omago is not running"});
        QVERIFY(texts(checks, Doctor::State::Ok).contains("ALT + SPACE opens Omago (bindings.lua:1)"));
        QVERIFY(Doctor::text(checks).contains("    omago daemon starts it"));
        // One that answers but can't be asked is older than the doctor.
        desk.environment.answered = true;
        QCOMPARE(texts(desk.run(std::nullopt), Doctor::State::Warning), QStringList{"The Omago that runs is too old to be asked"});
    }

    void theDaemonsFactsCrossTheSocketWhole() {
        Doctor::Daemon daemon = Desk::daemon();
        daemon.problems = {"config.toml line 3: window.zoom should be between 0.8 and 1.5"};
        daemon.programs = {{"wl-copy", true}, {"hyprpicker", false}};
        const QByteArray json = QJsonDocument(Doctor::toJson(daemon)).toJson(QJsonDocument::Compact);
        const auto back = Doctor::fromJson(json);
        QVERIFY(back);
        QCOMPARE(back->version, daemon.version);
        QCOMPARE(back->pid, daemon.pid);
        QCOMPARE(back->problems, daemon.problems);
        QCOMPARE(back->indexBuilt, daemon.indexBuilt);
        QCOMPARE(back->indexed, daemon.indexed);
        QCOMPARE(back->programs, daemon.programs);
        QVERIFY(back->submap && back->recording && back->hyprland);
        QVERIFY(!Doctor::fromJson("{}"));
        QVERIFY(!Doctor::fromJson("there is no method"));
    }

    void whatIsWrongComesWithWhatToDo() {
        Desk desk;
        Doctor::Daemon daemon = Desk::daemon();
        daemon.version = "0.9.0";
        daemon.problems = {"config.toml line 3: window.zoom should be between 0.8 and 1.5"};
        daemon.recording = false;
        // The daemon's PATH counts over the client's.
        daemon.programs = {{"hyprpicker", false}, {"wtype", false}};
        QFile::setPermissions(desk.environment.paths.data, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup
                                                               | QFile::ExeGroup);
        Support::write(desk.environment.paths.data + "/db/frecency.json", "{}");
        QFile::setPermissions(desk.environment.paths.data + "/db/frecency.json", QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther);
        QFile::remove(desk.environment.home + "/.config/hypr/bindings.lua");
        QFile::remove(desk.environment.home + "/.local/share/applications/mimeinfo.cache");
        const QList<Doctor::Check> checks = desk.run(daemon);

        const QStringList warnings = texts(checks, Doctor::State::Warning);
        QVERIFY(warnings.contains("The running Omago is 0.9.0, but this omago is 1.0.0"));
        QVERIFY(warnings.contains("config.toml line 3: window.zoom should be between 0.8 and 1.5"));
        QVERIFY(warnings.contains("~/omago/data can be opened by others (mode 0750)"));
        QVERIFY(warnings.contains("1 file in ~/omago/data can be read by others"));
        QVERIFY(warnings.contains("No key in Hyprland's config opens Omago"));
        QVERIFY(warnings.contains("hyprpicker is missing, so Pick Color is not there"));
        QVERIFY(warnings.contains("omago:// links don't reach Omago"));
        // The live submap still counts, from the daemon.
        QVERIFY(!warnings.join('\n').contains("submap"));
        const QStringList failures = texts(checks, Doctor::State::Failure);
        QVERIFY(failures.contains("wtype is missing, so pasting into the window you came from won't work"));
        QVERIFY(failures.contains("Clipboard History is on, but its watcher isn't running"));
        QVERIFY(Doctor::failed(checks));
        const QString text = Doctor::text(checks);
        QVERIFY(text.contains("  ! hyprpicker is missing, so Pick Color is not there\n    omarchy pkg add hyprpicker"));
        QVERIFY(text.contains("    chmod -R go= ~/omago/data"));
        QVERIFY(text.contains("    omago setup hyprland offers ALT + SPACE"));
    }

    void omagoLuaCountsOnlyOnceLoaded() {
        Desk desk;
        const QString hypr = desk.environment.home + "/.config/hypr";
        QFile::remove(hypr + "/bindings.lua");
        QFile::remove(hypr + "/autostart.lua");
        Support::write(hypr + "/omago.lua", "o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n"
                                            "hl.define_submap(\"omago\", function() end)\no.launch_on_start(\"omago daemon\")\n");
        Doctor::Daemon daemon = Desk::daemon();
        daemon.submap = false;
        QStringList warnings = texts(desk.run(daemon), Doctor::State::Warning);
        QVERIFY(warnings.contains("~/.config/hypr/omago.lua is not loaded"));
        QVERIFY(warnings.contains("No key in Hyprland's config opens Omago"));

        Support::write(hypr + "/hyprland.lua", "require(\"hypr.omago\")\n");
        const QList<Doctor::Check> checks = desk.run(daemon);
        QVERIFY2(texts(checks, Doctor::State::Warning).isEmpty(), qPrintable(texts(checks, Doctor::State::Warning).join('\n')));
        QVERIFY(texts(checks, Doctor::State::Ok).contains("ALT + SPACE opens Omago (omago.lua:1)"));
        QVERIFY(texts(checks, Doctor::State::Ok).contains("omago daemon starts at login (omago.lua)"));
    }

    void passwordManagersAreNamed() {
        Desk desk;
        desk.missing = {"rbw", "op"};
        QDir().mkpath(desk.environment.passwordStore);
        QVERIFY(texts(desk.run(Desk::daemon()), Doctor::State::Ok).contains("Search Passwords can use pass, bw"));
        desk.missing = {"gpg", "rbw", "bw", "op"};
        QCOMPARE(texts(desk.run(Desk::daemon()), Doctor::State::Note),
                 QStringList{"No password manager (pass, rbw, bw or op), so Search Passwords has none to search"});
    }

    void everyProgramItAsksAboutIsListed() {
        const QStringList names = Doctor::programNames();
        for (const Doctor::Program &program : Doctor::programs()) {
            QVERIFY(names.contains(program.name));
            QVERIFY(!program.use.isEmpty());
        }
        QVERIFY(names.contains("omarchy-launch-editor"));
        QVERIFY(names.contains("rbw"));
    }
};

QTEST_GUILESS_MAIN(DoctorTests)
#include "doctor_tests.moc"
