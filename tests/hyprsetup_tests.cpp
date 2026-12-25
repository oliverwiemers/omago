#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include "hyprsetup.h"
#include "support.h"

// `omago setup hyprland`, on made-up config folders: what it finds, what it
// offers, and that it writes omago.lua and nothing else, only once asked.
class HyprSetupTests : public QObject {
    Q_OBJECT

    // A Hyprland folder as Omarchy makes it, and Omarchy's own defaults
    // with dictation on Alt+Space.
    struct Desk {
        QTemporaryDir dir;
        QString hypr() const { return dir.path() + "/hypr"; }
        QString omarchy() const { return dir.path() + "/omarchy"; }
        QStringList output;
        QList<QStringList> hyprctl;
        QByteArray configErrors;
        int asked = 0;
        bool answer = false;

        Desk() {
            Support::write(hypr() + "/hyprland.lua", "require(\"default.hypr.omarchy\")\nrequire(\"hypr.bindings\")\n");
            Support::write(hypr() + "/bindings.lua", "o.bind(\"SUPER + RETURN\", \"Terminal\", \"foot\")\n");
            Support::write(omarchy() + "/default/hypr/bindings/dictation.lua",
                           "if o.dictation_installed() then\n  o.bind(\"ALT + SPACE\", \"Toggle dictation\", \"omarchy-dictation toggle\")\nend\n");
        }

        HyprSetup::Options options(bool yes = false, bool print = false) {
            HyprSetup::Options options;
            options.folder = hypr();
            options.omarchy = omarchy();
            options.yes = yes;
            options.print = print;
            options.hyprland = true;
            options.now = 1798000000;
            options.out = [this](const QString &text) { output << text; };
            options.ask = [this](const QString &) {
                ++asked;
                return answer;
            };
            options.hyprctl = [this](const QStringList &arguments, QByteArray *out) {
                hyprctl << arguments;
                if (arguments == QStringList{"configerrors"})
                    *out = configErrors;
                return 0;
            };
            return options;
        }
        QString said() const { return output.join('\n'); }
        QString own() const { return hypr() + "/omago.lua"; }
    };

private slots:
    void keysAreComparedAsHyprlandReadsThem() {
        QCOMPARE(HyprSetup::normalKeys("ALT + SPACE"), QString("ALT+SPACE"));
        QCOMPARE(HyprSetup::normalKeys("space+alt"), QString("ALT+SPACE"));
        QCOMPARE(HyprSetup::normalKeys("SHIFT + SUPER + CTRL + J"), QString("SUPER+CTRL+SHIFT+J"));
        QCOMPARE(HyprSetup::normalKeys("MOD4 + Control + k"), QString("SUPER+CTRL+K"));
    }

    void theScanFindsWhatRunsOmagoButNotInCommentsOrBackups() {
        Desk desk;
        Support::write(desk.hypr() + "/bindings.lua",
                       "-- o.bind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n"
                       "o.rebind(\"SUPER + SPACE\", \"Omago\", \"uwsm-app -- omago toggle\", { submap_universal = true }) -- mine\n"
                       "o.bind(\"CTRL + ALT + H\", \"Clipboard\", \"omago toggle clipboard\")\n"
                       "hl.define_submap(\"omago\", function()\n  hl.bind(\"SUPER + F24\", hl.dsp.no_op())\nend)\n"
                       "-- hl.dsp.global(\"omacast:toggle\")\n");
        Support::write(desk.hypr() + "/autostart.lua", "o.launch_on_start(\"omago daemon\")\n");
        Support::write(desk.hypr() + "/bindings.lua.bak.1797000000", "o.bind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n");
        const HyprSetup::Scan scan = HyprSetup::scan(desk.hypr(), desk.omarchy());

        const auto open = HyprSetup::opener(scan);
        QVERIFY(open);
        QCOMPARE(open->keys, QString("SUPER + SPACE"));
        QCOMPARE(open->command, QString("omago toggle"));
        QCOMPARE(open->file, QString("bindings.lua"));
        QCOMPARE(open->line, 2);
        QVERIFY(open->universal);
        QVERIFY(scan.submap);
        QCOMPARE(scan.submap->line, 4);
        QVERIFY(scan.autostart);
        QCOMPARE(scan.autostart->file, QString("autostart.lua"));
        QVERIFY(!scan.required);
        QVERIFY(!scan.omacast);
        QVERIFY(!scan.ownExists);
        // Omarchy's, from its own folder.
        QCOMPARE(scan.defaults.size(), 1);
        QCOMPARE(scan.defaults[0].description, QString("Toggle dictation"));
        QCOMPARE(scan.defaults[0].file, QString("default/hypr/bindings/dictation.lua"));
    }

    void anEmptyConfigGetsTheKeyTheSubmapAndTheDaemon() {
        Desk desk;
        const HyprSetup::Plan plan = HyprSetup::plan(HyprSetup::scan(desk.hypr(), desk.omarchy()));
        QVERIFY(plan.needed);
        QCOMPARE(plan.adds.size(), 3);
        QVERIFY(plan.kept.isEmpty());
        QCOMPARE(plan.notes.size(), 1);
        QVERIFY(plan.notes[0].contains("Toggle dictation"));
        QVERIFY(plan.text.contains("o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\", { submap_universal = true })"));
        QVERIFY(plan.text.contains("hl.define_submap(\"omago\""));
        QVERIFY(plan.text.contains("o.launch_on_start(\"omago daemon\")"));
        // The window keys come as examples only.
        QVERIFY(plan.text.contains("-- o.bind(\"CTRL + ALT + LEFT\""));
    }

    void whatTheConfigHasIsLeftOutAndAnotherKeyIsNamed() {
        Desk desk;
        Support::write(desk.hypr() + "/bindings.lua", "o.bind(\"ALT + SPACE\", \"Launcher\", \"walker\")\n"
                                                      "hl.define_submap(\"omago\", function() end)\n");
        const HyprSetup::Plan plan = HyprSetup::plan(HyprSetup::scan(desk.hypr(), desk.omarchy()));
        QVERIFY(plan.needed);
        QCOMPARE(plan.adds.size(), 2);
        QCOMPARE(plan.kept, QStringList{"the omago submap (bindings.lua:2)"});
        QVERIFY(!plan.text.contains("hl.define_submap"));
        QVERIFY(plan.text.contains("-- The omago submap is defined in bindings.lua:2 already."));
        QCOMPARE(plan.notes.size(), 2);
        QVERIFY(plan.notes[0].contains("\"Launcher\" in bindings.lua:1"));

        // With all of it there, nothing is.
        Support::write(desk.hypr() + "/bindings.lua", "o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n"
                                                      "hl.define_submap(\"omago\", function() end)\n");
        Support::write(desk.hypr() + "/autostart.lua", "o.launch_on_start(\"omago daemon\")\n");
        QVERIFY(!HyprSetup::plan(HyprSetup::scan(desk.hypr(), desk.omarchy())).needed);
    }

    void printShowsThePlanAndWritesNothing() {
        Desk desk;
        QCOMPARE(HyprSetup::run(desk.options(false, true)), 0);
        QVERIFY(!QFileInfo::exists(desk.own()));
        QCOMPARE(desk.asked, 0);
        QVERIFY(desk.said().contains("Omago would write"));
        QVERIFY(desk.said().contains("require(\"hypr.omago\")"));
        QVERIFY(desk.said().contains("o.launch_on_start(\"omago daemon\")"));
    }

    void itAsksAndANoWritesNothing() {
        Desk desk;
        const QByteArray bindings = Support::read(desk.hypr() + "/bindings.lua");
        QCOMPARE(HyprSetup::run(desk.options()), 1);
        QCOMPARE(desk.asked, 1);
        QVERIFY(!QFileInfo::exists(desk.own()));
        QVERIFY(desk.said().contains("Nothing was written."));

        desk.answer = true;
        QCOMPARE(HyprSetup::run(desk.options()), 0);
        QCOMPARE(desk.asked, 2);
        QVERIFY(Support::read(desk.own()).contains("omago toggle"));
        // Only omago.lua: hyprland.lua isn't loading it yet, so Hyprland
        // isn't asked to reload either.
        QCOMPARE(Support::read(desk.hypr() + "/bindings.lua"), bindings);
        QCOMPARE(Support::read(desk.hypr() + "/hyprland.lua"),
                 QByteArray("require(\"default.hypr.omarchy\")\nrequire(\"hypr.bindings\")\n"));
        QVERIFY(desk.hyprctl.isEmpty());
        QCOMPARE(QDir(desk.hypr()).entryList(QDir::Files).size(), 3);

        // Again, it is up to date.
        desk.output.clear();
        QCOMPARE(HyprSetup::run(desk.options()), 0);
        QCOMPARE(desk.asked, 2);
        QVERIFY(desk.said().contains("is up to date"));
    }

    void onceLoadedHyprlandReloadsAndSaysWhatIsWrong() {
        Desk desk;
        Support::write(desk.hypr() + "/hyprland.lua", "require(\"hypr.bindings\")\nrequire(\"hypr.omago\")\n");
        // A file of the user's own that lacks the daemon: kept beside the new one.
        Support::write(desk.own(), "o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n");
        desk.configErrors = "omago.lua:3: something\n";
        QCOMPARE(HyprSetup::run(desk.options(true)), 1);
        QCOMPARE(desk.asked, 0);
        QCOMPARE(desk.hyprctl, (QList<QStringList>{{"reload"}, {"configerrors"}}));
        QVERIFY(desk.said().contains("Hyprland reports problems in its config:\nomago.lua:3: something"));
        QCOMPARE(Support::read(desk.own() + ".bak.1798000000"), QByteArray("o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\")\n"));
        QVERIFY(Support::read(desk.own()).contains("o.launch_on_start(\"omago daemon\")"));

        // Loaded and complete: nothing to do, and the user's changes stay.
        Support::write(desk.own(), Support::read(desk.own()) + "-- mine\n");
        desk.output.clear();
        desk.hyprctl.clear();
        QCOMPARE(HyprSetup::run(desk.options(true)), 0);
        QVERIFY(desk.said().contains("has everything Omago needs"));
        QVERIFY(Support::read(desk.own()).endsWith("-- mine\n"));
        QVERIFY(desk.hyprctl.isEmpty());
    }

    void withoutHyprlandsLuaConfigItStops() {
        Desk desk;
        QFile::remove(desk.hypr() + "/hyprland.lua");
        QCOMPARE(HyprSetup::run(desk.options(true)), 1);
        QVERIFY(desk.said().contains("there is no"));
        QVERIFY(!QFileInfo::exists(desk.own()));
    }
};

QTEST_GUILESS_MAIN(HyprSetupTests)
#include "hyprsetup_tests.moc"
