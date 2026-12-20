#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include "config.h"
#include "item.h"
#include "sources.h"
#include "support.h"

namespace {

// The item with this id, or an invalid one when the list has none.
Item withId(const QList<Item> &items, const QString &id) {
    for (const Item &item : items)
        if (item.id == id)
            return item;
    return {};
}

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

QStringList sorted(QStringList list) {
    list.sort();
    return list;
}

// An environment variable set, or with a null value unset, for as long as
// this lives and then put back, so a failing case can't leak it into the next.
class Environment {
public:
    Environment(const char *name, const QByteArray &value)
        : m_name(name), m_wasSet(qEnvironmentVariableIsSet(name)), m_was(qgetenv(name)) {
        if (value.isNull())
            qunsetenv(name);
        else
            qputenv(name, value);
    }
    ~Environment() {
        if (m_wasSet)
            qputenv(m_name, m_was);
        else
            qunsetenv(m_name);
    }
    Q_DISABLE_COPY(Environment)

private:
    const char *m_name;
    bool m_wasSet;
    QByteArray m_was;
};

// A menu in the shape of Omarchy's own: ids as keys, dots for the hierarchy,
// and the comments and trailing commas that make it JSONC.
const QByteArray menuDefinition = R"JSONC({
  // Root menu. A comment may hold "quotes", commas, and a brace }.
  "appearance": {"icon":"A","label":"Appearance","aliases":["style",],},
  "system": {"icon":"S","label":"System"},

  /* Appearance:
     everything about how the desktop looks. */
  "appearance.theme": {"icon":"T","label":"Theme","aliases":["theme","themes"],"description":"Pick the colors","action":"omarchy-theme-pick"},
  "appearance.windows": {"label":"Windows"},
  "appearance.windows.gaps": {"label":"Gaps","when":"omarchy-toggle-enabled gaps","action":"omarchy-toggle gaps"}, // Only where gaps can be toggled.
  "learn.manual": {"label":"Manual","action":"omarchy-launch-webapp 'https://learn.omacom.io/2/the-omarchy-manual' /* kept */"},
  "system.lock": {"icon":"L","label":"Lock","action":"omarchy-system-lock"},
})JSONC";

// What `hyprctl clients -j` prints, cut down to the fields that are read.
const QByteArray clients = R"JSON([
  {"address":"0x55d0a1","mapped":true,"hidden":false,"workspace":{"id":2,"name":"2"},"class":"firefox","initialClass":"firefox-esr","title":"Omarchy Manual - Mozilla Firefox","focusHistoryID":1},
  {"address":"0x55d0b2","mapped":true,"hidden":false,"workspace":{"id":1,"name":"1"},"class":"Alacritty","initialClass":"Alacritty","title":"","focusHistoryID":0},
  {"address":"0x55d0c3","mapped":false,"hidden":false,"workspace":{"id":1,"name":"1"},"class":"steam","initialClass":"steam","title":"Starting","focusHistoryID":2},
  {"address":"0x55d0d4","mapped":true,"hidden":true,"workspace":{"id":3,"name":"3"},"class":"org.gnome.Nautilus","initialClass":"org.gnome.Nautilus","title":"Downloads","focusHistoryID":3},
  {"address":"","mapped":true,"class":"ghost","title":"No address","focusHistoryID":4}
])JSON";

} // namespace

class SourcesTests : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_directory;

    QString at(const QString &relative) const { return m_directory->path() + "/" + relative; }

    // Writes a file under the temp directory and gives its path. A fixture
    // that could not be written would let every "is left out" case pass for
    // the wrong reason, so that ends the run.
    QString file(const QString &relative, const QByteArray &contents = QByteArray()) const {
        if (!Support::write(at(relative), contents))
            qFatal("Could not write %s", qPrintable(at(relative)));
        return at(relative);
    }

    // A .desktop file with these lines in its main group.
    QString desktopFile(const QString &relative, const QByteArray &lines) const {
        return file(relative, "[Desktop Entry]\n" + lines);
    }

    QString executable(const QString &relative, const QByteArray &contents) const {
        const QString path = file(relative, contents);
        if (!Support::makeExecutable(path))
            qFatal("Could not make %s executable", qPrintable(path));
        return path;
    }

    // Where the items are, as seen from the temp directory.
    QStringList places(const QList<Item> &items) const {
        QStringList places;
        for (const Item &item : items)
            places << QDir(m_directory->path()).relativeFilePath(item.value);
        return places;
    }

    // The tree most of the file cases walk.
    void plantHome() const {
        file("home/notes.txt");
        file("home/Documents/report.pdf");
        file("home/Documents/taxes/2025.ods");
        file("home/Documents/taxes/receipts/january.png");
        file("home/Pictures/cat.jpg");
        file("home/Pictures/trips/rome.jpg");
    }

private slots:
    void init() {
        m_directory = std::make_unique<QTemporaryDir>();
        QVERIFY(m_directory->isValid());
        // Subtitles shorten paths against the home directory. A made-up one
        // inside the temp directory keeps them the same wherever that is.
        Sources::setHome(at("home"));
    }

    void cleanup() {
        Sources::setHome(QString());
        m_directory.reset();
    }

    // ------------------------------------------------------- applications

    void desktopEntryDescribesAnApplication() {
        const QString path = desktopFile("firefox.desktop", "Type=Application\n"
                                                            "Name=Firefox\n"
                                                            "GenericName=Web Browser\n"
                                                            "Icon=firefox-esr\n"
                                                            "Exec=/usr/lib/firefox/firefox %u\n"
                                                            "StartupWMClass=Navigator\n");
        // The id is the caller's to give: it comes from where the file sits,
        // which the file itself doesn't know.
        const Item item = Sources::desktopEntry(path, "org.mozilla.firefox");
        QVERIFY(item.isValid());
        QCOMPARE(item.kind, Item::App);
        QCOMPARE(item.id, QString("app:org.mozilla.firefox"));
        QCOMPARE(item.value, QString("org.mozilla.firefox"));
        QCOMPARE(item.title, QString("Firefox"));
        QCOMPARE(item.subtitle, QString("Web Browser"));
        QCOMPARE(item.icon, QString("firefox-esr"));
        QCOMPARE(item.source, QString("applications"));
        QCOMPARE(item.extra.value("path").toString(), path);
        QCOMPARE(item.extra.value("class").toString(), QString("Navigator"));
        QCOMPARE(item.extra.value("program").toString(), QString("firefox"));
    }

    void desktopEntryIsOnlyAnApplicationMeantToBeShown_data() {
        QTest::addColumn<QByteArray>("lines");
        QTest::addColumn<bool>("shown");
        QTest::newRow("an application") << QByteArray("Type=Application\nName=Tool\n") << true;
        QTest::newRow("NoDisplay=false") << QByteArray("Type=Application\nName=Tool\nNoDisplay=false\n") << true;
        QTest::newRow("NoDisplay=true") << QByteArray("Type=Application\nName=Tool\nNoDisplay=true\n") << false;
        QTest::newRow("Hidden=true") << QByteArray("Type=Application\nName=Tool\nHidden=true\n") << false;
        QTest::newRow("Type=Link") << QByteArray("Type=Link\nName=Homepage\nURL=https://example.com\n") << false;
        QTest::newRow("no type") << QByteArray("Name=Tool\n") << false;
        QTest::newRow("no name") << QByteArray("Type=Application\nExec=tool\n") << false;
    }

    void desktopEntryIsOnlyAnApplicationMeantToBeShown() {
        QFETCH(QByteArray, lines);
        QFETCH(bool, shown);
        QCOMPARE(Sources::desktopEntry(desktopFile("tool.desktop", lines), "tool").isValid(), shown);
    }

    void desktopEntryUsesTheNameInTheLanguage() {
        const QString path = desktopFile("files.desktop", "Type=Application\n"
                                                          "Name=Files\n"
                                                          "Name[de]=Dateien\n"
                                                          "Name[pt]=Ficheiros\n"
                                                          "Name[pt_BR]=Arquivos\n"
                                                          "GenericName=File Manager\n"
                                                          "GenericName[de]=Dateiverwaltung\n");
        QCOMPARE(Sources::desktopEntry(path, "files", "de").title, QString("Dateien"));
        QCOMPARE(Sources::desktopEntry(path, "files", "de").subtitle, QString("Dateiverwaltung"));
        // A regional variant takes its own name when there is one, and its
        // language's otherwise. Bonito writes it "pt-BR", the files "pt_BR".
        QCOMPARE(Sources::desktopEntry(path, "files", "pt-BR").title, QString("Arquivos"));
        QCOMPARE(Sources::desktopEntry(path, "files", "pt_BR").title, QString("Arquivos"));
        QCOMPARE(Sources::desktopEntry(path, "files", "pt-PT").title, QString("Ficheiros"));
        QCOMPARE(Sources::desktopEntry(path, "files", "de-AT").title, QString("Dateien"));
        QCOMPARE(Sources::desktopEntry(path, "files", "en").title, QString("Files"));
        QCOMPARE(Sources::desktopEntry(path, "files", "fr").title, QString("Files"));
        QCOMPARE(Sources::desktopEntry(path, "files", "fr").subtitle, QString("File Manager"));
        QCOMPARE(Sources::desktopEntry(path, "files").title, QString("Files"));
    }

    void desktopEntryIsFoundByGenericNameProgramAndKeywords() {
        const QString code = desktopFile("code.desktop", "Type=Application\n"
                                                         "Name=Visual Studio Code\n"
                                                         "GenericName=Text Editor\n"
                                                         "Exec=/usr/bin/code --new-window %F\n"
                                                         "Keywords=vscode;editor;Text Editor;\n");
        // Each key once, however often the entry repeats it.
        QCOMPARE(Sources::desktopEntry(code, "code").keys, (QStringList{"Text Editor", "code", "vscode", "editor"}));

        // A key that only repeats the title would add nothing to a search.
        const QString firefox = desktopFile("firefox.desktop", "Type=Application\nName=Firefox\nExec=firefox %u\n");
        QCOMPARE(Sources::desktopEntry(firefox, "firefox").keys, QStringList());
    }

    void desktopEntryKeepsItsPlainNameAsAKeyWhenTranslated() {
        const QString path = desktopFile("files.desktop", "Type=Application\n"
                                                          "Name=Files\n"
                                                          "Name[de]=Dateien\n"
                                                          "Exec=nautilus --new-window %U\n"
                                                          "Keywords=folder;manager;\n"
                                                          "Keywords[de]=Ordner;Verwaltung;\n");
        QCOMPARE(Sources::desktopEntry(path, "files", "de").keys,
                 (QStringList{"Files", "nautilus", "Ordner", "Verwaltung"}));
        QCOMPARE(Sources::desktopEntry(path, "files", "en").keys, (QStringList{"nautilus", "folder", "manager"}));
    }

    void desktopEntryNamesTheProgramBehindEnv() {
        const QString path = desktopFile("signal.desktop",
                                         "Type=Application\n"
                                         "Name=Signal\n"
                                         "Exec=env GDK_BACKEND=x11 \"/opt/Signal/signal-desktop\" --no-sandbox %U\n");
        const Item item = Sources::desktopEntry(path, "signal");
        QCOMPARE(item.extra.value("program").toString(), QString("signal-desktop"));
        QVERIFY(item.keys.contains("signal-desktop"));
    }

    void desktopEntryReadsOnlyItsMainGroup() {
        // The action groups say things the entry itself doesn't, before it
        // and after it. None of that is about the application.
        const QString path = file("firefox.desktop", "[Desktop Action new-private-window]\n"
                                                     "Name=New Private Window\n"
                                                     "\n"
                                                     "[Desktop Entry]\n"
                                                     "Type=Application\n"
                                                     "Name=Firefox\n"
                                                     "Exec=firefox %u\n"
                                                     "Actions=new-window;new-private-window;\n"
                                                     "\n"
                                                     "[Desktop Action new-window]\n"
                                                     "Name=New Window\n"
                                                     "GenericName=Not the application's\n"
                                                     "Icon=window-new\n"
                                                     "Exec=other-program --new-window %u\n"
                                                     "StartupWMClass=Other\n"
                                                     "NoDisplay=true\n");
        const Item item = Sources::desktopEntry(path, "firefox");
        QVERIFY(item.isValid());
        QCOMPARE(item.title, QString("Firefox"));
        QCOMPARE(item.subtitle, QString());
        QCOMPARE(item.icon, QString());
        QCOMPARE(item.extra.value("class").toString(), QString());
        QCOMPARE(item.extra.value("program").toString(), QString("firefox"));
    }

    void desktopEntryFollowsTheCurrentDesktop_data() {
        QTest::addColumn<QByteArray>("desktop");
        QTest::addColumn<QByteArray>("line");
        QTest::addColumn<bool>("shown");
        QTest::newRow("only here") << QByteArray("Hyprland") << QByteArray("OnlyShowIn=Hyprland;") << true;
        QTest::newRow("only elsewhere") << QByteArray("Hyprland") << QByteArray("OnlyShowIn=GNOME;KDE;") << false;
        QTest::newRow("here as well") << QByteArray("Hyprland") << QByteArray("OnlyShowIn=GNOME;Hyprland;") << true;
        QTest::newRow("not here") << QByteArray("Hyprland") << QByteArray("NotShowIn=KDE;Hyprland;") << false;
        QTest::newRow("not elsewhere") << QByteArray("Hyprland") << QByteArray("NotShowIn=GNOME;") << true;
        QTest::newRow("another desktop") << QByteArray("GNOME") << QByteArray("OnlyShowIn=GNOME;") << true;
        QTest::newRow("one of several names") << QByteArray("ubuntu:GNOME") << QByteArray("NotShowIn=GNOME;") << false;
        // A null value unsets the variable, and Omarchy's desktop is assumed.
        QTest::newRow("unset, only Hyprland") << QByteArray() << QByteArray("OnlyShowIn=Hyprland;") << true;
        QTest::newRow("unset, only GNOME") << QByteArray() << QByteArray("OnlyShowIn=GNOME;") << false;
    }

    void desktopEntryFollowsTheCurrentDesktop() {
        QFETCH(QByteArray, desktop);
        QFETCH(QByteArray, line);
        QFETCH(bool, shown);
        const Environment current("XDG_CURRENT_DESKTOP", desktop);
        const QString path = desktopFile("tool.desktop", "Type=Application\nName=Tool\n" + line + "\n");
        QCOMPARE(Sources::desktopEntry(path, "tool").isValid(), shown);
    }

    void applicationsAreSortedByTitle() {
        desktopFile("data/applications/zed.desktop", "Type=Application\nName=Zed\n");
        desktopFile("data/applications/alacritty.desktop", "Type=Application\nName=alacritty\n");
        desktopFile("data/applications/firefox.desktop", "Type=Application\nName=Firefox\n");
        // Only .desktop files are entries, whatever else is kept beside them.
        file("data/applications/mimeinfo.cache", "[MIME Cache]\ntext/html=firefox.desktop;\n");

        const QList<Item> apps = Sources::applications({at("no-such-directory"), at("data")});
        QCOMPARE(titles(apps), (QStringList{"alacritty", "Firefox", "Zed"}));
        QCOMPARE(ids(apps), (QStringList{"app:alacritty", "app:firefox", "app:zed"}));
    }

    void anEarlierDataDirectoryHidesTheSameIdInALaterOne() {
        const QString own = desktopFile("user/applications/firefox.desktop", "Type=Application\nName=My Firefox\n");
        desktopFile("system/applications/firefox.desktop", "Type=Application\nName=Firefox\n");
        desktopFile("system/applications/zed.desktop", "Type=Application\nName=Zed\n");

        const QList<Item> apps = Sources::applications({at("user"), at("system")});
        QCOMPARE(titles(apps), (QStringList{"My Firefox", "Zed"}));
        QCOMPARE(withId(apps, "app:firefox").extra.value("path").toString(), own);
        QCOMPARE(titles(Sources::applications({at("system"), at("user")})), (QStringList{"Firefox", "Zed"}));
    }

    void anEarlierEntryThatHidesTheAppMasksTheLaterOne() {
        desktopFile("user/applications/firefox.desktop", "Type=Application\nName=Firefox\nNoDisplay=true\n");
        desktopFile("user/applications/zed.desktop", "Type=Application\nName=Zed\nHidden=true\n");
        desktopFile("system/applications/firefox.desktop", "Type=Application\nName=Firefox\n");
        desktopFile("system/applications/zed.desktop", "Type=Application\nName=Zed\n");
        desktopFile("system/applications/alacritty.desktop", "Type=Application\nName=Alacritty\n");

        QCOMPARE(ids(Sources::applications({at("user"), at("system")})), QStringList{"app:alacritty"});
    }

    void applicationsLeaveOutTheHiddenIds() {
        desktopFile("data/applications/btop.desktop", "Type=Application\nName=btop\n");
        desktopFile("data/applications/firefox.desktop", "Type=Application\nName=Firefox\n");
        desktopFile("data/applications/zed.desktop", "Type=Application\nName=Zed\n");

        QCOMPARE(ids(Sources::applications({at("data")}, {"btop", "zed"})), QStringList{"app:firefox"});
    }

    void applicationsInSubdirectoriesGetDashedIds() {
        // The desktop entry specification names an entry by its path under
        // applications/, with the slashes as dashes.
        desktopFile("data/applications/kde/konsole.desktop", "Type=Application\nName=Konsole\n");
        desktopFile("data/applications/firefox.desktop", "Type=Application\nName=Firefox\n");

        const QList<Item> apps = Sources::applications({at("data")});
        QCOMPARE(ids(apps), (QStringList{"app:firefox", "app:kde-konsole"}));
        QCOMPARE(withId(apps, "app:kde-konsole").value, QString("kde-konsole"));
        // That id is also the one a hides file would know it by.
        QCOMPARE(ids(Sources::applications({at("data")}, {"kde-konsole"})), QStringList{"app:firefox"});
    }

    void hidesListsIdsWithoutCommentsAndBlankLines() {
        QCOMPARE(Sources::hides("# Tools that only make sense in a terminal\n"
                                "btop\n"
                                "\n"
                                "  cups  \n"
                                "#electron34\n"
                                "fcitx5-configtool\r\n"),
                 (QStringList{"btop", "cups", "fcitx5-configtool"}));
        QCOMPARE(Sources::hides(QByteArray()), QStringList());
    }

    // -------------------------------------------------- files and folders

    void filesWalkAFolderToItsDepth() {
        plantHome();
        const QString documents = at("home/Documents");

        const QList<Item> shallow = Sources::files({{documents, 1}}, {});
        QCOMPARE(places(shallow), (QStringList{"home/Documents", "home/Documents/taxes", "home/Documents/report.pdf"}));
        QCOMPARE(shallow[1].kind, Item::Folder);
        QCOMPARE(shallow[2].kind, Item::File);
        QCOMPARE(shallow[2].id, "file:" + documents + "/report.pdf");
        QCOMPARE(shallow[2].subtitle, QString("~/Documents"));
        QCOMPARE(shallow[2].source, QString("files"));

        // Level by level, so the deeper an entry lies the later it comes.
        QCOMPARE(places(Sources::files({{documents, 2}}, {})),
                 (QStringList{"home/Documents", "home/Documents/taxes", "home/Documents/report.pdf",
                              "home/Documents/taxes/receipts", "home/Documents/taxes/2025.ods"}));
        QCOMPARE(places(Sources::files({{documents, 3}}, {})).last(),
                 QString("home/Documents/taxes/receipts/january.png"));
    }

    void filesWalkEachFolderToItsOwnDepth() {
        plantHome();
        QCOMPARE(places(Sources::files({{at("home/Documents"), 1}, {at("home/Pictures"), 2}}, {})),
                 (QStringList{"home/Documents", "home/Pictures", "home/Documents/taxes", "home/Documents/report.pdf",
                              "home/Pictures/trips", "home/Pictures/cat.jpg", "home/Pictures/trips/rome.jpg"}));
    }

    void filesLeaveOutHiddenEntriesAndIgnoredNames() {
        file("home/.config/settings.ini");
        file("home/.hidden.txt");
        file("home/project/src/main.cpp");
        file("home/project/node_modules/left-pad/index.js");
        file("home/project/build");

        QCOMPARE(places(Sources::files({{at("home"), 5}}, {"node_modules", "build"})),
                 (QStringList{"home", "home/project", "home/project/src", "home/project/src/main.cpp"}));
    }

    void filesListALinkedFolderWithoutWalkingIntoIt() {
        file("home/real/inside.txt");
        QVERIFY(QFile::link(at("home/real"), at("home/shortcut")));
        // A link back up the tree would make a walk that followed it endless.
        QVERIFY(QFile::link(at("home"), at("home/real/loop")));

        const QList<Item> found = Sources::files({{at("home"), 8}}, {});
        QCOMPARE(places(found),
                 (QStringList{"home", "home/real", "home/shortcut", "home/real/loop", "home/real/inside.txt"}));
        QCOMPARE(withId(found, "file:" + at("home/shortcut")).kind, Item::Folder);
    }

    void filesStopAtTheLimitWithTheNearestLevelsIn() {
        plantHome();
        QCOMPARE(places(Sources::files({{at("home/Documents"), 3}}, {}, 4)),
                 (QStringList{"home/Documents", "home/Documents/taxes", "home/Documents/report.pdf",
                              "home/Documents/taxes/receipts"}));
    }

    void filesListAnEntryOnceWhenFoldersOverlap() {
        plantHome();
        const QStringList found = places(Sources::files({{at("home"), 2}, {at("home/Documents"), 2}}, {}));
        QCOMPARE(found.count("home/Documents"), 1);
        QCOMPARE(found.count("home/Documents/taxes"), 1);
        QCOMPARE(found.count("home/Documents/report.pdf"), 1);
        // The inner folder's own depth still carries further than the outer one's.
        QVERIFY(found.contains("home/Documents/taxes/2025.ods"));
        QVERIFY(!found.contains("home/Pictures/trips/rome.jpg"));
    }

    void filesSkipAFolderThatIsNotThere() {
        plantHome();
        QVERIFY(Sources::files({{at("nowhere"), 2}, {at("home/notes.txt"), 2}}, {}).isEmpty());
    }

    void folderListsFoldersBeforeFiles() {
        file("box/b.txt");
        file("box/A.txt");
        file("box/zeta/deep.txt");
        file("box/Alpha/deep.txt");
        file("box/.hidden");

        const QList<Item> inside = Sources::folder(at("box"));
        QCOMPARE(titles(inside), (QStringList{"Alpha", "zeta", "A.txt", "b.txt"}));
        QCOMPARE(inside.first().kind, Item::Folder);
        QCOMPARE(inside.last().kind, Item::File);
        QCOMPARE(titles(Sources::folder(at("box"), 3)), (QStringList{"Alpha", "zeta", "A.txt"}));
        QVERIFY(Sources::folder(at("nowhere")).isEmpty());
    }

    void pathTellsAFileFromAFolder() {
        plantHome();
        file("elsewhere/readme.md");

        const Item report = Sources::path(at("home/Documents/report.pdf"));
        QCOMPARE(report.kind, Item::File);
        QCOMPARE(report.id, "file:" + at("home/Documents/report.pdf"));
        QCOMPARE(report.value, at("home/Documents/report.pdf"));
        QCOMPARE(report.title, QString("report.pdf"));
        QCOMPARE(report.subtitle, QString("~/Documents"));
        QCOMPARE(report.icon, QString("glyph:file"));
        QCOMPARE(report.source, QString("files"));
        QVERIFY(report.isPath());

        const Item documents = Sources::path(at("home/Documents"));
        QCOMPARE(documents.kind, Item::Folder);
        QCOMPARE(documents.title, QString("Documents"));
        QCOMPARE(documents.subtitle, QString("~"));
        QCOMPARE(documents.icon, QString("glyph:folder"));

        QCOMPARE(Sources::path(at("elsewhere/readme.md")).subtitle, at("elsewhere"));
        QVERIFY(!Sources::path(at("home/Documents/missing.pdf")).isValid());
        QVERIFY(!Sources::path(QString()).isValid());
    }

    void aTrailingSlashNamesTheSameFolder() {
        plantHome();
        // Typed with a slash at its end or without, it is one folder, and has
        // to be one item for learning to recognise it.
        const Item documents = Sources::path(at("home/Documents/"));
        QCOMPARE(documents.id, "file:" + at("home/Documents"));
        QCOMPARE(documents.value, at("home/Documents"));
        QCOMPARE(documents.title, QString("Documents"));
        QCOMPARE(documents.subtitle, QString("~"));

        QCOMPARE(places(Sources::files({{at("home/"), 1}, {at("home/Documents/"), 1}}, {})),
                 (QStringList{"home", "home/Documents", "home/Pictures", "home/notes.txt", "home/Documents/taxes",
                              "home/Documents/report.pdf"}));
    }

    void aTildeIsTheHomeDirectory() {
        plantHome();
        const Environment home("HOME", at("home").toUtf8());
        QCOMPARE(Sources::path("~").value, at("home"));
        QCOMPARE(Sources::path("~/notes.txt").value, at("home/notes.txt"));
        QCOMPARE(titles(Sources::folder("~/Documents")), (QStringList{"taxes", "report.pdf"}));
        QCOMPARE(places(Sources::files({{"~/Pictures", 1}}, {})),
                 (QStringList{"home/Pictures", "home/Pictures/trips", "home/Pictures/cat.jpg"}));
    }

    // ----------------------------------------------------------- the menu

    void menuDefinitionMayHaveCommentsAndTrailingCommas() {
        const QList<Item> menu = Sources::omarchyMenu(menuDefinition);
        QCOMPARE(sorted(ids(menu)),
                 (QStringList{"omarchy:appearance", "omarchy:appearance.theme", "omarchy:appearance.windows",
                              "omarchy:appearance.windows.gaps", "omarchy:learn.manual", "omarchy:system",
                              "omarchy:system.lock"}));
        // What looks like a comment inside a string is part of the string.
        QCOMPARE(withId(menu, "omarchy:learn.manual").value,
                 QString("omarchy-launch-webapp 'https://learn.omacom.io/2/the-omarchy-manual' /* kept */"));
    }

    void menuEntryWithAnActionRunsIt() {
        const Item theme = withId(Sources::omarchyMenu(menuDefinition), "omarchy:appearance.theme");
        QCOMPARE(theme.kind, Item::Command);
        QCOMPARE(theme.title, QString("Theme"));
        QCOMPARE(theme.value, QString("omarchy-theme-pick"));
        QCOMPARE(theme.icon, QString("text:T"));
        QCOMPARE(theme.source, QString("omarchy"));
        QCOMPARE(theme.extra.value("submenu").toBool(), false);
        QCOMPARE(theme.extra.value("route").toString(), QString("appearance.theme"));
    }

    void menuEntryWithoutAnActionSummonsItsSubmenu() {
        const Item windows = withId(Sources::omarchyMenu(menuDefinition), "omarchy:appearance.windows");
        QCOMPARE(windows.kind, Item::Command);
        QCOMPARE(windows.value, QString("omarchy menu summon appearance.windows"));
        QCOMPARE(windows.extra.value("submenu").toBool(), true);
        // It has no glyph of its own either, so it gets the one for commands.
        QCOMPARE(windows.icon, QString("glyph:command"));
    }

    void menuSubtitleSaysWhereTheEntrySits() {
        const QList<Item> menu = Sources::omarchyMenu(menuDefinition);
        QCOMPARE(withId(menu, "omarchy:appearance").subtitle, QString("Omarchy"));
        QCOMPARE(withId(menu, "omarchy:appearance.theme").subtitle, QString("Appearance"));
        QCOMPARE(withId(menu, "omarchy:appearance.windows.gaps").subtitle, QString("Appearance › Windows"));
        // "learn" has no entry of its own here, so there is nothing to name.
        QCOMPARE(withId(menu, "omarchy:learn.manual").subtitle, QString("Omarchy"));
    }

    void menuAliasesAndDescriptionAreKeys() {
        const QList<Item> menu = Sources::omarchyMenu(menuDefinition);
        QCOMPARE(withId(menu, "omarchy:appearance.theme").keys, (QStringList{"theme", "themes", "Pick the colors"}));
        QCOMPARE(withId(menu, "omarchy:appearance").keys, QStringList{"style"});
        QCOMPARE(withId(menu, "omarchy:system").keys, QStringList());
    }

    void menuKeepsTheConditionOfAnEntry() {
        const QList<Item> menu = Sources::omarchyMenu(menuDefinition);
        QCOMPARE(withId(menu, "omarchy:appearance.windows.gaps").extra.value("when").toString(),
                 QString("omarchy-toggle-enabled gaps"));
        QCOMPARE(withId(menu, "omarchy:system.lock").extra.value("when").toString(), QString());
    }

    void menuTranslationsReplaceLabelsAndDescriptions() {
        const QJsonObject german{
            {"appearance", QJsonObject{{"label", "Aussehen"}}},
            {"appearance.theme", QJsonObject{{"label", "Thema"}, {"description", "Farben wählen"}}}};
        const QList<Item> menu = Sources::omarchyMenu(menuDefinition, german);

        const Item theme = withId(menu, "omarchy:appearance.theme");
        QCOMPARE(theme.title, QString("Thema"));
        QCOMPARE(theme.subtitle, QString("Aussehen"));
        QCOMPARE(theme.keys, (QStringList{"theme", "themes", "Farben wählen"}));
        // Only the wording changes: what runs is the same in every language.
        QCOMPARE(theme.value, QString("omarchy-theme-pick"));

        // An entry the catalog doesn't cover keeps its own label.
        const Item windows = withId(menu, "omarchy:appearance.windows");
        QCOMPARE(windows.title, QString("Windows"));
        QCOMPARE(windows.subtitle, QString("Aussehen"));
    }

    void menuLeavesOutEntriesItCannotShowOrSummon() {
        const QList<Item> menu = Sources::omarchyMenu(R"({
            "fine": {"label": "Fine", "action": "true"},
            "unlabelled": {"icon": "X", "action": "true"},
            "not a route": {"label": "Spaced", "action": "true"},
            "slash/ed": {"label": "Slashed", "action": "true"}
        })");
        QCOMPARE(ids(menu), QStringList{"omarchy:fine"});

        QVERIFY(Sources::omarchyMenu("this is not a menu").isEmpty());
        QVERIFY(Sources::omarchyMenu("[1, 2, 3]").isEmpty());
        QVERIFY(Sources::omarchyMenu(QByteArray()).isEmpty());
    }

    void menuConditionsPrintTheIdsOfEntriesThatApply() {
        if (QStandardPaths::findExecutable("bash").isEmpty())
            QSKIP("bash is not installed");
        const QList<Item> menu = Sources::omarchyMenu(R"({
            "always": {"label": "Always", "action": "a"},
            "holds": {"label": "Holds", "when": "true", "action": "b"},
            "fails": {"label": "Fails", "when": "false", "action": "c"},
            "quoted": {"label": "Quoted", "when": "[[ 'it holds' == 'it holds' ]]", "action": "d"},
            "noisy": {"label": "Noisy", "when": "echo noise; echo more noise >&2", "action": "e"},
            "missing": {"label": "Missing", "when": "bonito-test-command-that-is-not-there", "action": "f"}
        })");
        QCOMPARE(menu.size(), 6);
        const QByteArray script = Sources::menuConditions(menu);
        // An entry without a condition always applies, so it isn't asked about.
        QVERIFY(!script.contains("omarchy:always"));

        // The way Bonito runs it: bash, with the script on standard input.
        // BASH_ENV would have it read a file of the user's first.
        QProcess bash;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.remove("BASH_ENV");
        bash.setProcessEnvironment(environment);
        bash.start("bash", QStringList());
        QVERIFY(bash.waitForStarted());
        bash.write(script);
        bash.closeWriteChannel();
        QVERIFY(bash.waitForFinished());
        QCOMPARE(bash.exitStatus(), QProcess::NormalExit);
        QCOMPARE(bash.exitCode(), 0);

        // The conditions run side by side, so the ids come in any order, and
        // nothing a condition prints may come out among them.
        const QStringList printed = QString::fromUtf8(bash.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(sorted(printed), (QStringList{"omarchy:holds", "omarchy:noisy", "omarchy:quoted"}));
        QCOMPARE(bash.readAllStandardError(), QByteArray());
    }

    // ------------------------------------------- links, items, emoji, clips

    void linksKeepTheirTemplate() {
        const QList<Item> links =
            Sources::links({{"Wikipedia", "https://en.wikipedia.org/wiki/Special:Search?search={{input}}"},
                            {"Translate", "https://translate.example.org/?text={{clipboard}}&to={{input}}"}});
        QCOMPARE(ids(links), (QStringList{"link:Wikipedia", "link:Translate"}));

        const Item wikipedia = links.first();
        QCOMPARE(wikipedia.kind, Item::Link);
        QCOMPARE(wikipedia.title, QString("Wikipedia"));
        QCOMPARE(wikipedia.value, QString("https://en.wikipedia.org/wiki/Special:Search?search={{input}}"));
        // The site is what the link is to, and it finds the link too.
        QCOMPARE(wikipedia.subtitle, QString("en.wikipedia.org"));
        QCOMPARE(wikipedia.keys, QStringList{"en.wikipedia.org"});
        QCOMPARE(wikipedia.icon, QString("glyph:link"));
        QCOMPARE(wikipedia.source, QString("links"));
        QCOMPARE(links.last().subtitle, QString("translate.example.org"));
    }

    void customItemsTakeTheKindOfTheirValue() {
        plantHome();
        const QString longText = QString("word ").repeated(40).trimmed();
        const QList<Item> items = Sources::custom({{"Mail", "https://mail.example.com/inbox"},
                                                   {"Write", "mailto:someone@example.com"},
                                                   {"Report", at("home/Documents/report.pdf")},
                                                   {"Documents", at("home/Documents")},
                                                   {"Signature", "Kind regards,\n   The Team"},
                                                   {"Reminder", "Note: call back"},
                                                   {"Gone", at("home/nothing-here")},
                                                   {"Essay", longText}});
        QCOMPARE(ids(items), (QStringList{"item:Mail", "item:Write", "item:Report", "item:Documents",
                                          "item:Signature", "item:Reminder", "item:Gone", "item:Essay"}));
        for (const Item &item : items)
            QCOMPARE(item.source, QString("items"));

        const Item mail = withId(items, "item:Mail");
        QCOMPARE(mail.kind, Item::Url);
        QCOMPARE(mail.title, QString("Mail"));
        QCOMPARE(mail.value, QString("https://mail.example.com/inbox"));
        QCOMPARE(mail.subtitle, QString("https://mail.example.com/inbox"));
        QCOMPARE(mail.icon, QString("glyph:link"));
        // An address needs no slashes to be one.
        QCOMPARE(withId(items, "item:Write").kind, Item::Url);

        const Item report = withId(items, "item:Report");
        QCOMPARE(report.kind, Item::File);
        QCOMPARE(report.title, QString("Report"));
        QCOMPARE(report.value, at("home/Documents/report.pdf"));
        QCOMPARE(report.icon, QString("glyph:file"));
        const Item documents = withId(items, "item:Documents");
        QCOMPARE(documents.kind, Item::Folder);
        QCOMPARE(documents.icon, QString("glyph:folder"));

        // Text keeps its line breaks; only the line shown under the name is
        // flattened and cut.
        const Item signature = withId(items, "item:Signature");
        QCOMPARE(signature.kind, Item::Text);
        QCOMPARE(signature.value, QString("Kind regards,\n   The Team"));
        QCOMPARE(signature.subtitle, QString("Kind regards, The Team"));
        QCOMPARE(signature.icon, QString("glyph:text"));
        QCOMPARE(withId(items, "item:Essay").value, longText);
        QCOMPARE(withId(items, "item:Essay").subtitle, longText.left(80));

        // Neither a colon nor a slash makes text an address or a file.
        QCOMPARE(withId(items, "item:Reminder").kind, Item::Text);
        QCOMPARE(withId(items, "item:Gone").kind, Item::Text);
    }

    void aCustomWordIsTextEvenWhereAFileHasItsName() {
        file("todo");
        const QString before = QDir::currentPath();
        const auto back = qScopeGuard([&] { QDir::setCurrent(before); });
        QVERIFY(QDir::setCurrent(m_directory->path()));

        // What an item is must not depend on where Bonito was started from.
        const Item item = Sources::custom({{"Reminder", "todo"}}).first();
        QCOMPARE(item.kind, Item::Text);
        QCOMPARE(item.value, QString("todo"));
    }

    void emojiComeFromOmarchysList() {
        const QList<Item> emoji = Sources::emoji(R"([
            {"e": "😀", "k": "grinning face smile"},
            {"e": "\ud83d\udc1f", "k": "fish"},
            {"k": "no symbol"},
            {"e": ""}
        ])");
        QCOMPARE(ids(emoji), (QStringList{"emoji:😀", "emoji:🐟"}));

        const Item grinning = emoji.first();
        QCOMPARE(grinning.kind, Item::Emoji);
        QCOMPARE(grinning.title, QString("grinning face smile"));
        QCOMPARE(grinning.value, QString("😀"));
        QCOMPARE(grinning.icon, QString("text:😀"));
        QCOMPARE(grinning.source, QString("emoji"));

        QVERIFY(Sources::emoji("no list at all").isEmpty());
    }

    void clipboardHoldsTextAndImages() {
        const QString picture = file("clips/shot.png", "not really a picture");
        const QJsonArray history{
            QJsonObject{{"type", "text"}, {"text", "first line\n  second line"}, {"capturedAt", "2026-12-19 10:00"}},
            QJsonObject{{"type", "image"}, {"path", picture}, {"mime", "image/png"}, {"capturedAt", "2026-12-19 9:30"}},
        };
        const QList<Item> clips = Sources::clipboard(QJsonDocument(history).toJson());
        QCOMPARE(ids(clips), (QStringList{"clip:0", "clip:1"}));

        const Item text = clips.first();
        QCOMPARE(text.kind, Item::Text);
        QCOMPARE(text.value, QString("first line\n  second line"));
        QCOMPARE(text.title, QString("first line second line"));
        QCOMPARE(text.subtitle, QString("2026-12-19 10:00"));
        QCOMPARE(text.icon, QString("glyph:clipboard"));
        QCOMPARE(text.source, QString("clipboard"));

        const Item image = clips.last();
        QCOMPARE(image.kind, Item::File);
        QCOMPARE(image.value, picture);
        QCOMPARE(image.title, QString("Image"));
        QCOMPARE(image.icon, picture);
        QCOMPARE(image.extra.value("mime").toString(), QString("image/png"));
        QCOMPARE(image.subtitle, QString("2026-12-19 9:30"));
        QCOMPARE(image.source, QString("clipboard"));
    }

    void clipboardShortensLongTextInTheTitleOnly() {
        const QString copied = QString("0123456789").repeated(50);
        const QJsonArray history{QJsonObject{{"type", "text"}, {"text", copied}}};
        const Item clip = Sources::clipboard(QJsonDocument(history).toJson()).first();
        QCOMPARE(clip.title, copied.left(200));
        QCOMPARE(clip.value, copied);
    }

    void clipboardIdsAreThePlacesInTheHistory() {
        // What can't be shown is left out without the rest moving up, so an
        // id still says which entry of the history it is.
        const QJsonArray history{QJsonObject{{"type", "text"}, {"text", "one"}},
                                 QJsonObject{{"type", "text"}, {"text", "  \n\t"}},
                                 QJsonObject{{"type", "image"}, {"path", at("clips/gone.png")}, {"mime", "image/png"}},
                                 QJsonObject{{"type", "files"}, {"text", "unknown kind"}},
                                 QJsonObject{{"type", "text"}, {"text", "five"}}};
        QCOMPARE(ids(Sources::clipboard(QJsonDocument(history).toJson())), (QStringList{"clip:0", "clip:4"}));
        QVERIFY(Sources::clipboard("no history at all").isEmpty());
    }

    // ------------------------------------------------------------ scripts

    void scriptHeaderDeclaresWhatTheScriptIs() {
        const QString path = executable("scripts/resize.sh", "#!/bin/bash\n"
                                                             "# @bonito.name Resize Images\n"
                                                             "# @bonito.subtitle Shrinks pictures to 1200 pixels\n"
                                                             "# @bonito.icon image-x-generic\n"
                                                             "# @bonito.mode background\n"
                                                             "# @bonito.input stdin\n"
                                                             "# @bonito.input-required true\n"
                                                             "# @bonito.input-option Small\n"
                                                             "# @bonito.input-option Extra Large\n"
                                                             "# @bonito.output files\n"
                                                             "\n"
                                                             "echo resized\n");
        const Item script = Sources::script(path);
        QVERIFY(script.isValid());
        QCOMPARE(script.kind, Item::Script);
        QCOMPARE(script.id, "script:" + path);
        QCOMPARE(script.value, path);
        QCOMPARE(script.source, QString("scripts"));
        QCOMPARE(script.title, QString("Resize Images"));
        QCOMPARE(script.subtitle, QString("Shrinks pictures to 1200 pixels"));
        QCOMPARE(script.icon, QString("image-x-generic"));
        // The file's own name finds it too, whatever it calls itself.
        QCOMPARE(script.keys, QStringList{"resize.sh"});
        QCOMPARE(script.extra.value("input").toString(), QString("stdin"));
        QCOMPARE(script.extra.value("required").toBool(), true);
        QCOMPARE(script.extra.value("options").toStringList(), (QStringList{"Small", "Extra Large"}));
        QCOMPARE(script.extra.value("output").toString(), QString("files"));
        QCOMPARE(script.extra.value("background").toBool(), true);
    }

    void tunaScriptsAreReadLikeBonitosOwn() {
        const Item script = Sources::script(executable("scripts/shout.sh", "#!/bin/bash\n"
                                                                          "# @tuna.name Shout\n"
                                                                          "# @tuna.input stdin-required\n"
                                                                          "# @tuna.output text\n"
                                                                          "tr a-z A-Z\n"));
        QCOMPARE(script.title, QString("Shout"));
        QCOMPARE(script.extra.value("input").toString(), QString("stdin"));
        QCOMPARE(script.extra.value("required").toBool(), true);
        QCOMPARE(script.extra.value("output").toString(), QString("text"));
    }

    void raycastScriptCommandsAreReadForWhatTheyShare() {
        const QString path = executable("scripts/define.sh", "#!/bin/bash\n"
                                                             "# Required parameters:\n"
                                                             "# @raycast.schemaVersion 1\n"
                                                             "# @raycast.title Define Word\n"
                                                             "# @raycast.mode fullOutput\n"
                                                             "# Optional parameters:\n"
                                                             "# @raycast.icon 📖\n"
                                                             "# @raycast.argument1 { \"type\": \"text\", \"placeholder\": \"Word\" }\n"
                                                             "# @raycast.packageName Dictionary\n"
                                                             "dict \"$1\"\n");
        const Item script = Sources::script(path);
        QCOMPARE(script.title, QString("Define Word"));
        QCOMPARE(script.subtitle, QString("Dictionary"));
        QCOMPARE(script.icon, QString("text:📖"));
        QCOMPARE(script.extra.value("input").toString(), QString("arguments"));
        QCOMPARE(script.extra.value("required").toBool(), true);
        QCOMPARE(script.extra.value("placeholder").toString(), QString("Word"));
        QCOMPARE(script.extra.value("output").toString(), QString("text"));
        QCOMPARE(script.extra.value("background").toBool(), false);
    }

    void raycastModesSayWhereTheOutputGoes_data() {
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<QString>("output");
        QTest::addColumn<bool>("background");
        QTest::addColumn<QString>("input");
        QTest::newRow("silent") << QByteArray("# @raycast.mode silent\n") << "text" << true << "none";
        QTest::newRow("compact") << QByteArray("# @raycast.mode compact\n") << "text" << true << "none";
        QTest::newRow("inline") << QByteArray("# @raycast.mode inline\n") << "text" << false << "none";
        QTest::newRow("optional dropdown")
            << QByteArray("# @raycast.mode silent\n"
                          "# @raycast.argument1 {\"type\":\"dropdown\",\"optional\":true,\"data\":[{\"title\":\"A\",\"value\":\"a\"},{\"title\":\"B\",\"value\":\"b\"}]}\n")
            << "text" << true << "arguments";
        // Bonito's own word wins over Raycast's.
        QTest::newRow("bonito overrides") << QByteArray("# @raycast.mode fullOutput\n# @bonito.output none\n") << "none" << false << "none";
    }

    void raycastModesSayWhereTheOutputGoes() {
        QFETCH(QByteArray, header);
        QFETCH(QString, output);
        QFETCH(bool, background);
        QFETCH(QString, input);
        const Item script = Sources::script(executable("scripts/mode.sh", "#!/bin/bash\n# @raycast.title Mode\n" + header));
        QCOMPARE(script.extra.value("output").toString(), output);
        QCOMPARE(script.extra.value("background").toBool(), background);
        QCOMPARE(script.extra.value("input").toString(), input);
        if (QByteArray(QTest::currentDataTag()) == "optional dropdown") {
            QCOMPARE(script.extra.value("required").toBool(), false);
            QCOMPARE(script.extra.value("options").toStringList(), (QStringList{"a", "b"}));
        }
    }

    void scriptIconIsAThemeIconAPictureOrACharacter() {
        file("scripts/pictures/fish.png", "not really a picture");
        QCOMPARE(Sources::script(executable("scripts/a.sh", "#!/bin/sh\n# @bonito.icon pictures/fish.png\n")).icon,
                 at("scripts/pictures/fish.png"));
        QCOMPARE(Sources::script(executable("scripts/b.sh", "#!/bin/sh\n# @bonito.icon org.gnome.Nautilus\n")).icon,
                 QString("org.gnome.Nautilus"));
        QCOMPARE(Sources::script(executable("scripts/c.sh", "#!/bin/sh\n# @bonito.icon missing/fish.png\n")).icon,
                 QString("glyph:script"));
        QCOMPARE(Sources::script(executable("scripts/d.sh", "#!/bin/sh\n# @raycast.icon https://example.com/i.png\n")).icon,
                 QString("glyph:script"));
    }

    // ------------------------------------------------------------ themes

    void themesAreNamedAsOmarchyNamesThemAndShowTheirPreview() {
        file("user/tokyo-night/colors.toml");
        file("user/tokyo-night/preview.png", "not really a picture");
        file("system/tokyo-night/preview.png", "not really a picture");
        file("system/catppuccin-latte/colors.toml");
        const QList<Item> themes = Sources::themes({"catppuccin-latte", "tokyo-night", ""}, {at("user"), at("system")}, "tokyo-night");
        QCOMPARE(themes.size(), 2);
        QCOMPARE(themes[0].title, QString("Catppuccin Latte"));
        QCOMPARE(themes[0].id, QString("theme:catppuccin-latte"));
        QCOMPARE(themes[0].kind, Item::Theme);
        QCOMPARE(themes[0].subtitle, QString("Theme"));
        // A theme without a preview draws its own icon.
        QCOMPARE(themes[0].icon, QString("glyph:theme"));
        // The user's copy of a theme is the one in use.
        QCOMPARE(themes[1].icon, at("user/tokyo-night/preview.png"));
        QCOMPARE(themes[1].subtitle, QString("Current Theme"));
        QVERIFY(themes[1].keys.contains("tokyo-night"));
    }

    void scriptWithoutAHeaderIsNamedAfterItsFile() {
        const Item script = Sources::script(executable("scripts/resize-images_fast.sh", "#!/bin/bash\necho resized\n"));
        QVERIFY(script.isValid());
        QCOMPARE(script.title, QString("Resize images fast"));
        QCOMPARE(script.subtitle, QString("Script"));
        QCOMPARE(script.icon, QString("glyph:script"));
        QCOMPARE(script.extra.value("input").toString(), QString("arguments"));
        QCOMPARE(script.extra.value("required").toBool(), false);
        QCOMPARE(script.extra.value("options").toStringList(), QStringList());
        QCOMPARE(script.extra.value("output").toString(), QString("none"));
        QCOMPARE(script.extra.value("background").toBool(), false);
    }

    void scriptTitleStandsInForAName() {
        const QString titled = executable("scripts/titled.sh", "#!/bin/bash\n# @bonito.title Shown Title\n");
        QCOMPARE(Sources::script(titled).title, QString("Shown Title"));

        const QString both = executable("scripts/both.sh", "#!/bin/bash\n"
                                                           "# @bonito.title Shown Title\n"
                                                           "# @bonito.name Given Name\n");
        QCOMPARE(Sources::script(both).title, QString("Given Name"));
    }

    void scriptInputIsArgumentsStdinOrNone_data() {
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<QString>("input");
        QTest::addColumn<bool>("required");
        QTest::newRow("nothing said") << QByteArray() << "arguments" << false;
        QTest::newRow("arguments") << QByteArray("# @bonito.input arguments\n") << "arguments" << false;
        QTest::newRow("stdin") << QByteArray("# @bonito.input stdin\n") << "stdin" << false;
        QTest::newRow("none") << QByteArray("# @bonito.input none\n") << "none" << false;
        QTest::newRow("required on its own") << QByteArray("# @bonito.input-required true\n") << "arguments" << true;
        QTest::newRow("not required") << QByteArray("# @bonito.input-required false\n") << "arguments" << false;
        QTest::newRow("required, in a word") << QByteArray("# @bonito.input required\n") << "arguments" << true;
        QTest::newRow("arguments-required")
            << QByteArray("# @bonito.input arguments-required\n") << "arguments" << true;
        QTest::newRow("stdin-required") << QByteArray("# @bonito.input stdin-required\n") << "stdin" << true;
        QTest::newRow("stdin, required apart")
            << QByteArray("# @bonito.input stdin\n# @bonito.input-required true\n") << "stdin" << true;
        // There is nothing to require of a script that takes no input.
        QTest::newRow("none can't be required")
            << QByteArray("# @bonito.input none\n# @bonito.input-required true\n") << "none" << false;
    }

    void scriptInputIsArgumentsStdinOrNone() {
        QFETCH(QByteArray, header);
        QFETCH(QString, input);
        QFETCH(bool, required);
        const Item script = Sources::script(executable("scripts/tool.sh", "#!/bin/bash\n" + header + "cat\n"));
        QCOMPARE(script.extra.value("input").toString(), input);
        QCOMPARE(script.extra.value("required").toBool(), required);
    }

    void scriptValuesItGotWrongFallBackToTheDefaults() {
        const Item script = Sources::script(executable("scripts/odd.sh", "#!/bin/bash\n"
                                                                         "# @bonito.input banana\n"
                                                                         "# @bonito.output popup\n"
                                                                         "# @bonito.mode sideways\n"
                                                                         "# @bonito.colour blue\n"));
        QVERIFY(script.isValid());
        QCOMPARE(script.extra.value("input").toString(), QString("arguments"));
        QCOMPARE(script.extra.value("output").toString(), QString("none"));
        QCOMPARE(script.extra.value("background").toBool(), false);

        const QString text = executable("scripts/text.sh", "#!/bin/bash\n# @bonito.output text\n");
        QCOMPARE(Sources::script(text).extra.value("output").toString(), QString("text"));
    }

    void scriptHeaderIsTheCommentsItOpensWith() {
        // Comments in the way of whatever language the script is in, with
        // blank lines among them, up to the first line of code.
        const Item script = Sources::script(executable("scripts/mixed", "#!/usr/bin/env node\n"
                                                                        "// @bonito.name From Slashes\n"
                                                                        "\n"
                                                                        "-- @bonito.subtitle From dashes\n"
                                                                        "; @bonito.input stdin\n"
                                                                        "console.log('hello')\n"
                                                                        "// @bonito.icon too-late\n"
                                                                        "// @bonito.output text\n"));
        QCOMPARE(script.title, QString("From Slashes"));
        QCOMPARE(script.subtitle, QString("From dashes"));
        QCOMPARE(script.extra.value("input").toString(), QString("stdin"));
        QCOMPARE(script.icon, QString("glyph:script"));
        QCOMPARE(script.extra.value("output").toString(), QString("none"));
    }

    void scriptIsOnlyWhatCanBeRun() {
        // Marked executable, or opening with the line that says what runs it.
        QVERIFY(Sources::script(executable("scripts/marked", "echo hello\n")).isValid());
        QVERIFY(Sources::script(file("scripts/shebang.py", "#!/usr/bin/env python3\nprint('hello')\n")).isValid());

        QVERIFY(!Sources::script(file("scripts/notes.txt", "# @bonito.name Just Notes\n")).isValid());
        // A compiled program is executable too, but it has no header to read.
        const QByteArray program = QByteArray("\x7f""ELF\x02\x01\x01\x00\x00\x00\x00\x00", 12) + "\n";
        QVERIFY(!Sources::script(executable("scripts/program", program)).isValid());
        QVERIFY(QDir().mkpath(at("scripts/folder")));
        QVERIFY(!Sources::script(at("scripts/folder")).isValid());
        QVERIFY(!Sources::script(at("scripts/missing.sh")).isValid());
    }

    void scriptsListEveryDirectoryInNameOrder() {
        const QString beta = executable("first/beta.sh", "#!/bin/bash\n");
        const QString alpha = executable("first/Alpha.sh", "#!/bin/bash\n");
        file("first/readme.md", "Notes about these scripts.\n");
        executable("first/.hidden.sh", "#!/bin/bash\n");
        executable("first/nested/deeper.sh", "#!/bin/bash\n");
        const QString other = executable("second/another.sh", "#!/bin/bash\n");

        QCOMPARE(ids(Sources::scripts({at("first"), at("no-such-directory"), at("second")})),
                 (QStringList{"script:" + alpha, "script:" + beta, "script:" + other}));
    }

    // ------------------------------------------------------------ windows

    void windowsAreListedMostRecentlyFocusedFirst() {
        QCOMPARE(ids(Sources::windows(clients)),
                 (QStringList{"window:0x55d0b2", "window:0x55d0a1", "window:0x55d0d4"}));

        // A client that doesn't say when it was focused comes after those that do.
        QCOMPARE(ids(Sources::windows(R"([
            {"address": "0x1", "class": "first", "title": "First"},
            {"address": "0x2", "class": "second", "title": "Second", "focusHistoryID": 7}
        ])")),
                 (QStringList{"window:0x2", "window:0x1"}));
        QVERIFY(Sources::windows("hyprctl: no instance").isEmpty());
    }

    void windowsLeaveOutUnmappedClients() {
        const QStringList listed = ids(Sources::windows(clients));
        // Unmapped is a window that isn't shown yet or any more, and one
        // without an address couldn't be focused.
        QVERIFY(!listed.contains("window:0x55d0c3"));
        QVERIFY(!listed.contains("window:"));
        // Hidden ones stay in: a window behind another in its group is
        // hidden, and can still be switched to.
        QVERIFY(listed.contains("window:0x55d0d4"));
    }

    void windowDescribesItsClient() {
        const QList<Item> windows = Sources::windows(clients);
        const Item firefox = withId(windows, "window:0x55d0a1");
        QCOMPARE(firefox.kind, Item::Window);
        QCOMPARE(firefox.value, QString("0x55d0a1"));
        QCOMPARE(firefox.title, QString("Omarchy Manual - Mozilla Firefox"));
        QCOMPARE(firefox.subtitle, QString("firefox · Workspace 2"));
        QCOMPARE(firefox.keys, QStringList{"firefox"});
        QCOMPARE(firefox.icon, QString("glyph:window"));
        QCOMPARE(firefox.source, QString("windows"));
        QCOMPARE(firefox.extra.value("class").toString(), QString("firefox"));
        QCOMPARE(firefox.extra.value("initialClass").toString(), QString("firefox-esr"));

        // A window without a title goes by its application.
        QCOMPARE(withId(windows, "window:0x55d0b2").title, QString("Alacritty"));
        const Item bare = Sources::windows(R"([{"address": "0x9", "class": "kitty", "title": "shell"}])").first();
        QCOMPARE(bare.subtitle, QString("kitty"));
    }

    // -------------------------------------------- what Bonito itself adds

    void contextHoldsThePlaceholders() {
        const QList<Item> context = Sources::context();
        QCOMPARE(ids(context), (QStringList{"meta:selection", "meta:clipboard", "meta:download"}));
        QCOMPARE(titles(context), (QStringList{"Current Selection", "Current Clipboard", "Last Download"}));
        for (const Item &item : context) {
            QCOMPARE(item.kind, Item::Meta);
            QCOMPARE(item.id, "meta:" + item.value);
            QCOMPARE(item.source, QString("context"));
            QVERIFY(!item.subtitle.isEmpty());
        }
    }

    void commandsAreWhatBonitoItselfCanDo() {
        const QList<Item> commands = Sources::commands();
        QCOMPARE(ids(commands), (QStringList{"bonito:rescan", "bonito:config", "bonito:shortcuts", "bonito:quit", "bonito:color"}));
        QCOMPARE(titles(commands),
                 (QStringList{"Rescan Sources", "Open Configuration File", "Keyboard Shortcuts", "Quit Bonito", "Color Picker"}));
        for (const Item &item : commands) {
            QCOMPARE(item.kind, Item::Command);
            QCOMPARE(item.value, item.id);
            QCOMPARE(item.subtitle, QString("Bonito"));
            QCOMPARE(item.source, QString("commands"));
        }
    }

    void catalogIsASourceToEnter() {
        const Item emoji = Sources::catalog("emoji");
        QCOMPARE(emoji.kind, Item::Catalog);
        QCOMPARE(emoji.id, QString("catalog:emoji"));
        QCOMPARE(emoji.value, QString("emoji"));
        QCOMPARE(emoji.title, QString("Emoji"));
        QCOMPARE(emoji.subtitle, QString("Source"));
        QCOMPARE(emoji.icon, QString("glyph:catalog"));
        QCOMPARE(emoji.source, QString("catalogs"));

        QCOMPARE(Sources::catalog("applications").title, QString("Applications"));
        QCOMPARE(Sources::catalog("omarchy").title, QString("Omarchy Menu"));
        QCOMPARE(Sources::catalog("windows").title, QString("Open Windows"));
        QCOMPARE(Sources::catalog("links").title, QString("Smart Links"));
        QCOMPARE(Sources::catalog("clipboard").title, QString("Clipboard History"));
        QCOMPARE(Sources::catalog("scripts").title, QString("Scripts"));
    }

    void catalogOfAnUnknownSourceIsInvalid() {
        QVERIFY(!Sources::catalog("nonsense").isValid());
        QVERIFY(!Sources::catalog(QString()).isValid());
        // Files are searched and walked from a folder, never entered as a list.
        QVERIFY(!Sources::catalog("files").isValid());
    }

    void shortenedPutsATildeForTheHomeDirectory() {
        Sources::setHome("/home/tuna");
        QCOMPARE(Sources::shortened("/home/tuna"), QString("~"));
        QCOMPARE(Sources::shortened("/home/tuna/notes/today.md"), QString("~/notes/today.md"));
        // A neighbour whose name merely starts the same way isn't inside it.
        QCOMPARE(Sources::shortened("/home/tunafish/notes"), QString("/home/tunafish/notes"));
        QCOMPARE(Sources::shortened("/etc/hosts"), QString("/etc/hosts"));
    }

    void shortenedFallsBackToTheRealHomeDirectory() {
        const Environment home("HOME", "/home/somebody");
        Sources::setHome(QString());
        QCOMPARE(Sources::shortened("/home/somebody/notes"), QString("~/notes"));
        QCOMPARE(Sources::shortened("/home/tuna/notes"), QString("/home/tuna/notes"));
    }
};

QTEST_GUILESS_MAIN(SourcesTests)
#include "sources_tests.moc"
