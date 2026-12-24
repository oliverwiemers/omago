// Desktop entries as Omarchy's launcher reads them, and the window keys that
// find an app's open window (omacast's tests/rootsearch.test.js "app windows").
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "apps.h"
#include "support.h"

namespace {

const QByteArray chromium = R"([Desktop Entry]
Version=1.0
Name=Chromium
Name[de]=Chromium-Webbrowser
GenericName=Web Browser
GenericName[de]=Webbrowser
Keywords=browser;internet\;web;
Exec=/usr/bin/chromium %U
Icon=chromium
Type=Application
StartupWMClass=chromium
Actions=new-window;new-private-window;broken;

[Desktop Action new-window]
Name=New Window
Name[de]=Neues Fenster
Exec=/usr/bin/chromium

[Desktop Action new-private-window]
Name=New Incognito Window
Exec=/usr/bin/chromium --incognito

[Desktop Action broken]
Name=Without Exec
)";

Apps::Entry entry(const QByteArray &contents, const QString &id = "app", const QString &language = "en",
                  const QStringList &desktops = {"Hyprland"}) {
    return Apps::parse(contents, id, "/apps/" + id + ".desktop", language, desktops).value_or(Apps::Entry{});
}

} // namespace

class AppsTests : public QObject {
    Q_OBJECT

private slots:
    void anEntryHasItsNamesKeywordsAndActions() {
        const Apps::Entry app = entry(chromium, "chromium");
        QCOMPARE(app.name, QString("Chromium"));
        QCOMPARE(app.genericName, QString("Web Browser"));
        QCOMPARE(app.keywords, (QStringList{"browser", "internet;web"}));
        QCOMPARE(app.startupClass, QString("chromium"));
        QCOMPARE(app.actions.size(), 2);
        QCOMPARE(app.actions[0].id, QString("new-window"));
        QCOMPARE(app.actions[1].name, QString("New Incognito Window"));
        QCOMPARE(app.actions[1].exec, QString("/usr/bin/chromium --incognito"));
    }

    void namesFollowTheLanguageAndEnglishStillFindsThem() {
        const Apps::Entry app = entry(chromium, "chromium", "de");
        QCOMPARE(app.name, QString("Chromium-Webbrowser"));
        QCOMPARE(app.genericName, QString("Webbrowser"));
        QVERIFY(app.keywords.contains("Chromium"));
        QCOMPARE(app.actions[0].name, QString("Neues Fenster"));
        QCOMPARE(app.actions[1].name, QString("New Incognito Window"));
        QCOMPARE(entry("[Desktop Entry]\nType=Application\nName=A\nName[pt]=Um\nExec=a", "a", "pt-BR").name, QString("Um"));
    }

    void theProgramsOwnNameFindsItToo() {
        const Apps::Entry code = entry("[Desktop Entry]\nType=Application\nName=Visual Studio Code\nExec=env A=1 /usr/bin/code --new %F\n");
        QVERIFY(code.keywords.contains("code"));
    }

    void entriesOmarchyWouldHideAreLeftOut() {
        QVERIFY(!Apps::parse("[Desktop Entry]\nType=Application\nName=A\nNoDisplay=true\n", "a", "", "en", {}));
        QVERIFY(!Apps::parse("[Desktop Entry]\nType=Application\nName=A\nHidden=true\n", "a", "", "en", {}));
        QVERIFY(!Apps::parse("[Desktop Entry]\nType=Link\nName=A\nURL=x\n", "a", "", "en", {}));
        QVERIFY(!Apps::parse("[Desktop Entry]\nType=Application\nName=A\nOnlyShowIn=KDE;\n", "a", "", "en", {"Hyprland"}));
        QVERIFY(Apps::parse("[Desktop Entry]\nType=Application\nName=A\nOnlyShowIn=KDE;Hyprland;\n", "a", "", "en", {"Hyprland"}));
        QVERIFY(!Apps::parse("[Desktop Entry]\nType=Application\nName=A\nNotShowIn=Hyprland;\n", "a", "", "en", {"Hyprland"}));
        QCOMPARE(Apps::hides("avahi-discover\n# a comment\nbvnc.desktop\n\n"), (QStringList{"avahi-discover", "bvnc"}));
    }

    void theFirstEntryOfAnIdWinsAndHidesApply() {
        QTemporaryDir dir;
        const QString user = dir.filePath("home/applications");
        const QString system = dir.filePath("usr/applications");
        Support::write(user + "/masked.desktop", "[Desktop Entry]\nType=Application\nName=Masked\nHidden=true\n");
        Support::write(system + "/masked.desktop", "[Desktop Entry]\nType=Application\nName=System Copy\nExec=m\n");
        Support::write(user + "/zed.desktop", "[Desktop Entry]\nType=Application\nName=Zed\nExec=zed\n");
        Support::write(system + "/zed.desktop", "[Desktop Entry]\nType=Application\nName=Old Zed\nExec=zed\n");
        Support::write(system + "/kde4/okular.desktop", "[Desktop Entry]\nType=Application\nName=Okular\nExec=okular\n");
        Support::write(system + "/avahi.desktop", "[Desktop Entry]\nType=Application\nName=Avahi\nExec=a\n");
        const QList<Apps::Entry> apps = Apps::scan({user, system, dir.filePath("missing")}, {"avahi"}, "en", {});
        QStringList names, ids;
        for (const Apps::Entry &app : apps) {
            names << app.name;
            ids << app.id;
        }
        QCOMPARE(names, (QStringList{"Okular", "Zed"}));
        QCOMPARE(ids, (QStringList{"kde4-okular", "zed"}));
    }

    void execLinesAreSplitAndTheirFieldCodesFilled() {
        // moc can't read a raw string with these quotes, so it is spelled out.
        QCOMPARE(Apps::execArguments("sh -c \"echo \\\"hi\\\" \\$HOME\" %f"),
                 (QStringList{"sh", "-c", "echo \"hi\" $HOME", "%f"}));
        Apps::Entry app;
        app.name = "Viewer";
        app.icon = "viewer";
        app.path = "/apps/viewer.desktop";
        QCOMPARE(Apps::command("viewer %U --name=%c %i --file=%k 100%% %F", app),
                 (QStringList{"viewer", "--name=Viewer", "--icon", "viewer", "--file=/apps/viewer.desktop", "100%"}));
    }

    void aFileIsHandedToTheAppAsItsExecLineAsks() {
        Apps::Entry app;
        app.id = "viewer";
        app.name = "Viewer";
        app.exec = "viewer --one %f --many %F --url %u --name=%f";
        QVERIFY(Apps::takesFiles(app));
        QCOMPARE(Apps::command(app.exec, app, {"/home/ada/My Film.mkv"}),
                 (QStringList{"viewer", "--one", "/home/ada/My Film.mkv", "--many", "/home/ada/My Film.mkv", "--url",
                              "file:///home/ada/My%20Film.mkv", "--name=/home/ada/My Film.mkv"}));
        QCOMPARE(Apps::launchWith(app, "/home/ada/a.pdf"),
                 (QStringList{"uwsm-app", "--", "gtk-launch", "--", "viewer.desktop", "/home/ada/a.pdf"}));
        app.terminal = true;
        app.exec = "nvim %F";
        QCOMPARE(Apps::launchWith(app, "/home/ada/notes.md"), (QStringList{"omarchy-launch-tui", "nvim", "/home/ada/notes.md"}));
        app.exec = "btop";
        QVERIFY(!Apps::takesFiles(app));
        // What it opens, from MimeType.
        QCOMPARE(entry("[Desktop Entry]\nType=Application\nName=Papers\nExec=papers %U\nMimeType=application/pdf;image/tiff;\n")
                     .mimeTypes,
                 (QStringList{"application/pdf", "image/tiff"}));
    }

    void theDefaultAppComesFromTheFirstListThatNamesOne() {
        QTemporaryDir dir;
        Support::write(dir.path() + "/user.list", "[Added Associations]\napplication/pdf=papers.desktop;\n"
                                                  "[Default Applications]\ntext/plain=plain.desktop\n");
        Support::write(dir.path() + "/system.list", "[Default Applications]\napplication/pdf=org.gnome.Papers.desktop;zathura.desktop\n");
        const QStringList files{dir.path() + "/missing.list", dir.path() + "/user.list", dir.path() + "/system.list"};
        QCOMPARE(Apps::defaultFor("application/pdf", files), QString("org.gnome.Papers"));
        QCOMPARE(Apps::defaultFor("text/plain", files), QString("plain"));
        QCOMPARE(Apps::defaultFor("image/png", files), QString());
        // The user's own lists come first.
        qputenv("XDG_CONFIG_HOME", "/cfg");
        qputenv("XDG_DATA_HOME", "/data");
        qputenv("XDG_CONFIG_DIRS", "/etc/xdg");
        qputenv("XDG_DATA_DIRS", "/usr/share");
        qputenv("XDG_CURRENT_DESKTOP", "Hyprland");
        QCOMPARE(Apps::mimeappsFiles(), (QStringList{"/cfg/hyprland-mimeapps.list", "/cfg/mimeapps.list", "/etc/xdg/mimeapps.list",
                                                     "/data/applications/mimeapps.list", "/usr/share/applications/mimeapps.list"}));
    }

    void appsLaunchTheWayOmarchysLauncherDoes() {
        Apps::Entry app = entry(chromium, "chromium");
        QCOMPARE(Apps::launch(app), (QStringList{"uwsm-app", "--", "gtk-launch", "--", "chromium.desktop"}));
        QCOMPARE(Apps::launch(app, app.actions[1]), (QStringList{"uwsm-app", "--", "/usr/bin/chromium", "--incognito"}));
        app.terminal = true;
        app.exec = "btop %f";
        QCOMPARE(Apps::launch(app), (QStringList{"omarchy-launch-tui", "btop"}));
    }

    void windowKeysComeFromTheDesktopIdStartupClassAndWebAppUrl() {
        Apps::Entry sublime;
        sublime.id = "sublime_text";
        sublime.startupClass = "subl";
        QCOMPARE(Apps::windowKeys(sublime), (QStringList{"sublime_text", "subl"}));
        Apps::Entry whatsapp;
        whatsapp.id = "WhatsApp";
        whatsapp.exec = R"(/home/u/.local/bin/chrome-webapp "https://web.whatsapp.com/")";
        QCOMPARE(Apps::windowKeys(whatsapp), (QStringList{"whatsapp", "webapp:web.whatsapp.com"}));
        Apps::Entry chat;
        chat.id = "Chat";
        chat.exec = "omarchy-launch-webapp https://app.parlichat.com/chats";
        QCOMPARE(Apps::windowKeys(chat), (QStringList{"chat", "webapp:app.parlichat.com/chats"}));
        Apps::Entry firefox;
        firefox.id = "firefox";
        firefox.exec = "firefox https://example.com";
        QCOMPARE(Apps::windowKeys(firefox), QStringList{"firefox"});
        QCOMPARE(Apps::windowClassKeys("chrome-discord.com__channels_@me-Profile_1"),
                 (QStringList{"chrome-discord.com__channels_@me-profile_1", "webapp:discord.com/channels/@me"}));
        QCOMPARE(Apps::windowClassKeys("chrome-web.whatsapp.com__-Default"),
                 (QStringList{"chrome-web.whatsapp.com__-default", "webapp:web.whatsapp.com"}));
        QCOMPARE(Apps::windowClassKeys("brave-app.parlichat.com__chats-Default"),
                 (QStringList{"brave-app.parlichat.com__chats-default", "webapp:app.parlichat.com/chats"}));
    }

    void theMostRecentlyFocusedMappedWindowIsPicked() {
        const QJsonArray clients{
            QJsonObject{{"class", "firefox"}, {"address", "0xa"}, {"focusHistoryID", 3}, {"mapped", true}},
            QJsonObject{{"class", "Firefox"}, {"address", "0xb"}, {"focusHistoryID", 1}, {"mapped", true}},
            QJsonObject{{"class", "firefox"}, {"address", "0xc"}, {"focusHistoryID", 0}, {"mapped", false}},
            QJsonObject{{"class", "chrome-web.whatsapp.com__-Default"}, {"address", "0xd"}, {"focusHistoryID", 2}, {"mapped", true}},
        };
        QCOMPARE(Apps::findWindow(clients, {"firefox"}), QString("0xb"));
        QCOMPARE(Apps::findWindow(clients, {"whatsapp", "webapp:web.whatsapp.com"}), QString("0xd"));
        QCOMPARE(Apps::findWindow(clients, {"signal-desktop"}), QString());
        QCOMPARE(Apps::findWindow(clients, {}), QString());
    }

    void theSourceSeesAnAppInstalledLater() {
        QTemporaryDir dir;
        const QString apps = dir.filePath("applications");
        QDir().mkpath(apps);
        Support::write(dir.filePath("hides"), "hidden\n");
        AppSource source({apps}, dir.filePath("hides"));
        QVERIFY(source.entries().isEmpty());
        QSignalSpy changed(&source, &AppSource::changed);
        Support::write(apps + "/tide.desktop", "[Desktop Entry]\nType=Application\nName=Tide\nExec=tide\n");
        Support::write(apps + "/hidden.desktop", "[Desktop Entry]\nType=Application\nName=Hidden\nExec=h\n");
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 3000);
        QCOMPARE(source.entries().size(), 1);
        QVERIFY(source.entry("tide"));
        QVERIFY(!source.entry("hidden"));
    }
};

QTEST_GUILESS_MAIN(AppsTests)
#include "apps_tests.moc"
