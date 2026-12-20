#include <QSignalSpy>
#include <QtTest>

#include "actions.h"
#include "calc.h"
#include "desk.h"
#include "launcher.h"
#include "learning.h"

// The launcher as the keys drive it, without a window: what is picked in
// each slot, what Return then asks of the desktop, and what is remembered.
class LauncherTests : public QObject {
    Q_OBJECT

private:
    struct Bench {
        Desk desk;
        Catalogs catalogs;
        Learning learning;
        Actions actions;
        Launcher launcher;
        qint64 now = 1000000;

        Bench()
            : catalogs(&desk.platform, desk.paths), actions(&desk.platform, &catalogs, desk.directory.path() + "/config.toml"),
              launcher(&catalogs, &actions, &learning) {
            launcher.setClock([this] { return now; });
            launcher.setConfig(desk.config);
        }

        // The files are walked on a thread of their own; wait for them, then
        // open the launcher.
        bool open() {
            if (!QTest::qWaitFor([this] { return !catalogs.items("files").isEmpty(); }, 5000))
                return false;
            launcher.summon();
            return launcher.shown();
        }

        void reconfigure() { launcher.setConfig(desk.config); }

        bool press(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) { return launcher.key(key, int(modifiers), QString()); }
        QVariantMap pane(int number) const { return launcher.panes().value(number).toMap(); }
        QString picked(int number = 0) const { return launcher.current(number).id; }
        QStringList titles() {
            QStringList all;
            for (int row = 0; row < model()->rowCount(); ++row)
                all << model()->data(model()->index(row, 0), ResultsModel::Title).toString();
            return all;
        }
        Support::FakePlatform &platform() { return desk.platform; }
        QAbstractItemModel *model() { return launcher.results(); }
    };

private slots:
    void nothingIsPickedBeforeAnythingIsTyped() {
        Bench bench;
        QVERIFY(bench.open());
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
        QCOMPARE(bench.launcher.index(), -1);
        QVERIFY(bench.launcher.subjects().isEmpty());
        // The sources are offered to look around in.
        QVERIFY(bench.titles().contains("Applications"));
        QVERIFY(bench.launcher.listShown());

        // Return has nothing to run, so it does nothing at all.
        bench.press(Qt::Key_Return);
        QVERIFY(bench.launcher.shown());
        QVERIFY(bench.platform().started.isEmpty());

        // Down steps into what is offered.
        bench.press(Qt::Key_Down);
        QCOMPARE(bench.launcher.index(), 0);
        QVERIFY(!bench.launcher.subjects().isEmpty());
    }

    void typingFindsAnAppAndReturnOpensIt() {
        Bench bench;
        QVERIFY(bench.open());
        // The letters arrive as the window passes them on.
        for (const QChar letter : QString("fire"))
            QVERIFY(bench.launcher.key(Qt::Key_A, 0, QString(letter)));
        QCOMPARE(bench.picked(), QString("app:firefox"));
        QCOMPARE(bench.pane(0).value("title").toString(), QString("Firefox"));
        QCOMPARE(bench.pane(0).value("query").toString(), QString("fire"));
        QCOMPARE(bench.launcher.action().id, QString("open"));
        QCOMPARE(bench.pane(1).value("title").toString(), QString("Open"));
        // Open needs nothing more, so there is no third slot.
        QCOMPARE(bench.pane(2).value("shown").toBool(), false);

        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "firefox.desktop"}));
        QVERIFY(!bench.launcher.shown());
    }

    void theMatchedLettersAreMarkedForTheWindow() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("ff");
        QCOMPARE(bench.pane(0).value("positions").toList(), QVariantList({0, 4}));
        QCOMPARE(bench.launcher.highlighted("A<b", {1}, "#fff"), QString("A<font color=\"#fff\"><b>&lt;</b></font>b"));
    }

    void controlReturnRunsTheSecondAction() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fire");
        QCOMPARE(bench.launcher.action().id, QString("open"));
        // The footer says what each key would do.
        QCOMPARE(bench.launcher.returnHint(), QString("Open"));
        QCOMPARE(bench.launcher.alternativeHint(), QString("Open New Window"));
        bench.press(Qt::Key_Return, Qt::ControlModifier);
        // Firefox in a window of its own, even with one open.
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "firefox.desktop"}));
        QVERIFY(!bench.launcher.shown());

        // A file is copied rather than opened.
        bench.launcher.summon();
        bench.launcher.type("notes");
        bench.press(Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(bench.platform().ran.constLast().program == "wl-copy");
        QVERIFY(!bench.launcher.shown());

        // An action picked by hand is the one run.
        bench.launcher.summon();
        bench.launcher.type("notes");
        bench.launcher.focusPane(1);
        bench.launcher.type("ow");
        QCOMPARE(bench.launcher.alternativeHint(), QString());
        bench.press(Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(bench.launcher.action().id, QString("open-with"));
        QCOMPARE(bench.launcher.pane(), 2);
    }

    void upBringsBackTheCommandsRunLately() {
        Bench bench;
        QVERIFY(bench.open());
        // Nothing run yet: ↑ has nothing to bring back.
        bench.press(Qt::Key_Up);
        QCOMPARE(bench.launcher.crumbs(), QString());

        bench.launcher.type("fire");
        bench.press(Qt::Key_Return, Qt::ControlModifier);
        bench.launcher.summon();
        bench.launcher.type("notes");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("open w");
        bench.press(Qt::Key_Return);
        bench.launcher.type("edit");
        bench.press(Qt::Key_Return);
        bench.launcher.summon();
        bench.launcher.type("wikipedia");
        bench.press(Qt::Key_Return);
        bench.launcher.type("secret plans");
        bench.press(Qt::Key_Return);
        const int runs = bench.platform().started.size();

        // The last one first. What was typed for the search is not kept.
        bench.launcher.summon();
        bench.press(Qt::Key_Up);
        QCOMPARE(bench.picked(), QString("link:Wikipedia"));
        QCOMPARE(bench.launcher.action().id, QString("open-link"));
        QCOMPARE(bench.launcher.pane(), 2);
        QCOMPARE(bench.pane(2).value("text").toString(), QString());
        QCOMPARE(bench.launcher.crumbs(), QString("Recent 1 of 3"));

        bench.press(Qt::Key_Up);
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents/notes.md"));
        QCOMPARE(bench.launcher.action().id, QString("open-with"));
        QCOMPARE(bench.picked(2), QString("app:editor"));

        bench.press(Qt::Key_Up);
        QCOMPARE(bench.picked(), QString("app:firefox"));
        QCOMPARE(bench.launcher.action().id, QString("open-new"));
        // The oldest stays.
        bench.press(Qt::Key_Up);
        QCOMPARE(bench.picked(), QString("app:firefox"));
        QCOMPARE(bench.launcher.crumbs(), QString("Recent 3 of 3"));

        // ↓ comes back, and past the newest the launcher is empty again.
        bench.press(Qt::Key_Down);
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents/notes.md"));
        bench.press(Qt::Key_Down);
        bench.press(Qt::Key_Down);
        QCOMPARE(bench.launcher.crumbs(), QString());
        QCOMPARE(bench.pane(0).value("query").toString(), QString());

        // Return runs the one brought back.
        bench.press(Qt::Key_Up);
        bench.press(Qt::Key_Up);
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().started.size(), runs + 1);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "editor.desktop", bench.desk.path("Documents/notes.md")}));

        // Once something is typed, the arrows are the list's again.
        bench.launcher.summon();
        bench.launcher.type("f");
        bench.press(Qt::Key_Up);
        QCOMPARE(bench.launcher.crumbs(), QString());
    }

    void altAndANumberRunsTheResultInThatPlace() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes");
        bench.press(Qt::Key_Tab);
        const QStringList actions = bench.titles();
        QCOMPARE(actions.value(2), QString("Open With…"));
        // The third action, which wants a target.
        bench.press(Qt::Key_3, Qt::AltModifier);
        QCOMPARE(bench.launcher.action().id, QString("open-with"));
        QCOMPARE(bench.launcher.pane(), 2);
        const int editor = bench.titles().indexOf("Editor");
        QVERIFY(editor >= 0);
        bench.press(Qt::Key_1 + editor, Qt::AltModifier);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "editor.desktop", bench.desk.path("Documents/notes.md")}));
        QVERIFY(!bench.launcher.shown());

        // A place the list doesn't reach does nothing.
        bench.launcher.summon();
        bench.launcher.type("notes");
        const int runs = bench.platform().started.size() + bench.platform().ran.size();
        bench.press(Qt::Key_9, Qt::AltModifier);
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.platform().started.size() + bench.platform().ran.size(), runs);
    }

    void aPickShowsOnlyWhatItWasGivenAndSaysWhatWasPicked() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.dismiss();
        QList<QStringList> answers;
        QList<bool> picked;
        auto done = [&](bool ok, const QStringList &values) {
            picked << ok;
            answers << values;
        };
        bench.launcher.pick({Item::text("alpha"), Item::text("beta"), Item::text("gamma")}, "Kill", done);
        QVERIFY(bench.launcher.shown());
        QVERIFY(bench.launcher.picking());
        QCOMPARE(bench.titles(), QStringList({"alpha", "beta", "gamma"}));
        // The first is picked already, and the prompt names the action.
        QCOMPARE(bench.picked(), QString("text:alpha"));
        QCOMPARE(bench.launcher.action().title, QString("Kill"));
        bench.launcher.type("gam");
        QCOMPARE(bench.titles(), QStringList({"gamma"}));
        bench.press(Qt::Key_Return);
        QCOMPARE(picked, QList<bool>({true}));
        QCOMPARE(answers.constLast(), QStringList({"gamma"}));
        QVERIFY(!bench.launcher.shown());
        QVERIFY(!bench.launcher.picking());
        // A pick runs nothing and teaches nothing.
        QVERIFY(bench.platform().started.isEmpty());
        QVERIFY(bench.learning.sentences().isEmpty());

        // Several, collected with a comma, or something typed instead.
        bench.launcher.pick({Item::text("alpha"), Item::text("beta")}, QString(), done);
        QCOMPARE(bench.launcher.action().title, QString("Pick"));
        bench.launcher.type("alp,bet");
        bench.press(Qt::Key_Return);
        QCOMPARE(answers.constLast(), QStringList({"alpha", "beta"}));
        bench.launcher.pick({Item::text("alpha")}, QString(), done);
        bench.launcher.type(".delta");
        bench.press(Qt::Key_Return);
        QCOMPARE(answers.constLast(), QStringList({"delta"}));

        // Closed, or asked for something else, it answers that nothing was.
        bench.launcher.pick({Item::text("alpha")}, QString(), done);
        bench.press(Qt::Key_Escape);
        QCOMPARE(picked.constLast(), false);
        bench.launcher.pick({Item::text("alpha")}, QString(), done);
        bench.launcher.pick({Item::text("beta")}, QString(), done);
        QCOMPARE(picked.constLast(), false);
        QCOMPARE(bench.titles(), QStringList({"beta"}));
        QCOMPARE(picked.size(), 5);

        // Files are picked as their paths, and the usual launcher is back after.
        const Item notes = bench.desk.file("Documents/notes.md");
        bench.launcher.pick({notes}, QString(), done);
        bench.press(Qt::Key_Return);
        QCOMPARE(answers.constLast(), QStringList({bench.desk.path("Documents/notes.md")}));
        bench.launcher.summon();
        QVERIFY(bench.titles().contains("Applications"));
    }

    void theCommandIsCopiedAsACommandLine() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fire");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("new");
        QCOMPARE(bench.launcher.commandLine(), QString("bonito run app:firefox open-new"));
        bench.press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(bench.platform().last("wl-copy").input, QByteArray("bonito run app:firefox open-new"));

        // With a target still to choose, it is staged; with one, it runs.
        bench.launcher.summon();
        bench.launcher.type("notes");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("open w");
        const QString notes = "file:" + bench.desk.path("Documents/notes.md");
        QCOMPARE(bench.launcher.commandLine(), "bonito stage " + notes + " open-with");
        bench.press(Qt::Key_Return);
        bench.launcher.type("edit");
        QCOMPARE(bench.launcher.commandLine(), "bonito run " + notes + " open-with app:editor");

        // Typed text is quoted for the shell.
        bench.launcher.summon();
        bench.launcher.type("wikipedia");
        bench.press(Qt::Key_Return);
        bench.launcher.setText("it's tuna");
        QCOMPARE(bench.launcher.commandLine(), QString("bonito run link:Wikipedia open-link 'it'\\''s tuna'"));

        // Nothing picked, nothing to copy.
        bench.launcher.summon();
        QCOMPARE(bench.launcher.commandLine(), QString());
        bench.press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(bench.launcher.failed());
    }

    void comboKeysCanBeFoundByName() {
        Bench bench;
        QVERIFY(bench.open());
        // By default only by stepping into them.
        bench.launcher.type("screensh");
        QVERIFY(bench.picked() != "keys:o s");

        bench.desk.config.sources["combo"] = Config::Search;
        bench.reconfigure();
        bench.launcher.summon();
        bench.launcher.type("screensh");
        QCOMPARE(bench.picked(), QString("keys:o s"));
        QCOMPARE(bench.launcher.current(0).subtitle, QString("Omarchy · o s"));
        bench.press(Qt::Key_Return);
        QVERIFY(bench.platform().started.constLast().arguments.join(' ').contains("omarchy screenshot"));
        QVERIFY(!bench.launcher.shown());

        // A group opens in Combo Mode, ready for its keys.
        QCOMPARE(bench.launcher.run("keys:o", "run"), QString());
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.mode(), QString("combo"));
        QCOMPARE(bench.launcher.crumbs(), QString("Omarchy"));
    }

    void exchangeRatesAreFetchedWhenACurrencyIsConverted() {
        const auto clear = qScopeGuard([] { Calc::setRates({}, QDate()); });
        Bench bench;
        bench.platform().answers["curl"] = {0,
                                            "<Envelope><Cube><Cube time=\"2025-03-07\"><Cube currency=\"USD\" rate=\"1.05\"/>"
                                            "<Cube currency=\"DKK\" rate=\"7.46\"/></Cube></Cube></Envelope>",
                                            QByteArray()};
        QVERIFY(bench.open());
        // Other sums ask nobody.
        bench.launcher.type(".6*7");
        QVERIFY(!bench.platform().used("curl"));

        bench.launcher.summon();
        bench.launcher.type(".10 dkk in usd");
        QCOMPARE(bench.platform().last("curl").arguments.constLast(),
                 QString("https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"));
        // The answer comes as the rates do.
        QVERIFY(QTest::qWaitFor([&] { return bench.launcher.current(0).value == "1.41"; }, 2000));
        QVERIFY(QFile::exists(bench.desk.paths.rates));

        // Kept for half a day: the next launcher reads them from the file.
        Calc::setRates({}, QDate());
        Bench again;
        again.desk.paths = bench.desk.paths;
        Catalogs catalogs(&again.desk.platform, bench.desk.paths);
        catalogs.wantRates();
        QVERIFY(Calc::hasRates());
        QVERIFY(!again.platform().used("curl"));

        // Turned off, nothing is fetched and nothing guessed.
        Calc::setRates({}, QDate());
        QFile::remove(bench.desk.paths.rates);
        Config off = bench.desk.config;
        off.exchangeRates = false;
        catalogs.setConfig(off);
        catalogs.wantRates();
        QVERIFY(!again.platform().used("curl"));
        QVERIFY(!Calc::hasRates());
    }

    void aResultIsCalculatedFurtherAndTextIsChangedWithADot() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".6*7");
        QCOMPARE(bench.launcher.current(0).value, QString("42"));
        bench.press(Qt::Key_Tab);
        bench.launcher.type("keep");
        QCOMPARE(bench.launcher.action().id, QString("keep-calculating"));
        bench.press(Qt::Key_Return);
        // Back in Text Mode with the result, to go on from it.
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.text(), QString("42"));
        bench.launcher.setText("42*2");
        QCOMPARE(bench.launcher.current(0).value, QString("84"));

        // A clipboard entry picked from its source is edited with a dot.
        bench.launcher.summon();
        bench.launcher.type("clipboard");
        bench.press(Qt::Key_Right);
        QCOMPARE(bench.launcher.current(0).value, QString("copied earlier"));
        bench.launcher.type(".");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.text(), QString("copied earlier"));

        // With nothing picked, a dot is an empty text as before.
        bench.launcher.summon();
        bench.launcher.type(".");
        QCOMPARE(bench.launcher.text(), QString());
    }

    void windowLayoutsWaitForAFewLettersAndGiveWay() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("ff");
        QCOMPARE(bench.picked(), QString("app:firefox"));
        QVERIFY(!bench.titles().contains("First Fourth"));
        bench.press(Qt::Key_Backspace);
        bench.launcher.type("left half");
        QCOMPARE(bench.picked(), QString("layout:leftHalf"));
        QCOMPARE(bench.launcher.action().id, QString("run"));
    }

    void whatWasChosenForAQueryComesFirstNextTime() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fi");
        const QString first = bench.picked();
        bench.press(Qt::Key_Down);
        const QString second = bench.picked();
        QVERIFY(first != second);
        bench.press(Qt::Key_Return);
        QVERIFY(!bench.launcher.shown());

        bench.launcher.summon();
        bench.launcher.type("fi");
        QCOMPARE(bench.picked(), second);
        // And it is among what is offered before typing.
        bench.launcher.summon();
        QCOMPARE(bench.titles().value(0), bench.catalogs.find(second).title);
    }

    void tabGoesToTheActionAndTypingPicksOne() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes");
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents/notes.md"));
        bench.press(Qt::Key_Tab);
        QCOMPARE(bench.launcher.pane(), 1);
        QVERIFY(bench.titles().contains("Copy Path"));

        bench.launcher.type("path");
        QCOMPARE(bench.launcher.action().id, QString("copy-path"));
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().last("wl-copy").input, bench.desk.path("Documents/notes.md").toUtf8());
        QVERIFY(!bench.launcher.shown());
    }

    void anActionThatNeedsATargetAsksForItFirst() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("open w");
        QCOMPARE(bench.launcher.action().id, QString("open-with"));
        QCOMPARE(bench.pane(2).value("shown").toBool(), true);

        // Return goes on to the target rather than running half a command.
        bench.press(Qt::Key_Return);
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.pane(), 2);
        QVERIFY(bench.platform().started.isEmpty());
        // Only apps are offered there.
        QCOMPARE(bench.titles(), QStringList({"Editor", "Files", "Firefox"}));

        bench.launcher.type("edit");
        QCOMPARE(bench.picked(2), QString("app:editor"));
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "editor.desktop", bench.desk.path("Documents/notes.md")}));
        QVERIFY(!bench.launcher.shown());
    }

    void aTypedTargetIsAskedForBeforeItRuns() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("wikipedia");
        QCOMPARE(bench.picked(), QString("link:Wikipedia"));
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.launcher.pane(), 2);
        QCOMPARE(bench.launcher.mode(), QString("text"));

        bench.press(Qt::Key_Return);
        QVERIFY(bench.launcher.failed());
        QVERIFY(bench.launcher.shown());

        bench.launcher.setText("bonito fish");
        bench.press(Qt::Key_Return);
        QVERIFY(bench.platform().last("xdg-open").arguments.value(0).contains("bonito"));
        QVERIFY(!bench.launcher.shown());
    }

    void whatFindsNothingIsSearchedForOnTheWeb() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("qwzx plover");
        QCOMPARE(bench.picked(), QString("link:DuckDuckGo"));
        QVERIFY(bench.titles().contains("Wikipedia"));
        QCOMPARE(bench.model()->data(bench.model()->index(0, 0), ResultsModel::Subtitle).toString(), QString("Search for “qwzx plover”"));
        // One Return: the text is already there.
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().last("xdg-open").arguments, QStringList({"https://duckduckgo.com/?q=qwzx%20plover"}));
        QVERIFY(!bench.launcher.shown());

        // The search used most comes first next time.
        for (int time = 0; time < 2; ++time) {
            bench.launcher.summon();
            bench.launcher.type("qwzx plover");
            bench.launcher.activate(bench.titles().indexOf("Wikipedia"));
            QVERIFY(bench.platform().last("xdg-open").arguments.value(0).contains("wikipedia"));
        }
        bench.launcher.summon();
        bench.launcher.type("plover qwzx");
        QCOMPARE(bench.picked(), QString("link:Wikipedia"));

        // Tab still lets the text be changed first.
        bench.press(Qt::Key_Tab);
        bench.press(Qt::Key_Tab);
        QCOMPARE(bench.launcher.pane(), 2);
        QCOMPARE(bench.pane(2).value("text").toString(), QString("plover qwzx"));

        // Without Smart Links nothing is offered.
        bench.desk.config.sources["links"] = Config::Off;
        bench.reconfigure();
        bench.launcher.summon();
        bench.launcher.type("qwzx plover");
        QVERIFY(bench.titles().isEmpty());
    }

    void aCommaCollectsSeveralSubjects() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes");
        bench.launcher.type(",");
        QCOMPARE(bench.pane(0).value("count").toInt(), 1);
        QCOMPARE(bench.pane(0).value("query").toString(), QString());
        bench.launcher.type("report");
        QCOMPARE(bench.launcher.subjects().size(), 2);

        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().started.size(), 2);
        QCOMPARE(bench.platform().started[0].arguments, QStringList({bench.desk.path("Documents/notes.md")}));
        QCOMPARE(bench.platform().started[1].arguments, QStringList({bench.desk.path("Documents/report.pdf")}));
    }

    void backspaceOnAnEmptySearchDropsTheLastCollected() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes,");
        QCOMPARE(bench.launcher.subjects().size(), 1);
        bench.press(Qt::Key_Backspace);
        QVERIFY(bench.launcher.subjects().isEmpty());
        QCOMPARE(bench.pane(0).value("count").toInt(), 0);
    }

    void aPeriodStartsTextMode() {
        Bench bench;
        QVERIFY(bench.open());
        QSignalSpy reset(&bench.launcher, &Launcher::textReset);
        bench.launcher.type(".");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QVERIFY(bench.launcher.editing());
        QVERIFY(reset.count() > 0);
        // In Text Mode the letters and the arrows are the editor's.
        QVERIFY(!bench.launcher.key(Qt::Key_A, 0, "a"));
        QVERIFY(!bench.press(Qt::Key_Left));

        bench.launcher.setText("low tide");
        QCOMPARE(bench.launcher.current(0).kind, Item::Text);
        QCOMPARE(bench.launcher.action().id, QString("copy"));
        // One reading of the text needs no list.
        QVERIFY(!bench.launcher.listShown());
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().last("wl-copy").input, QByteArray("low tide"));
    }

    void textThatIsASumShowsWhatItComesTo() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".");
        bench.launcher.setText("6 * 7");
        QCOMPARE(bench.launcher.current(0).kind, Item::Number);
        QCOMPARE(bench.launcher.current(0).value, QString("42"));
        QCOMPARE(bench.pane(0).value("result").toString(), QString("42"));
        // The text itself is still there to pick instead.
        QVERIFY(bench.launcher.listShown());
        QVERIFY(bench.press(Qt::Key_Down));
        QCOMPARE(bench.launcher.current(0).kind, Item::Text);
        QCOMPARE(bench.pane(0).value("result").toString(), QString());
    }

    void textThatIsAnAddressOrAPathIsReadAsOne() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".");
        bench.launcher.setText("https://example.com/tides");
        QCOMPARE(bench.launcher.current(0).kind, Item::Url);
        QCOMPARE(bench.launcher.action().id, QString("open"));

        bench.launcher.setText(bench.desk.path("Documents/notes.md"));
        QCOMPARE(bench.launcher.current(0).kind, Item::File);

        // A bare name with a dot may as well be a file name: text first.
        bench.launcher.setText("example.com");
        QCOMPARE(bench.launcher.current(0).kind, Item::Text);
        bench.press(Qt::Key_Down);
        QCOMPARE(bench.launcher.current(0).kind, Item::Url);
        QCOMPARE(bench.launcher.current(0).value, QString("https://example.com"));
    }

    void aNumberFollowedByAnOperatorIsASum() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("7");
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
        bench.launcher.type("*");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.text(), QString("7*"));
        bench.launcher.type("6");
        QCOMPARE(bench.launcher.current(0).value, QString("42"));
    }

    void whatFindsNothingAndStartsWithADigitIsWorkedOut() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("5 km in m");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.current(0).value, QString("5000"));
    }

    void aSearchWithoutResultsCanTurnIntoText() {
        Bench bench;
        // Without Smart Links to offer a search, nothing is nothing.
        bench.desk.config.sources["links"] = Config::Off;
        bench.reconfigure();
        QVERIFY(bench.open());
        bench.launcher.type("zzqx");
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
        QVERIFY(bench.launcher.subjects().isEmpty());
        QCOMPARE(bench.pane(0).value("placeholder").toString(), QString("No matches"));

        // Text Mode, asked for, wins over the searches.
        bench.desk.config.sources.remove("links");
        bench.desk.config.textWhenNoResults = true;
        bench.reconfigure();
        bench.launcher.summon();
        bench.launcher.type("zzqx");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.text(), QString("zzqx"));
    }

    void anApostropheEditsThePickedItemAsText() {
        Bench bench;
        QVERIFY(bench.open());
        bench.press(Qt::Key_Down);
        QCOMPARE(bench.picked(), QString("catalog:applications"));
        bench.launcher.type("'");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.text(), QString("Applications"));
        QCOMPARE(bench.launcher.current(0).kind, Item::Text);
    }

    void escapeLeavesTextModeBeforeItHides() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".");
        bench.launcher.setText("draft");
        bench.press(Qt::Key_Escape);
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
        QVERIFY(bench.launcher.shown());
        bench.press(Qt::Key_Escape);
        QVERIFY(!bench.launcher.shown());
    }

    void backspaceOnEmptyTextLeavesTextMode() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".");
        bench.launcher.setText("x");
        // With text left, deleting is the editor's.
        QVERIFY(!bench.press(Qt::Key_Backspace));
        bench.launcher.setText("");
        QVERIFY(bench.press(Qt::Key_Backspace));
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
    }

    void rightGoesIntoAFolderAndLeftComesBack() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("docu");
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents"));
        bench.press(Qt::Key_Right);
        QCOMPARE(bench.launcher.crumbs(), QString("~/Documents"));
        // Folders first, then the files.
        QCOMPARE(bench.titles(), QStringList({"Recipes", "notes.md", "report.pdf"}));

        // Typing looks only through what is in here.
        bench.launcher.type("repo");
        QCOMPARE(bench.titles(), QStringList({"report.pdf"}));
        // In here Backspace takes a letter; the search it came from is kept.
        bench.press(Qt::Key_Backspace);
        QCOMPARE(bench.pane(0).value("query").toString(), QString("rep"));
        bench.press(Qt::Key_Backspace, Qt::ControlModifier);
        QCOMPARE(bench.titles().size(), 3);

        bench.press(Qt::Key_Left);
        QCOMPARE(bench.launcher.crumbs(), QString());
        QCOMPARE(bench.pane(0).value("query").toString(), QString("docu"));
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents"));
    }

    void leftFromAFileGoesUpToItsFolder() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("soup");
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents/Recipes/soup.md"));
        bench.press(Qt::Key_Left);
        QCOMPARE(bench.launcher.crumbs(), QString("~/Documents/Recipes"));
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents/Recipes/soup.md"));
        // And further up, with the folder just left still picked.
        bench.press(Qt::Key_Left);
        QCOMPARE(bench.launcher.crumbs(), QString("~/Documents"));
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Documents/Recipes"));
    }

    void aSourceIsEnteredAndWhatIsInItIsUsed() {
        Bench bench;
        QVERIFY(bench.open());
        // Emoji are not in the search by default, only their source is.
        bench.launcher.type("fish");
        QVERIFY(!bench.titles().contains("fish"));
        bench.launcher.summon();
        bench.launcher.type("emoji");
        QCOMPARE(bench.picked(), QString("catalog:emoji"));
        QCOMPARE(bench.launcher.action().id, QString("browse"));
        bench.press(Qt::Key_Return);
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.crumbs(), QString("Emoji"));
        QCOMPARE(bench.titles(), QStringList({"fish", "water wave"}));

        bench.launcher.type("wave");
        QCOMPARE(bench.picked(), QString("emoji:🌊"));
        QCOMPARE(bench.launcher.action().id, QString("paste"));
        bench.press(Qt::Key_Return);
        QVERIFY(!bench.launcher.shown());
        QCOMPARE(bench.platform().last("wl-copy").input, QByteArray("🌊"));
        bench.platform().flush();
        QVERIFY(bench.platform().used("wtype"));
    }

    void backspaceClearsTheSearchOrTakesOneLetter() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fire");
        bench.press(Qt::Key_Backspace);
        QCOMPARE(bench.pane(0).value("query").toString(), QString());
        QCOMPARE(bench.launcher.index(), -1);

        bench.desk.config.backspace = "delete";
        bench.reconfigure();
        bench.launcher.type("fire");
        bench.press(Qt::Key_Backspace);
        QCOMPARE(bench.pane(0).value("query").toString(), QString("fir"));
        // Ctrl+Backspace takes the lot either way.
        bench.press(Qt::Key_Backspace, Qt::ControlModifier);
        QCOMPARE(bench.pane(0).value("query").toString(), QString());
    }

    void aPauseInTypingStartsANewSearch() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fi");
        bench.now += 1000;
        bench.launcher.type("r");
        QCOMPARE(bench.pane(0).value("query").toString(), QString("fir"));
        bench.now += 3000;
        bench.launcher.type("no");
        QCOMPARE(bench.pane(0).value("query").toString(), QString("no"));

        // Zero turns the timeout off.
        bench.desk.config.typingTimeout = 0;
        bench.reconfigure();
        bench.launcher.summon();
        bench.launcher.type("fi");
        bench.now += 60000;
        bench.launcher.type("r");
        QCOMPARE(bench.pane(0).value("query").toString(), QString("fir"));
    }

    void theListCanWaitUntilTypingPauses() {
        Bench bench;
        bench.desk.config.resultsDelay = 30;
        bench.reconfigure();
        QVERIFY(bench.open());
        bench.launcher.type("fi");
        // The slot already shows the best fit; the list holds back.
        QCOMPARE(bench.picked(), QString("app:files"));
        QVERIFY(!bench.launcher.listShown());
        // Down asks for it at once, without moving off the first row.
        bench.press(Qt::Key_Down);
        QVERIFY(bench.launcher.listShown());
        QCOMPARE(bench.launcher.index(), 0);
    }

    void comboModeRunsACommandByItsKey() {
        Bench bench;
        Config::Binding lock;
        lock.key = "l";
        lock.label = "Lock";
        lock.command = "omarchy-system-lock";
        Config::Binding group;
        group.key = "o";
        group.label = "Omarchy";
        group.bindings = {lock};
        Config::Binding search;
        search.key = "s";
        search.label = "Find Firefox";
        search.search = "fire";
        bench.desk.config.combo = {group, search};
        bench.reconfigure();
        QVERIFY(bench.open());

        bench.press(Qt::Key_4, Qt::ControlModifier);
        QCOMPARE(bench.launcher.mode(), QString("combo"));
        QCOMPARE(bench.titles(), QStringList({"Omarchy", "Find Firefox"}));
        QCOMPARE(bench.model()->data(bench.model()->index(0, 0), ResultsModel::Badge).toString(), QString("o"));

        // A key nothing is on is said, and nothing runs.
        bench.launcher.type("z");
        QVERIFY(bench.launcher.failed());
        QVERIFY(bench.launcher.status().contains("z"));

        bench.launcher.type("o");
        QCOMPARE(bench.launcher.crumbs(), QString("Omarchy"));
        QCOMPARE(bench.titles(), QStringList({"Lock"}));
        // Escape goes back up before it closes.
        bench.press(Qt::Key_Escape);
        QCOMPARE(bench.titles().size(), 2);
        QVERIFY(bench.launcher.shown());

        bench.launcher.type("ol");
        QCOMPARE(bench.platform().last("bash").arguments, QStringList({"-c", "omarchy-system-lock"}));
        QVERIFY(!bench.launcher.shown());

        // A binding can also hand over to a search.
        bench.launcher.summon();
        bench.launcher.setMode("combo");
        bench.launcher.type("s");
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
        QCOMPARE(bench.picked(), QString("app:firefox"));
    }

    void comboBindingsCanNameItemsAndNeedNoLearning() {
        Bench bench;
        Config::Binding home;
        home.key = "n";
        home.label = "Notes";
        home.item = "file:" + bench.desk.path("Documents/notes.md");
        Config::Binding with;
        with.key = "w";
        with.label = "Notes with…";
        with.item = home.item;
        with.action = "open-with";
        bench.desk.config.combo = {home, with};
        bench.reconfigure();
        QVERIFY(bench.open());

        bench.launcher.setMode("combo");
        bench.launcher.type("n");
        QCOMPARE(bench.platform().last("xdg-open").arguments, QStringList({bench.desk.path("Documents/notes.md")}));
        QVERIFY(bench.learning.favorites(5).isEmpty());

        // One that needs a target is laid out for the target to be picked.
        bench.launcher.summon();
        bench.launcher.setMode("combo");
        bench.launcher.type("w");
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
        QCOMPARE(bench.launcher.pane(), 2);
        QCOMPARE(bench.launcher.action().id, QString("open-with"));
    }

    void anAliasNamesItsItemOutright() {
        Bench bench;
        bench.desk.config.aliases["ff"] = "app:editor";
        bench.reconfigure();
        QVERIFY(bench.open());
        bench.launcher.type("ff");
        QCOMPARE(bench.picked(), QString("app:editor"));
        // Firefox still fits the letters and comes after.
        QVERIFY(bench.titles().contains("Firefox"));
    }

    void aProgramThatIsMissingIsSaidAndTheLauncherStays() {
        Bench bench;
        bench.platform().missing << "uwsm-app";
        QVERIFY(bench.open());
        bench.launcher.type("fire");
        bench.press(Qt::Key_Return);
        QVERIFY(bench.launcher.shown());
        QVERIFY(bench.launcher.failed());
        QVERIFY(bench.launcher.status().contains("uwsm-app"));
        // Nothing is learned from what didn't happen.
        QVERIFY(bench.learning.favorites(5).isEmpty());
        // The next key clears the message.
        bench.press(Qt::Key_Down);
        QVERIFY(!bench.launcher.failed());
    }

    void whatIsWrongWithTheConfigurationStaysInView() {
        Bench bench;
        bench.launcher.setConfig(bench.desk.config, "config.toml: line 3: navigation should be one of arrows, emacs, vim");
        QVERIFY(bench.open());
        QVERIFY(bench.launcher.failed());
        QVERIFY(bench.launcher.status().contains("line 3"));
        bench.launcher.type("fire");
        QVERIFY(bench.launcher.status().contains("line 3"));
        bench.reconfigure();
        QVERIFY(!bench.launcher.failed());
    }

    void theActionLastUsedOnAnItemIsWhatReturnDoesNext() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("path");
        bench.press(Qt::Key_Return);

        bench.launcher.summon();
        bench.launcher.type("notes");
        QCOMPARE(bench.launcher.action().id, QString("copy-path"));
        // Other files keep their own usual action.
        bench.launcher.summon();
        bench.launcher.type("report");
        QCOMPARE(bench.launcher.action().id, QString("open"));
    }

    void anActionThatLosesSomethingNeverBecomesTheUsualOne() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("report");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("trash");
        QCOMPARE(bench.launcher.action().id, QString("trash"));
        bench.press(Qt::Key_Return);
        QVERIFY(bench.platform().used("gio"));

        bench.launcher.summon();
        bench.launcher.type("report");
        QCOMPARE(bench.launcher.action().id, QString("open"));
    }

    void theLastActionIsRepeatedOnANewSubject() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("report");
        bench.press(Qt::Key_Period, Qt::AltModifier);
        QVERIFY(bench.launcher.failed()); // nothing to repeat yet
        bench.launcher.summon();

        bench.launcher.type("notes");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("open w");
        bench.press(Qt::Key_Return);
        bench.launcher.type("edit");
        bench.press(Qt::Key_Return);

        bench.launcher.summon();
        bench.launcher.type("report");
        bench.press(Qt::Key_Period, Qt::AltModifier);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "editor.desktop", bench.desk.path("Documents/report.pdf")}));

        // It is said when the action doesn't fit what is picked now.
        bench.launcher.summon();
        bench.launcher.type("fire");
        bench.press(Qt::Key_Period, Qt::AltModifier);
        QVERIFY(bench.launcher.failed());
        QVERIFY(bench.launcher.shown());
    }

    void theSelectionAndTheClipboardCanBeTakenAsTheSubject() {
        Bench bench;
        bench.platform().answers["wl-paste"] = {0, "selected words", QByteArray()};
        QVERIFY(bench.open());
        bench.press(Qt::Key_G, Qt::ControlModifier);
        QCOMPARE(bench.platform().last("wl-paste").arguments, QStringList({"--primary", "--no-newline"}));
        QCOMPARE(bench.launcher.current(0).value, QString("selected words"));
        QCOMPARE(bench.launcher.action().id, QString("copy"));
        // It is in the slot; a list of one would only repeat it.
        QVERIFY(!bench.launcher.listShown());

        bench.press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(bench.platform().last("wl-paste").arguments, QStringList({"--no-newline"}));
        // Typing starts a search again.
        bench.launcher.type("fire");
        QCOMPARE(bench.picked(), QString("app:firefox"));
    }

    void controlCCopiesWhatIsPicked() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("notes");
        bench.press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(bench.platform().last("wl-copy").arguments, QStringList({"--type", "text/uri-list"}));
    }

    void largeTypeFillsTheWindowUntilAnyKey() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".");
        bench.launcher.setText("gate B14");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("large");
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.launcher.largeType(), QString("gate B14"));
        QVERIFY(bench.launcher.shown());
        bench.launcher.key(Qt::Key_A, 0, "a");
        QVERIFY(!bench.launcher.shown());
        QCOMPARE(bench.launcher.largeType(), QString());
    }

    void changedTextStaysToGoOnWith() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(".");
        bench.launcher.setText("low tide");
        bench.press(Qt::Key_Tab);
        bench.launcher.type("upper");
        bench.press(Qt::Key_Return);
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.pane(), 0);
        QCOMPARE(bench.launcher.current(0).value, QString("LOW TIDE"));
        QCOMPARE(bench.launcher.mode(), QString("fuzzy"));
    }

    void emacsAndVimKeysMoveTheSelection() {
        Bench bench;
        bench.desk.config.navigation = "vim";
        bench.reconfigure();
        QVERIFY(bench.open());
        bench.launcher.type("fi");
        bench.press(Qt::Key_J, Qt::ControlModifier);
        QCOMPARE(bench.launcher.index(), 1);
        bench.press(Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(bench.launcher.index(), 0);
        QCOMPARE(bench.launcher.pane(), 0);

        bench.desk.config.navigation = "emacs";
        bench.reconfigure();
        bench.press(Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(bench.launcher.index(), 1);
        // With the arrows free again, Ctrl+K goes to the action.
        bench.press(Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(bench.launcher.pane(), 1);
    }

    void spaceCanJumpToTheTargetOrStartText() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fire fox");
        QCOMPARE(bench.pane(0).value("query").toString(), QString("fire fox"));

        bench.desk.config.space = "target";
        bench.reconfigure();
        bench.launcher.summon();
        bench.launcher.type("fire ");
        QCOMPARE(bench.launcher.pane(), 1);

        bench.desk.config.space = "text";
        bench.reconfigure();
        bench.launcher.summon();
        bench.launcher.type("fire ");
        QCOMPARE(bench.launcher.mode(), QString("text"));
        QCOMPARE(bench.launcher.text(), QString("fire "));
    }

    void aClickOnARowRunsIt() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fi");
        const int row = bench.titles().indexOf("Firefox");
        QVERIFY(row > 0);
        bench.launcher.activate(row);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "firefox.desktop"}));
    }

    void aSourceArrivingLateKeepsWhatIsPicked() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("fi");
        bench.press(Qt::Key_Down);
        const QString picked = bench.picked();
        // The window list comes in while the launcher is open.
        bench.platform().answers["hyprctl"] = {0, Desk::firefoxWindow(), QByteArray()};
        bench.catalogs.refresh();
        QVERIFY(bench.titles().contains("Mozilla Firefox"));
        QCOMPARE(bench.picked(), picked);
    }

    void stageLaysOutACommandFromTheCommandLine() {
        Bench bench;
        QVERIFY(QTest::qWaitFor([&] { return !bench.catalogs.items("files").isEmpty(); }, 5000));
        const QString notes = "file:" + bench.desk.path("Documents/notes.md");

        QCOMPARE(bench.launcher.stage(notes), QString());
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.picked(), notes);
        QCOMPARE(bench.launcher.pane(), 0);

        QCOMPARE(bench.launcher.stage(notes, "open-with"), QString());
        QCOMPARE(bench.launcher.action().id, QString("open-with"));
        QCOMPARE(bench.launcher.pane(), 2);

        QCOMPARE(bench.launcher.stage(notes, "open-with", "app:editor"), QString());
        QCOMPARE(bench.picked(2), QString("app:editor"));
        bench.press(Qt::Key_Return);
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "editor.desktop", bench.desk.path("Documents/notes.md")}));

        // A Smart Link's target is the text to send.
        QCOMPARE(bench.launcher.stage("link:Wikipedia", "open-link", "bonito"), QString());
        QCOMPARE(bench.launcher.text(), QString("bonito"));
        QCOMPARE(bench.launcher.mode(), QString("text"));
    }

    void stageSaysWhatItCannotDo() {
        Bench bench;
        QVERIFY(bench.launcher.stage("app:nothing").contains("app:nothing"));
        QVERIFY(bench.launcher.stage("app:firefox", "trash").contains("trash"));
        QVERIFY(bench.launcher.stage("app:firefox", "open", "app:editor").contains("Open"));
        QVERIFY(bench.launcher.stage("app:firefox", "open-file", "app:editor").contains("Editor"));
        QVERIFY(!bench.launcher.shown());
    }

    void runDoesACommandWithoutShowingTheLauncher() {
        Bench bench;
        QCOMPARE(bench.launcher.run("app:firefox"), QString());
        QCOMPARE(bench.platform().last("uwsm-app").arguments, QStringList({"--", "firefox.desktop"}));
        QVERIFY(!bench.launcher.shown());

        QVERIFY(bench.launcher.run("app:firefox", "open-file").contains("target"));
        // Nothing done from the command line is learned as a habit.
        QVERIFY(bench.learning.favorites(5).isEmpty());
    }

    void aResultFromTheCommandLineBringsTheLauncherUp() {
        Bench bench;
        const QString path = bench.desk.script("shout.sh", "# @bonito.output text\n");
        bench.platform().answers[path] = {0, "LOW TIDE\n", QByteArray()};
        bench.catalogs.refresh();
        QCOMPARE(bench.launcher.run("script:" + path, "run-with-input", "low tide"), QString());
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.current(0).value, QString("LOW TIDE"));

        // So does something that went wrong.
        bench.launcher.dismiss();
        bench.platform().answers[path] = {2, QByteArray(), "boom\n"};
        QCOMPARE(bench.launcher.run("script:" + path), QString());
        QVERIFY(bench.launcher.shown());
        QVERIFY(bench.launcher.status().contains("boom"));
    }

    void aScriptSaysWhatItWantsToBeGiven() {
        Bench bench;
        const QString path = bench.desk.script("define.sh", "# @raycast.title Define Word\n"
                                                            "# @raycast.argument1 {\"type\": \"text\", \"placeholder\": \"Word\"}\n");
        bench.catalogs.refresh();
        QVERIFY(bench.open());
        QCOMPARE(bench.launcher.stage("script:" + path, "run-with-input"), QString());
        QCOMPARE(bench.launcher.pane(), 2);
        QCOMPARE(bench.pane(2).value("placeholder").toString(), QString("Word"));
    }

    void bonitosOwnCommandsReachTheWindow() {
        Bench bench;
        QVERIFY(bench.open());
        QSignalSpy help(&bench.launcher, &Launcher::helpRequested);
        QSignalSpy quit(&bench.launcher, &Launcher::quitRequested);
        bench.launcher.type("keyboard shortcuts");
        QCOMPARE(bench.picked(), QString("bonito:shortcuts"));
        bench.press(Qt::Key_Return);
        QCOMPARE(help.count(), 1);
        QVERIFY(bench.launcher.shown());

        bench.launcher.summon();
        bench.launcher.type("quit bonito");
        bench.press(Qt::Key_Return);
        QCOMPARE(quit.count(), 1);
    }

    void aPickedColorComesBackToBeUsed() {
        Bench bench;
        bench.platform().answers["hyprpicker"].output = "#ff8800\n";
        QVERIFY(bench.open());
        bench.launcher.type("color picker");
        QCOMPARE(bench.picked(), QString("bonito:color"));
        bench.press(Qt::Key_Return);
        // Out of the way while the colour is picked, back with it after.
        QVERIFY(!bench.launcher.shown());
        bench.platform().flush();
        QVERIFY(bench.launcher.shown());
        QCOMPARE(bench.launcher.current(0).value, QString("#ff8800"));
        QCOMPARE(bench.launcher.current(0).icon, QString("color:#ff8800"));

        // The calculator shows the colour it converted.
        bench.launcher.summon();
        bench.launcher.type(".#ff8800 to rgb");
        QCOMPARE(bench.launcher.current(0).value, QString("rgb(255, 136, 0)"));
        QCOMPARE(bench.launcher.current(0).icon, QString("color:#ff8800"));
    }

    void toggleShowsAndHidesAndStartsClean() {
        Bench bench;
        QVERIFY(bench.open());
        QSignalSpy shown(&bench.launcher, &Launcher::shownChanged);
        bench.launcher.type("fire");
        bench.launcher.toggle();
        QVERIFY(!bench.launcher.shown());
        QCOMPARE(bench.model()->rowCount(), 0);
        bench.launcher.toggle();
        QVERIFY(bench.launcher.shown());
        QCOMPARE(shown.count(), 2);
        QCOMPARE(bench.pane(0).value("query").toString(), QString());
        QVERIFY(bench.launcher.subjects().isEmpty());
    }

    // The README's examples: a couple of letters are enough for an action.
    void aFewLettersPickTheActionMeant_data() {
        QTest::addColumn<QString>("subject");
        QTest::addColumn<QString>("letters");
        QTest::addColumn<QString>("action");
        QTest::newRow("open with") << "notes" << "ow" << "open-with";
        QTest::newRow("trash") << "notes" << "tr" << "trash";
        QTest::newRow("move to") << "notes" << "mt" << "move-to";
        QTest::newRow("copy to") << "notes" << "ct" << "copy-to";
        QTest::newRow("copy path") << "notes" << "cp" << "copy-path";
        QTest::newRow("large type") << ".Gate B14" << "lar" << "large-type";
        QTest::newRow("uppercase") << ".Gate B14" << "up" << "upper";
    }

    void aFewLettersPickTheActionMeant() {
        QFETCH(QString, subject);
        QFETCH(QString, letters);
        QFETCH(QString, action);
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type(subject);
        bench.press(Qt::Key_Tab);
        bench.launcher.type(letters);
        QCOMPARE(bench.launcher.action().id, action);
    }

    void lettersFindAnItemAnywhereInItsName() {
        Bench bench;
        QVERIFY(bench.open());
        bench.launcher.type("tkpdf");
        QCOMPARE(bench.picked(), "file:" + bench.desk.path("Downloads/ticket.pdf"));
    }
};

QTEST_GUILESS_MAIN(LauncherTests)
#include "launcher_tests.moc"
