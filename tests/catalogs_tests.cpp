#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "catalogs.h"
#include "config.h"
#include "item.h"
#include "sources.h"
#include "support.h"

namespace {

QStringList ids(const QList<Item> &items) {
    QStringList ids;
    for (const Item &item : items)
        ids << item.id;
    return ids;
}

QStringList titles(const QList<Item> &items) {
    QStringList titles;
    for (const Item &item : items)
        titles << item.title;
    return titles;
}

// The menu comes in the order of its ids, which nothing here is about.
QStringList sorted(QStringList list) {
    list.sort();
    return list;
}

int runs(const Support::FakePlatform &platform, const QString &program) {
    int runs = 0;
    for (const Support::FakePlatform::Call &call : platform.ran)
        runs += call.program == program;
    return runs;
}

// What `hyprctl clients -j` prints, cut down to the fields that are read.
const QByteArray clients = R"JSON([
  {"address":"0x1f1","mapped":true,"workspace":{"id":2,"name":"2"},"class":"firefox","initialClass":"firefox","title":"Omarchy Manual","focusHistoryID":2},
  {"address":"0x1f2","mapped":true,"workspace":{"id":3,"name":"3"},"class":"firefox","initialClass":"firefox","title":"Private Browsing","focusHistoryID":0},
  {"address":"0x1e3","mapped":true,"workspace":{"id":1,"name":"1"},"class":"org.gnome.Nautilus","initialClass":"org.gnome.Nautilus","title":"Downloads","focusHistoryID":1},
  {"address":"0x1d4","mapped":true,"workspace":{"id":1,"name":"1"},"class":"","initialClass":"","title":"Untitled","focusHistoryID":3}
])JSON";

// Everything a Catalogs reads from, laid out in a temp directory of its own,
// with a platform that answers only what a case tells it to.
struct Fixture {
    QTemporaryDir directory;
    Support::FakePlatform platform;
    Catalogs::Paths paths;
    Config config;

    Fixture() {
        if (!directory.isValid())
            qFatal("Could not make a temp directory");

        file("data/applications/firefox.desktop", "[Desktop Entry]\n"
                                                  "Type=Application\n"
                                                  "Name=Firefox\n"
                                                  "Name[de]=Feuerfuchs\n"
                                                  "Icon=firefox\n"
                                                  "Exec=/usr/lib/firefox/firefox %u\n"
                                                  "StartupWMClass=firefox\n");
        file("data/applications/Alacritty.desktop", "[Desktop Entry]\n"
                                                    "Type=Application\n"
                                                    "Name=Alacritty\n"
                                                    "Icon=Alacritty\n"
                                                    "Exec=alacritty\n");
        file("data/applications/org.gnome.Nautilus.desktop", "[Desktop Entry]\n"
                                                             "Type=Application\n"
                                                             "Name=Files\n"
                                                             "Name[de]=Dateien\n"
                                                             "Icon=org.gnome.Nautilus\n"
                                                             "Exec=nautilus --new-window %U\n");
        file("data/applications/btop.desktop", "[Desktop Entry]\nType=Application\nName=btop\nIcon=btop\nExec=btop\n");
        file("omarchy/launcher.hides", "# Tools that only make sense in a terminal\nbtop\n");

        file("omarchy/omarchy-menu.jsonc", R"JSONC({
  // System
  "system": {"icon":"S","label":"System"},
  "system.lock": {"icon":"L","label":"Lock","action":"omarchy-system-lock"},
  "system.suspend": {"icon":"Z","label":"Suspend","when":"can-suspend","action":"systemctl suspend"},
  "system.hibernate": {"icon":"H","label":"Hibernate","when":"can-hibernate","action":"systemctl hibernate"},
})JSONC");
        file("omarchy/i18n/de/menu.json", R"({"system.lock": {"label": "Sperren"}})");
        file("omarchy/emojis.json", R"([{"e": "😀", "k": "grinning face"}, {"e": "🐟", "k": "fish"}])");

        const QString picture = file("state/shot.png", "not really a picture");
        const QJsonArray history{
            QJsonObject{{"type", "text"}, {"text", "copied words"}, {"capturedAt", "2026-12-19 10:00"}},
            QJsonObject{{"type", "image"}, {"path", picture}, {"mime", "image/png"}}};
        file("state/clipboard-history.json", QJsonDocument(history).toJson());

        file("home/notes/todo.txt");
        file("home/notes/projects/plan.md");
        file("home/code/node_modules/left-pad/index.js");
        file("home/.secret");
        file("home/Downloads/older.txt");
        file("home/Downloads/newer.pdf");
        file("scripts/hello.sh", "#!/bin/bash\n# @omago.name Say Hello\necho hello\n");

        paths.dataDirectories = {at("data")};
        paths.hides = at("omarchy/launcher.hides");
        paths.menu = at("omarchy/omarchy-menu.jsonc");
        // Not there until a case writes it, as for a user who has no menu of their own.
        paths.userMenu = at("config/omarchy-menu.jsonc");
        paths.menuTranslations = at("omarchy/i18n");
        paths.emoji = at("omarchy/emojis.json");
        paths.clipboard = at("state/clipboard-history.json");
        paths.downloads = at("home/Downloads");
        paths.themes = {at("themes")};
        paths.themeName = at("state/theme.name");

        config = Config::defaults();
        config.folders = {{at("home"), 3}};
        config.scriptDirectories = {at("scripts")};
        config.links = {{"Wikipedia", "https://en.wikipedia.org/wiki/Special:Search?search={{input}}"}};
        config.items = {{"Blog", "https://blog.example.com"}};
    }

    QString at(const QString &relative) const { return directory.path() + "/" + relative; }

    // Writes a file under the temp directory and gives its path. A fixture
    // that could not be written would let every "is left out" case pass for
    // the wrong reason, so that ends the run.
    QString file(const QString &relative, const QByteArray &contents = QByteArray()) const {
        if (!Support::write(at(relative), contents))
            qFatal("Could not write %s", qPrintable(at(relative)));
        return at(relative);
    }

    // Enough to walk that a file scan takes a moment.
    void plantArchive() const {
        for (int i = 0; i < 600; ++i)
            file(QString("home/archive/%1/%2.txt").arg(i % 20).arg(i));
    }

    bool setModified(const QString &relative, const QDateTime &when) const {
        QFile file(at(relative));
        return file.open(QIODevice::ReadWrite) && file.setFileTime(when, QFileDevice::FileModificationTime);
    }
};

// Counts the calls that reach an object through the event loop, which is how
// a file scan reports back from its thread, whether its answer is kept or not.
class Arrivals : public QObject {
public:
    int count = 0;

    bool eventFilter(QObject *, QEvent *event) override {
        count += event->type() == QEvent::MetaCall;
        return false;
    }
};

} // namespace

class CatalogsTests : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_home;
    QByteArray m_realHome;

private slots:
    void initTestCase() {
        // Config's defaults name folders under "~". Every case sets its own,
        // but with HOME at a temp directory a slip reads nothing of the user's.
        QVERIFY(m_home.isValid());
        m_realHome = qgetenv("HOME");
        qputenv("HOME", m_home.path().toUtf8());
    }

    void cleanupTestCase() { qputenv("HOME", m_realHome); }

    // ------------------------------------------------- what is kept ready

    void everySourceIsReadWhenAConfigIsSet() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        // Until there is a config to say what to read, nothing is.
        QVERIFY(catalogs.items("applications").isEmpty());
        QVERIFY(f.platform.ran.isEmpty());

        QSignalSpy changed(&catalogs, &Catalogs::changed);
        catalogs.setConfig(f.config);
        QVERIFY(changed.count() >= 1);
        // btop is installed too, but the hides file leaves it out.
        QCOMPARE(titles(catalogs.items("applications")), (QStringList{"Alacritty", "Files", "Firefox"}));
        QCOMPARE(ids(catalogs.items("links")), QStringList{"link:Wikipedia"});
        QCOMPARE(ids(catalogs.items("items")), QStringList{"item:Blog"});
        QCOMPARE(ids(catalogs.items("emoji")), (QStringList{"emoji:😀", "emoji:🐟"}));
        QCOMPARE(ids(catalogs.items("clipboard")), (QStringList{"clip:0", "clip:1"}));
        QCOMPARE(ids(catalogs.items("scripts")), QStringList{"script:" + f.at("scripts/hello.sh")});
        QCOMPARE(ids(catalogs.items("context")), ids(Sources::context()));
        QCOMPARE(ids(catalogs.items("commands")), ids(Sources::commands()));
        QCOMPARE(sorted(ids(catalogs.items("omarchy"))), (QStringList{"omarchy:system", "omarchy:system.lock"}));
        QVERIFY(catalogs.items("no such source").isEmpty());
    }

    void searchableHoldsTheSearchedSourcesAndTheOnesToEnter() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        const QStringList found = ids(catalogs.searchable());
        for (const QString &id : {QString("app:firefox"), QString("omarchy:system.lock"), QString("omago:quit"),
                                  QString("meta:selection"), QString("link:Wikipedia"), QString("item:Blog"),
                                  "script:" + f.at("scripts/hello.sh")})
            QVERIFY2(found.contains(id), qPrintable(id));

        // Emoji and the clipboard history are browsed by default: read, but
        // only met by entering them, which the search still offers.
        QCOMPARE(catalogs.items("emoji").size(), 2);
        QVERIFY(!found.contains("emoji:😀"));
        QVERIFY(!found.contains("clip:0"));
        QVERIFY(found.contains("catalog:emoji"));
        QVERIFY(found.contains("catalog:clipboard"));
    }

    void searchableListsTheSourcesInTheirOrder() {
        Fixture f;
        f.platform.answers["hyprctl"].output = clients;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QTRY_VERIFY(!catalogs.items("files").isEmpty());

        // One item of each source, in the order results of equal standing
        // are to appear in, with the sources to enter after them all.
        const QStringList found = ids(catalogs.searchable());
        const QStringList order{"app:firefox",    "omarchy:system.lock", "omago:quit",
                                "meta:selection", "link:Wikipedia",      "item:Blog",
                                "script:" + f.at("scripts/hello.sh"),    "window:0x1f2",
                                "file:" + f.at("home/notes/todo.txt"),   "catalog:applications"};
        for (int i = 0; i + 1 < order.size(); ++i) {
            QVERIFY2(found.contains(order[i]), qPrintable(order[i]));
            QVERIFY2(found.indexOf(order[i]) < found.indexOf(order[i + 1]),
                     qPrintable(order[i] + " should come before " + order[i + 1]));
        }
    }

    void aBrowsedSourceIsEnteredRatherThanSearched() {
        Fixture f;
        f.config.sources["applications"] = Config::Browse;
        f.config.sources["emoji"] = Config::Search;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        const QStringList found = ids(catalogs.searchable());
        QVERIFY(!found.contains("app:firefox"));
        QVERIFY(found.contains("catalog:applications"));
        QVERIFY(found.contains("emoji:🐟"));
        // What is only browsed is still there for whoever knows its id.
        QCOMPARE(catalogs.find("app:firefox").title, QString("Firefox"));
        QCOMPARE(catalogs.children(catalogs.find("catalog:applications")).size(), 3);
    }

    void aSourceTurnedOffIsGone() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QCOMPARE(ids(catalogs.catalogs()),
                 (QStringList{"catalog:applications", "catalog:omarchy", "catalog:windows", "catalog:layouts",
                              "catalog:links", "catalog:scripts", "catalog:combo", "catalog:clipboard", "catalog:emoji"}));
        QVERIFY(catalogs.find("link:Wikipedia").isValid());

        f.config.sources["links"] = Config::Off;
        catalogs.setConfig(f.config);
        QVERIFY(!ids(catalogs.catalogs()).contains("catalog:links"));
        QCOMPARE(catalogs.catalogs().size(), 8);
        QVERIFY(!catalogs.find("catalog:links").isValid());
        QVERIFY(!catalogs.find("link:Wikipedia").isValid());
        const QStringList found = ids(catalogs.searchable());
        QVERIFY(!found.contains("link:Wikipedia"));
        QVERIFY(!found.contains("catalog:links"));
        // The other sources are as they were.
        QVERIFY(found.contains("app:firefox"));
        QVERIFY(catalogs.find("catalog:emoji").isValid());
    }

    // -------------------------------------------------------- the file scan

    void filesArriveOnceTheScanIsDone() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        QSignalSpy changed(&catalogs, &Catalogs::changed);
        catalogs.setConfig(f.config);
        // The scan reports back through the event loop, which hasn't run
        // yet, so the rest is ready while the files are still to come.
        QVERIFY(catalogs.items("files").isEmpty());
        QVERIFY(!catalogs.items("applications").isEmpty());

        const int before = changed.count();
        QTRY_VERIFY(changed.count() > before);
        const QStringList found = ids(catalogs.items("files"));
        QVERIFY(found.contains("file:" + f.at("home")));
        QVERIFY(found.contains("file:" + f.at("home/notes")));
        QVERIFY(found.contains("file:" + f.at("home/notes/todo.txt")));
        QVERIFY(found.contains("file:" + f.at("home/notes/projects/plan.md")));
        QVERIFY(found.contains("file:" + f.at("home/Downloads/newer.pdf")));
        // The config's ignore list and the rule about hidden entries hold here too.
        QVERIFY(found.contains("file:" + f.at("home/code")));
        QVERIFY(!found.contains("file:" + f.at("home/code/node_modules")));
        QVERIFY(!found.contains("file:" + f.at("home/.secret")));
        QVERIFY(ids(catalogs.searchable()).contains("file:" + f.at("home/notes/todo.txt")));
    }

    void onlyTheNewestScanIsKept() {
        Fixture f;
        // The first scan has far more to walk than the second, so it most
        // likely reports back last. The case holds whichever is first.
        f.plantArchive();
        Config later = f.config;
        later.folders = {{f.at("scripts"), 1}};

        Arrivals arrivals;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.installEventFilter(&arrivals);
        catalogs.setConfig(f.config);
        catalogs.setConfig(later);
        QTRY_COMPARE(arrivals.count, 2);
        QCOMPARE(ids(catalogs.items("files")),
                 (QStringList{"file:" + f.at("scripts"), "file:" + f.at("scripts/hello.sh")}));
    }

    void destroyingTheCatalogsDuringAScanIsSafe() {
        Fixture f;
        f.plantArchive();
        Config brief = f.config;
        brief.folders = {{f.at("scripts"), 1}};
        // A long walk is still under way when its catalogs go. A short one
        // has most likely reported back by then, with the report still
        // waiting in the event loop.
        for (int round = 0; round < 20; ++round) {
            Catalogs catalogs(&f.platform, f.paths);
            catalogs.setConfig(round % 2 ? brief : f.config);
        }
        // Either way the report went with the catalogs. Letting the event
        // loop run shows nothing is delivered to one that is gone.
        QCoreApplication::processEvents();
    }

    // ------------------------------------------------------------ the menu

    void menuEntriesWithAConditionWaitForBashToConfirmIt() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        // This bash printed nothing, which is no condition holding.
        QCOMPARE(sorted(ids(catalogs.items("omarchy"))), (QStringList{"omarchy:system", "omarchy:system.lock"}));
        QVERIFY(!catalogs.find("omarchy:system.suspend").isValid());

        // All conditions are asked at once: one bash, the script on its
        // standard input, and nothing about entries that always apply.
        QCOMPARE(runs(f.platform, "bash"), 1);
        const Support::FakePlatform::Call asked = f.platform.last("bash");
        QCOMPARE(asked.arguments, QStringList());
        QVERIFY(asked.input.contains("'omarchy:system.suspend' 'can-suspend'"));
        QVERIFY(asked.input.contains("'omarchy:system.hibernate' 'can-hibernate'"));
        QVERIFY(!asked.input.contains("omarchy:system.lock"));

        f.platform.answers["bash"].output = "omarchy:system.suspend\n";
        QSignalSpy changed(&catalogs, &Catalogs::changed);
        catalogs.rescan();
        QVERIFY(changed.count() >= 1);
        QCOMPARE(sorted(ids(catalogs.items("omarchy"))),
                 (QStringList{"omarchy:system", "omarchy:system.lock", "omarchy:system.suspend"}));
        QCOMPARE(catalogs.find("omarchy:system.suspend").value, QString("systemctl suspend"));
        QVERIFY(ids(catalogs.searchable()).contains("omarchy:system.suspend"));

        f.platform.answers["bash"].output = "omarchy:system.hibernate\nomarchy:system.suspend\n";
        catalogs.rescan();
        QCOMPARE(catalogs.items("omarchy").size(), 4);
    }

    void aMenuWithoutConditionsAsksBashNothing() {
        Fixture f;
        f.file("omarchy/omarchy-menu.jsonc", R"({
            "system": {"label": "System"},
            "system.lock": {"label": "Lock", "action": "omarchy-system-lock"}
        })");
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QCOMPARE(catalogs.items("omarchy").size(), 2);
        QVERIFY(!f.platform.used("bash"));
    }

    void withoutBashEntriesWithAConditionStayOut() {
        Fixture f;
        f.platform.missing << "bash";
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QCOMPARE(sorted(ids(catalogs.items("omarchy"))), (QStringList{"omarchy:system", "omarchy:system.lock"}));
    }

    void userMenuEntriesJoinTheMenu() {
        Fixture f;
        f.file("config/omarchy-menu.jsonc", R"({
            // Additions to the menu, in the same shape as the menu itself.
            "tools": {"label": "Tools"},
            "tools.backup": {"label": "Back Up", "action": "my-backup"},
        })");
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        QCOMPARE(sorted(ids(catalogs.items("omarchy"))),
                 (QStringList{"omarchy:system", "omarchy:system.lock", "omarchy:tools", "omarchy:tools.backup"}));
        const Item backup = catalogs.find("omarchy:tools.backup");
        QCOMPARE(backup.value, QString("my-backup"));
        QCOMPARE(backup.subtitle, QString("Tools"));
    }

    void aUserMenuEntryReplacesTheOneItRedefines() {
        Fixture f;
        f.file("config/omarchy-menu.jsonc", R"({"system.lock": {"label": "Lock", "action": "my-own-lock"}})");
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        // One entry by that id, as in Omarchy's own menu, and it is the user's.
        QCOMPARE(sorted(ids(catalogs.items("omarchy"))), (QStringList{"omarchy:system", "omarchy:system.lock"}));
        QCOMPARE(catalogs.find("omarchy:system.lock").value, QString("my-own-lock"));
    }

    void setLanguageRereadsNamesInThatLanguage() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QCOMPARE(catalogs.find("omarchy:system.lock").title, QString("Lock"));

        QSignalSpy changed(&catalogs, &Catalogs::changed);
        catalogs.setLanguage("de");
        QVERIFY(changed.count() >= 1);
        QCOMPARE(titles(catalogs.items("applications")), (QStringList{"Alacritty", "Dateien", "Feuerfuchs"}));
        QCOMPARE(catalogs.find("omarchy:system.lock").title, QString("Sperren"));
        // What the menu's catalog doesn't cover keeps its own wording.
        QCOMPARE(catalogs.find("omarchy:system").title, QString("System"));

        // The same language again is nothing new, so nothing is read again.
        const qsizetype ran = f.platform.ran.size();
        changed.clear();
        catalogs.setLanguage("de");
        QCOMPARE(changed.count(), 0);
        QCOMPARE(f.platform.ran.size(), ran);
    }

    // ------------------------------------------------------------- windows

    void windowsComeFromHyprctlOnRefresh() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QVERIFY(catalogs.items("windows").isEmpty());

        f.platform.answers["hyprctl"].output = clients;
        QSignalSpy changed(&catalogs, &Catalogs::changed);
        catalogs.refresh();
        QVERIFY(changed.count() >= 1);
        QCOMPARE(f.platform.last("hyprctl").arguments, (QStringList{"clients", "-j"}));
        QCOMPARE(ids(catalogs.items("windows")),
                 (QStringList{"window:0x1f2", "window:0x1e3", "window:0x1f1", "window:0x1d4"}));
        QCOMPARE(catalogs.find("window:0x1e3").title, QString("Downloads"));

        // With no Hyprland to ask there are no windows, rather than the ones
        // that were open the last time.
        f.platform.answers["hyprctl"].exitCode = 1;
        catalogs.refresh();
        QVERIFY(catalogs.items("windows").isEmpty());
    }

    void aWindowTakesTheIconOfItsApp() {
        Fixture f;
        f.file("data/applications/com.example.Notes.desktop", "[Desktop Entry]\n"
                                                              "Type=Application\n"
                                                              "Name=Notes\n"
                                                              "Icon=notes-icon\n"
                                                              "Exec=/opt/notes/notes-bin %F\n"
                                                              "StartupWMClass=NotesWindow\n");
        // A window's class is the app's window class, its desktop id or its
        // program, in whatever case the toolkit happened to write it.
        f.platform.answers["hyprctl"].output = R"([
            {"address": "0x1", "class": "noteswindow", "title": "By window class", "focusHistoryID": 0},
            {"address": "0x2", "class": "com.example.notes", "title": "By desktop id", "focusHistoryID": 1},
            {"address": "0x3", "class": "Notes-Bin", "title": "By program", "focusHistoryID": 2},
            {"address": "0x4", "class": "mystery", "title": "Of no app here", "focusHistoryID": 3},
            {"address": "0x5", "class": "", "title": "Of no class", "focusHistoryID": 4}
        ])";
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        QCOMPARE(catalogs.find("window:0x1").icon, QString("notes-icon"));
        QCOMPARE(catalogs.find("window:0x2").icon, QString("notes-icon"));
        QCOMPARE(catalogs.find("window:0x3").icon, QString("notes-icon"));
        QCOMPARE(catalogs.find("window:0x4").icon, QString("glyph:window"));
        // Most apps name no window class. A window that names none either
        // isn't theirs for that.
        QCOMPARE(catalogs.find("window:0x5").icon, QString("glyph:window"));
    }

    void windowOfFindsTheMostRecentWindowOfAnApp() {
        Fixture f;
        f.platform.answers["hyprctl"].output = clients;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        QCOMPARE(catalogs.windowOf(catalogs.find("app:firefox")).id, QString("window:0x1f2"));
        QCOMPARE(catalogs.windowOf(catalogs.find("app:org.gnome.Nautilus")).id, QString("window:0x1e3"));
        // Alacritty has no window open, and the one without a class isn't
        // its for Alacritty naming no window class.
        const Item alacritty = catalogs.find("app:Alacritty");
        QVERIFY(alacritty.isValid());
        QVERIFY(!catalogs.windowOf(alacritty).isValid());
        QVERIFY(!catalogs.windowOf(Item()).isValid());

        // A window may have renamed itself since it opened; what it was
        // called at first still says whose it is.
        f.platform.answers["hyprctl"].output =
            R"([{"address": "0x2a1", "class": "scratchpad", "initialClass": "Alacritty", "title": "Notes"}])";
        catalogs.refresh();
        QCOMPARE(catalogs.windowOf(alacritty).id, QString("window:0x2a1"));
    }

    // --------------------------------------------- looking things up again

    void childrenAreWhatAFolderOrASourceHolds() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        QCOMPARE(titles(catalogs.children(catalogs.find("file:" + f.at("home/notes")))),
                 (QStringList{"projects", "todo.txt"}));
        // A folder is shown as it is: what the search ignores can still be
        // walked into.
        QCOMPARE(titles(catalogs.children(catalogs.find("file:" + f.at("home/code")))), QStringList{"node_modules"});
        QCOMPARE(ids(catalogs.children(catalogs.find("catalog:emoji"))), (QStringList{"emoji:😀", "emoji:🐟"}));
        QCOMPARE(ids(catalogs.children(catalogs.find("catalog:applications"))), ids(catalogs.items("applications")));
        QVERIFY(catalogs.children(catalogs.find("app:firefox")).isEmpty());
        QVERIFY(catalogs.children(Item()).isEmpty());
    }

    void findAnswersFilesTextAndAddressesWithoutASource() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        // The file scan hasn't reported back yet, and doesn't have to.
        QVERIFY(catalogs.items("files").isEmpty());
        const Item todo = catalogs.find("file:" + f.at("home/notes/todo.txt"));
        QCOMPARE(todo.kind, Item::File);
        QCOMPARE(todo.title, QString("todo.txt"));
        QCOMPARE(catalogs.find("file:" + f.at("home/notes")).kind, Item::Folder);
        QVERIFY(!catalogs.find("file:" + f.at("home/notes/missing.txt")).isValid());
        // "~" is the home directory, which for these cases is a temp directory.
        QVERIFY(Support::write(m_home.path() + "/kept.txt", "kept"));
        QCOMPARE(catalogs.find("file:~/kept.txt").value, m_home.path() + "/kept.txt");

        const Item text = catalogs.find("text:hello world");
        QCOMPARE(text.kind, Item::Text);
        QCOMPARE(text.value, QString("hello world"));
        QCOMPARE(text.title, QString("hello world"));

        const Item address = catalogs.find("url:https://omarchy.org/manual");
        QCOMPARE(address.kind, Item::Url);
        QCOMPARE(address.id, QString("url:https://omarchy.org/manual"));
        QCOMPARE(address.value, QString("https://omarchy.org/manual"));
        QCOMPARE(address.title, QString("https://omarchy.org/manual"));
        QCOMPARE(address.icon, QString("glyph:link"));

        const Item emoji = catalogs.find("catalog:emoji");
        QCOMPARE(emoji.kind, Item::Catalog);
        QCOMPARE(emoji.value, QString("emoji"));
        QVERIFY(!catalogs.find("catalog:nonsense").isValid());
    }

    void findLooksThroughTheSources() {
        Fixture f;
        f.platform.answers["hyprctl"].output = clients;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        QCOMPARE(catalogs.find("app:firefox").title, QString("Firefox"));
        QCOMPARE(catalogs.find("omarchy:system.lock").value, QString("omarchy-system-lock"));
        QCOMPARE(catalogs.find("link:Wikipedia").kind, Item::Link);
        QCOMPARE(catalogs.find("item:Blog").value, QString("https://blog.example.com"));
        QCOMPARE(catalogs.find("script:" + f.at("scripts/hello.sh")).title, QString("Say Hello"));
        QCOMPARE(catalogs.find("window:0x1f1").title, QString("Omarchy Manual"));
        QCOMPARE(catalogs.find("omago:quit").kind, Item::Command);
        QCOMPARE(catalogs.find("meta:download").kind, Item::Meta);
        // The sources that are only browsed are looked through as well.
        QCOMPARE(catalogs.find("emoji:🐟").title, QString("fish"));
        QCOMPARE(catalogs.find("clip:1").value, f.at("state/shot.png"));

        QVERIFY(!catalogs.find("app:not-installed").isValid());
        QVERIFY(!catalogs.find("nonsense").isValid());
        QVERIFY(!catalogs.find(QString()).isValid());
    }

    void lastDownloadIsTheNewestEntry() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        const QDateTime morning(QDate(2026, 12, 19), QTime(9, 0));
        QVERIFY(f.setModified("home/Downloads/older.txt", morning));
        QVERIFY(f.setModified("home/Downloads/newer.pdf", morning.addSecs(3600)));
        const Item newest = catalogs.lastDownload();
        QCOMPARE(newest.id, "file:" + f.at("home/Downloads/newer.pdf"));
        QCOMPARE(newest.kind, Item::File);

        // It goes by the time alone: with the times swapped, so is the answer.
        QVERIFY(f.setModified("home/Downloads/older.txt", morning.addSecs(7200)));
        QCOMPARE(catalogs.lastDownload().id, "file:" + f.at("home/Downloads/older.txt"));
    }

    void lastDownloadIsInvalidWhenThereIsNone() {
        Fixture f;
        QVERIFY(QFile::remove(f.at("home/Downloads/older.txt")));
        QVERIFY(QFile::remove(f.at("home/Downloads/newer.pdf")));
        QVERIFY(!Catalogs(&f.platform, f.paths).lastDownload().isValid());

        f.paths.downloads = f.at("home/no-downloads-folder");
        QVERIFY(!Catalogs(&f.platform, f.paths).lastDownload().isValid());

        // No folder named at all must not come to mean the folder Omago was
        // started in, which here is one that has files.
        f.paths.downloads.clear();
        const QString before = QDir::currentPath();
        const auto back = qScopeGuard([&] { QDir::setCurrent(before); });
        QVERIFY(QDir::setCurrent(f.at("home/notes")));
        QVERIFY(!Catalogs(&f.platform, f.paths).lastDownload().isValid());
    }

    // -------------------------------------------------------------- themes

    void themesComeFromOmarchyAndTheCurrentOneIsMarkedOnRefresh() {
        Fixture f;
        f.file("themes/tokyo-night/preview.png", "not really a picture");
        f.file("state/theme.name", "tokyo-night\n");
        f.platform.answers["omarchy"].output = "catppuccin\ntokyo-night\n";
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);
        QCOMPARE(f.platform.last("omarchy").arguments, (QStringList{"theme", "list", "--folders"}));
        QCOMPARE(ids(catalogs.items("themes")), (QStringList{"theme:catppuccin", "theme:tokyo-night"}));
        QCOMPARE(catalogs.find("theme:tokyo-night").subtitle, QString("Current Theme"));
        QVERIFY(ids(catalogs.catalogs()).contains("catalog:themes"));

        // Switching themes doesn't need a rescan to show.
        const int asked = int(f.platform.ran.size());
        f.file("state/theme.name", "catppuccin\n");
        catalogs.refresh();
        QCOMPARE(catalogs.find("theme:catppuccin").subtitle, QString("Current Theme"));
        QCOMPARE(catalogs.find("theme:tokyo-night").subtitle, QString("Theme"));
        for (qsizetype i = asked; i < f.platform.ran.size(); ++i)
            QVERIFY(f.platform.ran.value(i).program != "omarchy");

        // Without Omarchy there are no themes.
        f.platform.missing << "omarchy";
        catalogs.rescan();
        QVERIFY(catalogs.items("themes").isEmpty());
    }

    void refreshRereadsOnlyWhatChangesBetweenOpenings() {
        Fixture f;
        Catalogs catalogs(&f.platform, f.paths);
        catalogs.setConfig(f.config);

        f.file("state/clipboard-history.json", R"([{"type": "text", "text": "copied since"}])");
        f.file("scripts/later.sh", "#!/bin/bash\necho later\n");
        f.file("data/applications/zed.desktop", "[Desktop Entry]\nType=Application\nName=Zed\n");
        f.platform.answers["hyprctl"].output = clients;
        QSignalSpy changed(&catalogs, &Catalogs::changed);
        catalogs.refresh();

        QVERIFY(changed.count() >= 1);
        QCOMPARE(titles(catalogs.items("clipboard")), QStringList{"copied since"});
        QCOMPARE(titles(catalogs.items("scripts")), (QStringList{"Say Hello", "Later"}));
        QCOMPARE(catalogs.items("windows").size(), 4);
        // An app is installed far less often than the launcher is opened,
        // so those wait for a rescan.
        QCOMPARE(titles(catalogs.items("applications")), (QStringList{"Alacritty", "Files", "Firefox"}));
        catalogs.rescan();
        QCOMPARE(titles(catalogs.items("applications")), (QStringList{"Alacritty", "Files", "Firefox", "Zed"}));
    }
};

QTEST_GUILESS_MAIN(CatalogsTests)
#include "catalogs_tests.moc"
