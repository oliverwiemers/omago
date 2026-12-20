#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "actions.h"
#include "config.h"
#include "desk.h"
#include "translator.h"
#include "windowlayout.h"

// What each action asks of the desktop. Nothing here starts a program: the
// platform is the fake one, and the tests read what it was asked to do.
class ActionsTests : public QObject {
    Q_OBJECT

private:
    // A desk with its sources read, and the actions on top of it.
    struct Bench {
        Desk desk;
        Catalogs catalogs;
        Actions actions;

        Bench() : catalogs(&desk.platform, desk.paths), actions(&desk.platform, &catalogs, desk.directory.path() + "/config/config.toml") {
            catalogs.setConfig(desk.config);
        }

        // The fake platform answers at once, so the outcome is there on return.
        Outcome perform(const QString &id, const QList<Item> &subjects, const Item &target = Item()) {
            Outcome outcome;
            outcome.error = "the action never answered";
            actions.perform(actions.byId(id), subjects, target, [&](const Outcome &result) { outcome = result; });
            return outcome;
        }

        QStringList offered(const QList<Item> &subjects) const {
            QStringList ids;
            for (const Action &action : actions.available(subjects))
                ids << action.id;
            return ids;
        }

        Item app(const QString &id) const { return catalogs.find("app:" + id); }
    };

    static Item link(const QString &url) {
        Item item;
        item.kind = Item::Link;
        item.id = "link:Search";
        item.title = "Search";
        item.value = url;
        item.source = "links";
        return item;
    }

    static Item window(const QString &address) {
        Item item;
        item.kind = Item::Window;
        item.id = "window:" + address;
        item.title = "A window";
        item.value = address;
        item.source = "windows";
        return item;
    }

private slots:
    void theFirstActionIsWhatReturnDoes_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("action");
        QTest::newRow("an app is opened") << "app:firefox" << "open";
        QTest::newRow("a file is opened") << "file:Documents/notes.md" << "open";
        QTest::newRow("a folder is opened") << "file:Documents" << "open";
        QTest::newRow("text is copied") << "text:hello" << "copy";
        QTest::newRow("an address is opened") << "url:https://example.com" << "open";
        QTest::newRow("a Smart Link asks for text") << "link:Wikipedia" << "open-link";
        QTest::newRow("an emoji is pasted") << "emoji:🐟" << "paste";
        QTest::newRow("a clipboard entry is pasted") << "clip:0" << "paste";
        QTest::newRow("the selection is resolved") << "meta:selection" << "resolve";
        QTest::newRow("a command is run") << "bonito:rescan" << "run";
        QTest::newRow("a source is entered") << "catalog:emoji" << "browse";
    }

    void theFirstActionIsWhatReturnDoes() {
        QFETCH(QString, id);
        QFETCH(QString, action);
        Bench bench;
        const Item item = id.startsWith("file:") ? bench.desk.file(id.mid(5)) : bench.catalogs.find(id);
        QVERIFY2(item.isValid(), qPrintable(id));
        QCOMPARE(bench.offered({item}).value(0), action);
    }

    void aWindowIsSwitchedToAndCanBeClosed() {
        Bench bench;
        const QStringList offered = bench.offered({window("0xabc")});
        QCOMPARE(offered.mid(0, 3), QStringList({"focus", "close", "to-workspace"}));
        // Then every window layout.
        QCOMPARE(offered.size(), 3 + WindowLayout::commands().size());
        QVERIFY(offered.contains("layout:leftHalf"));
    }

    void aScriptThatNeedsInputOnlyRunsWithIt() {
        Bench bench;
        const Item plain = Sources::script(bench.desk.script("plain.sh", ""));
        const Item needy = Sources::script(bench.desk.script("needy.sh", "# @bonito.input arguments-required\n"));
        const Item silent = Sources::script(bench.desk.script("silent.sh", "# @bonito.input none\n"));
        QCOMPARE(bench.offered({plain}).mid(0, 2), QStringList({"run", "run-with-input"}));
        QCOMPARE(bench.offered({needy}).value(0), QString("run-with-input"));
        QVERIFY(!bench.offered({silent}).contains("run-with-input"));
    }

    void severalSubjectsAreOfferedWhatFitsThemAll() {
        Bench bench;
        const QStringList both = bench.offered({bench.desk.file("Documents/notes.md"), bench.app("firefox")});
        QVERIFY(both.contains("open"));
        QVERIFY(both.contains("copy-id"));
        // Only files can be handed to an app, and only an app has a new window.
        QVERIFY(!both.contains("open-with"));
        QVERIFY(!both.contains("open-new"));
        QVERIFY(bench.offered({}).isEmpty());
    }

    void anActionSaysWhatItsTargetMayBe() {
        Bench bench;
        QCOMPARE(bench.actions.byId("open").target, Action::None);
        QCOMPARE(bench.actions.byId("open-link").target, Action::TextInput);
        QCOMPARE(bench.actions.byId("open-with").target, Action::ItemTarget);
        QCOMPARE(bench.actions.byId("open-with").accepts, QList<Item::Kind>({Item::App}));
        QCOMPARE(bench.actions.byId("move-to").accepts, QList<Item::Kind>({Item::Folder}));
        QVERIFY(!bench.actions.byId("no-such-action").isValid());
    }

    void aSmartLinkTakesTheTextPercentEncoded() {
        QCOMPARE(Actions::filled("https://example.com/?q={{input}}", "fish & chips"), QString("https://example.com/?q=fish%20%26%20chips"));
        QCOMPARE(Actions::filled("https://example.com/?q={{input|plusify}}", "fish & chips"),
                 QString("https://example.com/?q=fish+%26+chips"));
        QCOMPARE(Actions::filled("https://example.com/{{clipboard}}/{{input}}", "a", "b c"), QString("https://example.com/b%20c/a"));
        QCOMPARE(Actions::filled("https://example.com/", "unused"), QString("https://example.com/"));
    }

    void textChangesCase() {
        QCOMPARE(Actions::transformed("upper", "low tide"), QString("LOW TIDE"));
        QCOMPARE(Actions::transformed("lower", "Low TIDE"), QString("low tide"));
        QCOMPARE(Actions::transformed("title-case", "low TIDE at the harbour's edge"), QString("Low Tide At The Harbour's Edge"));
        QCOMPARE(Actions::transformed("alternating", "low tide"), QString("lOw TiDe"));
    }

    void textIsEncodedDecodedAndTidied() {
        QCOMPARE(Actions::transformed("slug", "  Café au Lait: the Recipe!  "), QString("cafe-au-lait-the-recipe"));
        QCOMPARE(Actions::transformed("trim", "  tide \n"), QString("tide"));
        QCOMPARE(Actions::transformed("url-encode", "fish & chips"), QString("fish%20%26%20chips"));
        QCOMPARE(Actions::transformed("url-decode", "fish%20%26%20chips"), QString("fish & chips"));
        QCOMPARE(Actions::transformed("base64-encode", "low tide"), QString("bG93IHRpZGU="));
        QCOMPARE(Actions::transformed("base64-decode", "bG93IHRpZGU="), QString("low tide"));
        QCOMPARE(Actions::transformed("sha256", "tide"), QString("8a28929ac7f9a17e97a421ac2cd63ac73568ebe87bc0cee641a193d91c761577"));
        QCOMPARE(Actions::transformed("sha256", ""), QString("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
        QCOMPARE(Actions::transformed("json", "{\"b\":[1,2],\"a\":\"x\"}"),
                 QString("{\n    \"a\": \"x\",\n    \"b\": [\n        1,\n        2\n    ]\n}"));
        // The counts take their plural forms from the catalog, English here.
        QTemporaryDir language;
        Translator translator(language.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        QCOMPARE(Actions::transformed("count", "low tide\nat dawn"), QString("4 words · 16 characters · 2 lines"));
        QCOMPARE(Actions::transformed("count", "tide"), QString("1 word · 4 characters · 1 line"));
        QCoreApplication::removeTranslator(&translator);
    }

    void codingsAreOfferedOnlyWhereTheyFit() {
        Bench bench;
        const QStringList plain = bench.offered({Item::text("low tide")});
        QVERIFY(plain.contains("slug"));
        QVERIFY(plain.contains("base64-encode"));
        QVERIFY(plain.contains("url-encode"));
        QVERIFY(!plain.contains("json"));
        QVERIFY(!plain.contains("url-decode"));
        QVERIFY(!plain.contains("trim"));
        // A word that happens to be valid Base64 but decodes to bytes isn't offered for decoding.
        QVERIFY(!bench.offered({Item::text("cafe")}).contains("base64-decode"));
        QVERIFY(bench.offered({Item::text("bG93IHRpZGU=")}).contains("base64-decode"));
        QVERIFY(bench.offered({Item::text("{\"a\": 1}")}).contains("json"));
        QVERIFY(!bench.offered({Item::text("{not json")}).contains("json"));
        QVERIFY(bench.offered({Item::text("a%20b")}).contains("url-decode"));
        QVERIFY(bench.offered({Item::text(" padded ")}).contains("trim"));
        // Copying stays the first thing text offers.
        QCOMPARE(plain.value(0), QString("copy"));
    }

    void aCodingHandsBackItsResult() {
        Bench bench;
        const Outcome slug = bench.perform("slug", {Item::text("Low Tide")});
        QCOMPARE(slug.subjects.size(), 1);
        QCOMPARE(slug.subjects[0].value, QString("low-tide"));
        QVERIFY(bench.desk.platform.started.isEmpty());
    }

    void aThemeIsAppliedByOmarchy() {
        Bench bench;
        Item theme;
        theme.kind = Item::Theme;
        theme.id = "theme:tokyo-night";
        theme.value = "tokyo-night";
        QCOMPARE(bench.offered({theme}).value(0), QString("apply-theme"));
        QVERIFY(bench.perform("apply-theme", {theme}).error.isEmpty());
        QCOMPARE(bench.desk.platform.started.constLast().program, QString("omarchy"));
        QCOMPARE(bench.desk.platform.started.constLast().arguments, QStringList({"theme", "set", "tokyo-night"}));
    }

    // What `bash` answers for the window and the desktop around it.
    static QByteArray desktopState(const QByteArray &window) {
        return R"({"window":)" + window + R"(,"monitors":[{"id":0,"x":0,"y":0,"width":2560,"height":1440,"scale":1,"transform":0,)"
               R"("reserved":[0,40,0,0],"focused":true}],"gapsOut":{"css":"10 10 10 10"},"gapsIn":{"css":"5 5 5 5"},)"
               R"("border":{"int":2},"barsEnabled":null,"barHeight":null,"barTag":null})";
    }

    void aLayoutPlacesTheWindowBehindTheLauncher() {
        Bench bench;
        bench.desk.platform.answers["bash"].output = desktopState(
            R"({"address":"0xabc","at":[100,140],"size":[800,600],"floating":true,"fullscreen":0,"monitor":0})");
        Item layout = Sources::layouts().value(8);
        QCOMPARE(layout.id, QString("layout:leftHalf"));
        QCOMPARE(bench.offered({layout}).value(0), QString("run"));
        const Outcome outcome = bench.perform("run", {layout});
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        // The active window was asked for, not a list of them.
        QCOMPARE(bench.desk.platform.last("bash").arguments.value(3), QString());
        // Then the dispatches went out, Lua first, each with its classic form.
        const auto placed = bench.desk.platform.started.constLast();
        QCOMPARE(placed.program, QString("bash"));
        QCOMPARE(placed.arguments.value(2), QString("bonito-window"));
        // Inside the screen gap of 10, less the border of 2: x 12, y 52.
        QCOMPARE(placed.arguments.mid(3, 3),
                 QStringList({"hl.dsp.window.resize({ x = 1261, y = 1376, window = \"address:0xabc\" })", "resizewindowpixel",
                              "exact 1261 1376,address:0xabc"}));
        QCOMPARE(placed.arguments.value(6), QString("hl.dsp.window.move({ x = 12, y = 52, window = \"address:0xabc\" })"));

        // Restore takes it back, which only Bonito's memory of it knows.
        bench.desk.platform.answers["bash"].output = desktopState(
            R"({"address":"0xabc","at":[12,52],"size":[1261,1376],"floating":true,"fullscreen":0,"monitor":0})");
        QVERIFY(bench.perform("run", {Sources::layouts().value(7)}).error.isEmpty());
        QCOMPARE(bench.desk.platform.started.constLast().arguments.value(3),
                 QString("hl.dsp.window.resize({ x = 800, y = 600, window = \"address:0xabc\" })"));
        QCOMPARE(bench.perform("run", {Sources::layouts().value(7)}).error, QString("Bonito hasn't moved this window"));
    }

    void aWindowFromTheListIsPlacedAndFocused() {
        Bench bench;
        bench.desk.platform.answers["bash"].output = desktopState(
            R"([{"address":"0xdef","at":[0,0],"size":[10,10],"floating":true,"fullscreen":0,"monitor":0},)"
            R"({"address":"0xabc","at":[100,140],"size":[800,600],"floating":false,"fullscreen":0,"monitor":0}])");
        const Outcome outcome = bench.perform("layout:maximize", {window("0xabc")});
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        QCOMPARE(bench.desk.platform.last("bash").arguments.value(3), QString("0xabc"));
        const QStringList dispatched = bench.desk.platform.started.constLast().arguments;
        QCOMPARE(dispatched.value(3), QString("hl.dsp.window.float({ action = \"on\", window = \"address:0xabc\" })"));
        bench.desk.platform.flush();
        QVERIFY(bench.desk.platform.last("hyprctl").arguments.join(' ').contains("address:0xabc"));
    }

    void aWindowMovesToAWorkspaceOfItsMonitor() {
        Bench bench;
        bench.desk.platform.answers["bash"].output =
            R"({"window":[{"address":"0xabc","at":[100,140],"size":[800,600],"floating":false,"fullscreen":0,"monitor":1}],)"
            R"("monitors":[{"id":0,"name":"DP-1","x":1920,"y":0,"width":2560,"height":1440,"scale":1,"reserved":[0,26,0,0]},)"
            R"({"id":1,"name":"DP-2","x":0,"y":360,"width":1920,"height":1080,"scale":1,"reserved":[0,26,0,0]}],)"
            R"("gapsOut":null,"gapsIn":null,"border":null,"barsEnabled":null,"barHeight":null,"barTag":null})";
        QVERIFY(Support::write(bench.desk.directory.path() + "/workspaces", "0\tDP-1\tDell\n1\tDP-2\tLG\n"));

        const Outcome outcome = bench.perform("to-workspace", {window("0xabc")}, Item::text(" 3 "));
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        // The third of DP-2's own, as Omarchy's bar shows it.
        QCOMPARE(bench.desk.platform.started.constLast().arguments.mid(3, 3),
                 QStringList({"hl.dsp.window.move({ workspace = \"13\", window = \"address:0xabc\" })", "movetoworkspace",
                              "13,address:0xabc"}));

        for (const char *wrong : {"0", "11", "three", ""})
            QCOMPARE(bench.perform("to-workspace", {window("0xabc")}, Item::text(wrong)).error, QString("A workspace is a number from 1 to 10"));
    }

    void aColorIsPickedFromTheScreen() {
        Bench bench;
        Support::FakePlatform &platform = bench.desk.platform;
        platform.answers["hyprpicker"].output = "#FF8800\n";
        Outcome outcome;
        int answers = 0;
        auto pick = [&] {
            answers = 0;
            bench.actions.pickColor([&](const Outcome &result) {
                outcome = result;
                ++answers;
            });
            platform.flush();
        };

        bench.actions.pickColor([&](const Outcome &) { ++answers; });
        // Only once the launcher has had time to leave the screen.
        QVERIFY(!platform.used("hyprpicker"));
        QCOMPARE(answers, 0);
        platform.flush();
        QCOMPARE(answers, 1);

        pick();
        QCOMPARE(answers, 1);
        QCOMPARE(platform.last("hyprpicker").arguments, QStringList({"--format=hex", "--no-fancy", "--quiet"}));
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        QCOMPARE(outcome.subjects.size(), 1);
        QCOMPARE(outcome.subjects[0].value, QString("#ff8800"));
        QCOMPARE(outcome.subjects[0].icon, QString("color:#ff8800"));
        QCOMPARE(outcome.subjects[0].kind, Item::Text);

        // Escape in hyprpicker picks nothing, and nothing is said.
        platform.answers["hyprpicker"] = {1, QByteArray(), QByteArray()};
        pick();
        QVERIFY(outcome.error.isEmpty());
        QVERIFY(outcome.subjects.isEmpty());

        platform.missing << "hyprpicker";
        pick();
        QCOMPARE(outcome.error, QString("hyprpicker could not be started"));
    }

    void withoutAWindowALayoutSaysSo() {
        Bench bench;
        bench.desk.platform.answers["bash"].output = desktopState("null");
        QCOMPARE(bench.perform("run", {Sources::layouts().value(0)}).error, QString("There is no window to place"));
        bench.desk.platform.missing << "bash";
        QCOMPARE(bench.perform("run", {Sources::layouts().value(0)}).error, QString("bash could not be started"));
    }

    void openStartsAnAppInItsOwnScope() {
        Bench bench;
        const Outcome outcome = bench.perform("open", {bench.app("firefox")});
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        QCOMPARE(bench.desk.platform.last("uwsm-app").arguments, QStringList({"--", "firefox.desktop"}));
    }

    void openSwitchesToAnAppThatIsAlreadyOpen() {
        Bench bench;
        bench.desk.platform.answers["hyprctl"] = {0, Desk::firefoxWindow(), QByteArray()};
        bench.catalogs.refresh();
        const Outcome outcome = bench.perform("open", {bench.app("firefox")});
        QVERIFY(outcome.error.isEmpty());
        // The window is focused once the launcher is off the screen.
        QVERIFY(!bench.desk.platform.used("uwsm-app"));
        bench.desk.platform.flush();
        const Support::FakePlatform::Call focus = bench.desk.platform.last("hyprctl");
        QCOMPARE(focus.arguments.value(0), QString("dispatch"));
        QVERIFY2(focus.arguments.join(' ').contains("address:0xabc"), qPrintable(focus.arguments.join(' ')));
        QVERIFY(!bench.desk.platform.used("uwsm-app"));
    }

    void openNewWindowStartsItEvenWhenItIsOpen() {
        Bench bench;
        bench.desk.platform.answers["hyprctl"] = {0, Desk::firefoxWindow(), QByteArray()};
        bench.catalogs.refresh();
        QVERIFY(bench.perform("open-new", {bench.app("firefox")}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("uwsm-app").arguments, QStringList({"--", "firefox.desktop"}));
    }

    void openHandsFilesAndAddressesToTheirDefaultApp() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("open", {notes, bench.catalogs.find("url:https://example.com")}).error.isEmpty());
        QCOMPARE(bench.desk.platform.started.size(), 2);
        QCOMPARE(bench.desk.platform.started[0].arguments, QStringList({notes.value}));
        QCOMPARE(bench.desk.platform.started[1].arguments, QStringList({"https://example.com"}));
        QCOMPARE(bench.desk.platform.started[1].program, QString("xdg-open"));
    }

    void openWithHandsTheFilesToTheChosenApp() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        const Item report = bench.desk.file("Documents/report.pdf");
        QVERIFY(bench.perform("open-with", {notes, report}, bench.app("editor")).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("uwsm-app").arguments, QStringList({"--", "editor.desktop", notes.value, report.value}));
    }

    void openFileHandsTheChosenFileToTheApp() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("open-file", {bench.app("editor")}, notes).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("uwsm-app").arguments, QStringList({"--", "editor.desktop", notes.value}));
    }

    void aProgramThatIsNotInstalledIsNamed() {
        Bench bench;
        bench.desk.platform.missing << "uwsm-app" << "xdg-open";
        QVERIFY(bench.perform("open", {bench.app("firefox")}).error.contains("uwsm-app"));
        QVERIFY(bench.perform("open", {bench.desk.file("Documents/notes.md")}).error.contains("xdg-open"));
    }

    void copyPutsTextOnTheClipboardWithoutShowingItInTheProcessList() {
        Bench bench;
        QVERIFY(bench.perform("copy", {Item::text("first"), Item::text("second")}).error.isEmpty());
        const Support::FakePlatform::Call copy = bench.desk.platform.last("wl-copy");
        QCOMPARE(copy.input, QByteArray("first\nsecond"));
        QVERIFY(copy.arguments.isEmpty());
    }

    void copiedFilesPasteAsFiles() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("copy", {notes}).error.isEmpty());
        const Support::FakePlatform::Call copy = bench.desk.platform.last("wl-copy");
        QCOMPARE(copy.arguments, QStringList({"--type", "text/uri-list"}));
        QCOMPARE(copy.input, QUrl::fromLocalFile(notes.value).toEncoded());
    }

    void copyPathCopiesThePathAsText() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("copy-path", {notes}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("wl-copy").input, notes.value.toUtf8());
        QVERIFY(bench.desk.platform.last("wl-copy").arguments.isEmpty());
    }

    void pasteCopiesAndThenPressesShiftInsertInTheWindowBehind() {
        Bench bench;
        QVERIFY(bench.perform("paste", {bench.catalogs.find("emoji:🐟")}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("wl-copy").input, QByteArray("🐟"));
        // Not before the launcher has left the screen.
        QVERIFY(!bench.desk.platform.used("wtype"));
        bench.desk.platform.flush();
        QCOMPARE(bench.desk.platform.last("wtype").arguments, QStringList({"-M", "shift", "-k", "Insert", "-m", "shift"}));
    }

    void anImageFromTheClipboardHistoryIsCopiedAsAnImage() {
        Bench bench;
        Item picture = bench.desk.file("Documents/report.pdf");
        picture.extra["mime"] = "image/png";
        picture.source = "clipboard";
        QCOMPARE(bench.offered({picture}).value(0), QString("paste"));
        QVERIFY(bench.perform("copy", {picture}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("wl-copy").arguments, QStringList({"--type", "image/png"}));
        QCOMPARE(bench.desk.platform.last("wl-copy").input, QByteArray("made up\n"));
    }

    void moveToAndCopyToPutTheFilesInTheFolder() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        const Item projects = bench.desk.file("Projects");
        QVERIFY(bench.perform("move-to", {notes}, projects).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("mv").arguments, QStringList({"-n", "--", notes.value, projects.value + "/"}));
        QVERIFY(bench.perform("copy-to", {notes}, projects).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("cp").arguments, QStringList({"-a", "--update=none", "--", notes.value, projects.value + "/"}));
    }

    void movingNeverWritesOverWhatIsThere() {
        Bench bench;
        Support::write(bench.desk.path("Projects/notes.md"), "already here\n");
        const Outcome outcome = bench.perform("move-to", {bench.desk.file("Documents/report.pdf"), bench.desk.file("Documents/notes.md")},
                                              bench.desk.file("Projects"));
        QVERIFY(outcome.error.contains("notes.md"));
        // Not even the file that would have fitted has moved.
        QVERIFY(!bench.desk.platform.used("mv"));
    }

    void aMoveThatFailsSaysWhy() {
        Bench bench;
        bench.desk.platform.answers["mv"] = {1, QByteArray(), "mv: some warning\nmv: cannot move: Permission denied\n"};
        const Outcome outcome = bench.perform("move-to", {bench.desk.file("Documents/notes.md")}, bench.desk.file("Projects"));
        QCOMPARE(outcome.error, QString("mv: cannot move: Permission denied"));
    }

    void trashGoesToTheTrashRatherThanAway() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("trash", {notes}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("gio").arguments, QStringList({"trash", "--", notes.value}));
        QVERIFY(QFile::exists(notes.value));

        bench.desk.platform.missing << "gio";
        QVERIFY(bench.perform("trash", {notes}).error.contains("gio"));
    }

    void showInFilesAsksTheFileManagerToSelectThem() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("reveal", {notes}).error.isEmpty());
        const QStringList arguments = bench.desk.platform.last("gdbus").arguments;
        QVERIFY(arguments.contains("org.freedesktop.FileManager1.ShowItems"));
        QVERIFY(arguments.contains("['" + QString::fromLatin1(QUrl::fromLocalFile(notes.value).toEncoded()) + "']"));
    }

    void aTerminalOpensInTheFolder() {
        Bench bench;
        const Item documents = bench.desk.file("Documents");
        QVERIFY(bench.offered({documents}).contains("terminal"));
        QVERIFY(!bench.offered({bench.desk.file("Documents/notes.md")}).contains("terminal"));
        QVERIFY(bench.perform("terminal", {documents}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("omarchy-launch-terminal").arguments, QStringList({"--dir=" + documents.value}));
    }

    void aSmartLinkOpensWithTheTypedText() {
        Bench bench;
        QVERIFY(bench.perform("open-link", {link("https://example.com/?q={{input}}")}, Item::text("low tide")).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("xdg-open").arguments, QStringList({"https://example.com/?q=low%20tide"}));
        // The clipboard is nobody's business unless the link asks for it.
        QVERIFY(!bench.desk.platform.used("wl-paste"));
    }

    void aSmartLinkReadsTheClipboardWhenItAsksForIt() {
        Bench bench;
        bench.desk.platform.answers["wl-paste"] = {0, "from the clipboard", QByteArray()};
        QVERIFY(bench.perform("open-link", {link("https://example.com/{{clipboard}}?q={{input}}")}, Item::text("x")).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("xdg-open").arguments, QStringList({"https://example.com/from%20the%20clipboard?q=x"}));
    }

    void textIsSentToASmartLink() {
        Bench bench;
        QVERIFY(bench.perform("send-to-link", {Item::text("low tide")}, link("https://example.com/?q={{input|plusify}}")).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("xdg-open").arguments, QStringList({"https://example.com/?q=low+tide"}));
    }

    void appendAddsALineToTheFile() {
        Bench bench;
        const Item notes = bench.desk.file("Documents/notes.md");
        QVERIFY(bench.perform("append", {Item::text("buy salt")}, notes).error.isEmpty());
        QCOMPARE(Support::read(notes.value), QByteArray("made up\nbuy salt\n"));

        // A file that doesn't end in a new line gets one before the text.
        Support::write(notes.value, "no new line");
        QVERIFY(bench.perform("append", {Item::text("second")}, notes).error.isEmpty());
        QCOMPARE(Support::read(notes.value), QByteArray("no new line\nsecond\n"));
    }

    void aScriptsTextBecomesTheNextSubject() {
        Bench bench;
        const QString path = bench.desk.script("shout.sh", "# @bonito.output text\n");
        bench.desk.platform.answers[path] = {0, "LOW TIDE\n", QByteArray()};
        const Outcome outcome = bench.perform("run-with-input", {Sources::script(path)}, Item::text("low tide"));
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        QCOMPARE(bench.desk.platform.last(path).arguments, QStringList({"low tide"}));
        QCOMPARE(outcome.subjects.size(), 1);
        QCOMPARE(outcome.subjects[0].kind, Item::Text);
        QCOMPARE(outcome.subjects[0].value, QString("LOW TIDE"));
    }

    void aScriptsFilesBecomeTheNextSubjects() {
        Bench bench;
        const QString path = bench.desk.script("pick.sh", "# @bonito.output files\n");
        const QString notes = bench.desk.path("Documents/notes.md");
        bench.desk.platform.answers[path] = {0, (notes + "\n" + bench.desk.path("Documents") + "\n").toUtf8(), QByteArray()};
        const Outcome outcome = bench.perform("run", {Sources::script(path)});
        QCOMPARE(outcome.subjects.size(), 2);
        QCOMPARE(outcome.subjects[0].kind, Item::File);
        QCOMPARE(outcome.subjects[1].kind, Item::Folder);

        // A path that isn't there is the script's mistake, and is said so.
        bench.desk.platform.answers[path] = {0, (notes + "\n/no/such/file\n").toUtf8(), QByteArray()};
        const Outcome wrong = bench.perform("run", {Sources::script(path)});
        QVERIFY(wrong.error.contains("/no/such/file"));
        QVERIFY(wrong.subjects.isEmpty());
    }

    void aScriptCanTakeItsInputOnStandardInput() {
        Bench bench;
        const QString path = bench.desk.script("count.sh", "# @bonito.input stdin\n");
        QVERIFY(bench.perform("send-to-script", {Item::text("one"), Item::text("two")}, Sources::script(path)).error.isEmpty());
        QCOMPARE(bench.desk.platform.last(path).input, QByteArray("one\ntwo"));
        QVERIFY(bench.desk.platform.last(path).arguments.isEmpty());
    }

    void aScriptThatFailsSaysItsLastLine() {
        Bench bench;
        const QString path = bench.desk.script("broken.sh", "# @bonito.name Broken\n");
        bench.desk.platform.answers[path] = {3, QByteArray(), "first line\nno such thing\n"};
        QCOMPARE(bench.perform("run", {Sources::script(path)}).error, QString("Broken failed: no such thing"));
    }

    void aScriptThatIsNotMarkedExecutableRunsThroughItsInterpreter() {
        Bench bench;
        const QString path = bench.desk.script("plain.sh", "", false);
        QVERIFY(bench.perform("run", {Sources::script(path)}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("/bin/bash").arguments, QStringList({path}));
    }

    void aBackgroundScriptLetsTheLauncherGoAndReportsLater() {
        Bench bench;
        const QString path = bench.desk.script("slow.sh", "# @bonito.name Slow\n# @bonito.mode background\n");
        bench.desk.platform.answers[path] = {1, QByteArray(), "it broke\n"};
        const Outcome outcome = bench.perform("run", {Sources::script(path)});
        // Nothing holds the launcher back, and the failure arrives as a notification.
        QVERIFY(outcome.error.isEmpty());
        QVERIFY(outcome.subjects.isEmpty());
        QCOMPARE(bench.desk.platform.last("notify-send").arguments.mid(2), QStringList({"Slow failed", "it broke"}));
    }

    void theSelectionBecomesTextToGoOnWith() {
        Bench bench;
        bench.desk.platform.answers["wl-paste"] = {0, "selected words", QByteArray()};
        const Outcome outcome = bench.perform("resolve", {bench.catalogs.find("meta:selection")});
        QCOMPARE(bench.desk.platform.last("wl-paste").arguments, QStringList({"--primary", "--no-newline"}));
        QCOMPARE(outcome.subjects.size(), 1);
        QCOMPARE(outcome.subjects[0].value, QString("selected words"));

        const Outcome clipboard = bench.perform("resolve", {bench.catalogs.find("meta:clipboard")});
        QCOMPARE(bench.desk.platform.last("wl-paste").arguments, QStringList({"--no-newline"}));
        QCOMPARE(clipboard.subjects.size(), 1);
    }

    void aSelectedPathIsTheFileItNames() {
        Bench bench;
        const QString notes = bench.desk.path("Documents/notes.md");
        bench.desk.platform.answers["wl-paste"] = {0, notes.toUtf8() + "\n", QByteArray()};
        const Outcome outcome = bench.perform("resolve", {bench.catalogs.find("meta:selection")});
        QCOMPARE(outcome.subjects.size(), 1);
        QCOMPARE(outcome.subjects[0].kind, Item::File);
        QCOMPARE(outcome.subjects[0].value, notes);
    }

    void nothingSelectedIsSaidRatherThanStagedAsNothing() {
        Bench bench;
        bench.desk.platform.answers["wl-paste"] = {1, QByteArray(), "Nothing is copied\n"};
        const Outcome nothing = bench.perform("resolve", {bench.catalogs.find("meta:selection")});
        QVERIFY(!nothing.error.isEmpty());
        QVERIFY(nothing.subjects.isEmpty());

        bench.desk.platform.missing << "wl-paste";
        QVERIFY(bench.perform("resolve", {bench.catalogs.find("meta:clipboard")}).error.contains("wl-paste"));
    }

    void theLastDownloadIsTheNewestFileThere() {
        Bench bench;
        const Outcome outcome = bench.perform("resolve", {bench.catalogs.find("meta:download")});
        QCOMPARE(outcome.subjects.size(), 1);
        QCOMPARE(outcome.subjects[0].title, QString("ticket.pdf"));

        QVERIFY(QFile::remove(bench.desk.path("Downloads/ticket.pdf")));
        QVERIFY(!bench.perform("resolve", {bench.catalogs.find("meta:download")}).error.isEmpty());
    }

    void windowsAreFocusedAndClosedThroughHyprland() {
        Bench bench;
        QVERIFY(bench.perform("focus", {window("0xabc")}).error.isEmpty());
        bench.desk.platform.flush();
        QVERIFY(bench.desk.platform.last("hyprctl").arguments.join(' ').contains("address:0xabc"));

        QVERIFY(bench.perform("close", {window("0xdef")}).error.isEmpty());
        QVERIFY(bench.desk.platform.last("hyprctl").arguments.join(' ').contains("address:0xdef"));
    }

    void largeTypeAndTheCasesHandBackWhatToShow() {
        Bench bench;
        QCOMPARE(bench.perform("large-type", {Item::text("42")}).largeType, QString("42"));
        const Outcome upper = bench.perform("upper", {Item::text("low tide")});
        QCOMPARE(upper.subjects.size(), 1);
        QCOMPARE(upper.subjects[0].value, QString("LOW TIDE"));
        QVERIFY(bench.desk.platform.started.isEmpty());
        // Only what the sources read for themselves ran: the windows, the themes.
        for (const auto &call : bench.desk.platform.ran)
            QVERIFY2(call.program == "hyprctl" || call.program == "omarchy", qPrintable(call.program));
    }

    void commandsRunAsShellAndBonitosOwnAreHandedBack() {
        Bench bench;
        Item command;
        command.kind = Item::Command;
        command.id = "omarchy:system.lock";
        command.value = "omarchy-system-lock";
        QVERIFY(bench.perform("run", {command}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("bash").arguments, QStringList({"-c", "omarchy-system-lock"}));

        QCOMPARE(bench.perform("run", {bench.catalogs.find("bonito:rescan")}).internal, QString("rescan"));
        QCOMPARE(bench.perform("run", {bench.catalogs.find("bonito:shortcuts")}).internal, QString("shortcuts"));
        QCOMPARE(bench.perform("run", {bench.catalogs.find("bonito:quit")}).internal, QString("quit"));
        QCOMPARE(bench.perform("browse", {bench.catalogs.find("catalog:emoji")}).enter, true);
    }

    void openingTheConfigurationWritesAStarterFileOnce() {
        Bench bench;
        const QString path = bench.desk.directory.path() + "/config/config.toml";
        QVERIFY(!QFile::exists(path));
        QVERIFY(bench.perform("run", {bench.catalogs.find("bonito:config")}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("omarchy-launch-editor").arguments, QStringList({path}));

        // The starter is all comments, so it changes nothing until edited.
        QString error;
        Config::parse(Support::read(path), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(!Support::read(path).isEmpty());

        // What the user has written since is left alone.
        Support::write(path, "[settings]\nmax_results = 5\n");
        QVERIFY(bench.perform("run", {bench.catalogs.find("bonito:config")}).error.isEmpty());
        QCOMPARE(Support::read(path), QByteArray("[settings]\nmax_results = 5\n"));
    }

    void copyItemIdGivesWhatAliasesAndTheCommandLineTake() {
        Bench bench;
        QVERIFY(bench.perform("copy-id", {bench.app("firefox"), bench.desk.file("Documents/notes.md")}).error.isEmpty());
        QCOMPARE(bench.desk.platform.last("wl-copy").input, QByteArray("app:firefox\nfile:~/Documents/notes.md"));
    }
};

QTEST_GUILESS_MAIN(ActionsTests)
#include "actions_tests.moc"
