// omago-daemon: the launcher's window, kept running so the key binding finds
// it there. `omago` (client.h) starts it and passes it its words.

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <cstdio>
#include <memory>

#include "apps.h"
#include "backend.h"
#include "client.h"
#include "clipboardstore.h"
#include "emojistore.h"
#include "importer.h"
#include "clipboardwatcher.h"
#include "config.h"
#include "bookmarks.h"
#include "demo.h"
#include "doctor.h"
#include "media.h"
#include "files.h"
#include "transfer.h"
#include "hyprland.h"
#include "icons.h"
#include "ipc.h"
#include "jsonstore.h"
#include "launcher.h"
#include "pick.h"
#include "omarchymenu.h"
#include "exchangerates.h"
#include "paths.h"
#include "scriptsource.h"
#include "quicklinks.h"
#include "snippets.h"
#include "platform.h"
#include "stores.h"
#include "submap.h"
#include "surface.h"
#include "theme.h"
#include "themes.h"
#include "translator.h"
#include "windowmanager.h"

namespace {

int answer(const Client::Reply &reply) {
    if (!reply.message.isEmpty())
        std::fprintf(reply.ok ? stdout : stderr, reply.ok ? "%s\n" : "omago: %s\n", qPrintable(reply.message));
    return reply.ok ? 0 : 1;
}

// `omarchy agent look app` runs the app offscreen with these set, to see the
// window without a display: size it to OMARCHY_LOOK_SIZE when given, press
// the keys in OMARCHY_LOOK_KEYS, save it once it has settled, and quit. A key
// that is one of the window's Shortcuts goes through it; any other is typed
// into the window, as the keyboard would.
void look(QGuiApplication &app, QQuickWindow *window, const QString &shot) {
    const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
    if (size.size() == 2)
        window->resize(size[0].toInt(), size[1].toInt());
    const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
    for (int i = 0; i < keys.size(); ++i) {
        QTimer::singleShot(800 + i * 300, &app, [window, name = keys[i]] {
            const QKeySequence key(name);
            for (QObject *shortcut : window->findChildren<QObject *>()) {
                if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                    && shortcut->property("enabled").toBool()) {
                    const QVariantList sequences = shortcut->property("sequences").toList();
                    bool matches = QKeySequence(shortcut->property("sequence").toString()) == key;
                    for (const QVariant &sequence : sequences)
                        matches = matches || QKeySequence(sequence.toString()) == key;
                    if (matches) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        return;
                    }
                }
            }
            if (key.isEmpty())
                return;
            const QKeyCombination combination = key[0];
            const QString text = name.size() == 1 ? name : combination.key() == Qt::Key_Space ? QStringLiteral(" ") : QString();
            QKeyEvent press(QEvent::KeyPress, combination.key(), combination.keyboardModifiers(), text);
            QKeyEvent release(QEvent::KeyRelease, combination.key(), combination.keyboardModifiers(), text);
            QCoreApplication::sendEvent(window, &press);
            QCoreApplication::sendEvent(window, &release);
        });
    }
    const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
    QTimer::singleShot(800 + int(keys.size()) * 300 + delay, &app, [window, shot] {
        window->grabWindow().save(shot);
        QCoreApplication::exit(0);
    });
}

} // namespace

int main(int argc, char *argv[]) {
    QStringList words;
    bool demo = false;
    for (int i = 1; i < argc; ++i) {
        const QString word = QString::fromLocal8Bit(argv[i]);
        if (word == "--demo")
            demo = true;
        else
            words << word;
    }
    if (words.isEmpty())
        words << "toggle";
    const QString command = words.constFirst();
    const bool looking = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    // A pick started here (the demo, a look) brings its lines on standard
    // input, as the client does; a look picks from made-up ones.
    if (command == "pick") {
        QByteArray input;
        if (looking) {
            input = Demo::pickInput(words.contains("--files") || words.contains("-f"));
        } else {
            QFile in;
            if (in.open(stdin, QIODevice::ReadOnly))
                input = in.readAll();
        }
        QString error;
        words = Client::pickWords(words.mid(1), input, looking ? Demo::PickFolder : QDir::currentPath(), &error);
        if (words.isEmpty()) {
            if (!error.isEmpty())
                std::fprintf(stderr, "omago: %s\n", qPrintable(error));
            return error.isEmpty() ? 1 : 2;
        }
    }

    // One daemon at a time: the lock is held for as long as it runs. Whoever
    // finds it taken passes its words on to the one that has it.
    std::unique_ptr<QLockFile> lock;
    if (!looking) {
        lock = std::make_unique<QLockFile>(Client::lockPath(demo));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0)) {
            if (command == "daemon")
                return 0;
            Client::Reply reply;
            for (int attempt = 0; attempt < 100; ++attempt) {
                if (Client::send(Client::socketPath(demo), words, &reply, command == "pick" ? -1 : 3000))
                    return answer(reply);
                QThread::msleep(30);
            }
            std::fputs("omago: another Omago is starting but does not answer\n", stderr);
            return 1;
        }
    }

    // The window is a transparent surface with a card drawn in it.
    QQuickWindow::setDefaultAlphaBuffer(true);
    QGuiApplication app(argc, argv);
    app.setApplicationName("omago");
    app.setApplicationVersion(OMAGO_VERSION);
    // Matches the window to omago.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("omago");
    app.setWindowIcon(QIcon::fromTheme("omago", QIcon(":/omago.svg")));
    // Hidden is not gone: it stays for the next keypress.
    app.setQuitOnLastWindowClosed(false);
    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    Icons icons;

    // The demo swaps the machine for a made-up one: its own folders, its own
    // Hyprland, nothing started, nothing read from the user's config.
    QTemporaryDir demoDirectory;
    const Paths paths = demo ? Paths::under(demoDirectory.path()) : Paths::standard();
    std::unique_ptr<FakeHyprland> madeUp;
    if (demo) {
        QDir().mkpath(demoDirectory.path() + "/hypr");
        madeUp = Demo::hyprland(demoDirectory.path() + "/hypr");
    }
    Hyprland hyprland(demo ? demoDirectory.path() + "/hypr" : Hyprland::defaultDirectory());

    // What the root search lists: the apps, Omarchy's menu, and what the
    // user set (commands.json) and Omago learned (frecency.json). The demo
    // reads a made-up desktop written into its folder, and its stage starts
    // nothing.
    SystemPlatform system;
    Demo::Stage stage;
    Platform *platform = demo ? static_cast<Platform *>(&stage) : &system;
    const Demo::Files made = demo ? Demo::populate(demoDirectory.path(), paths) : Demo::Files();
    const QString omarchy = qEnvironmentVariable("OMARCHY_PATH", "/usr/share/omarchy");
    AppSource apps(demo ? made.applications : Apps::directories(),
                   demo ? made.hides : omarchy + "/default/omarchy/launcher.hides");
    MenuSource menu(demo ? made.menu : MenuSource::standardFiles(), platform);
    auto followLanguage = [&] {
        apps.setLanguage(translator.language());
        menu.setLanguage(translator.language());
    };
    followLanguage();
    QObject::connect(&translator, &Translator::changed, &app, followLanguage);
    CommandStore commands(paths.config);
    FrecencyStore frecency(paths.data);
    CalculatorStore calculator(paths.data);
    ExchangeRates rates(platform, paths.cache);
    JsonStore state(paths.data, paths.database() + "/state.json", 1);
    const QString runtime = demo ? demoDirectory.path() + "/runtime"
                                 : QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    WindowManager windows(&hyprland, demo ? made.workspaces : WindowManager::defaultWorkspacesFile());
    ThemeSource themes(platform, demo ? made.themeName : ThemeSource::defaultCurrentFile());
    ClipboardStore clipboard(paths.data);
    EmojiStore emoji(paths.data);
    // The scripts folder is made, empty and private, so it is there to find.
    Private::makeDirectory(paths.config, paths.scripts());
    ScriptSource scripts(paths.scripts());
    // Snippets hold the user's own text: their folder is private too.
    Private::makeDirectory(paths.config, paths.snippets());
    SnippetSource snippets(paths.snippets());
    QuicklinkStore quicklinks(paths.config);
    // The browsers' bookmarks, read from where each keeps them: the
    // demo's made-up ones from its own folder. Their databases are copied
    // into Omago's private runtime folder to be read; the icons are kept
    // in its cache, private too.
    const QString favicons = paths.cache + "/favicons";
    Private::makeDirectory(paths.cache, favicons);
    BookmarkSource bookmarks(demo ? made.home : QDir::homePath(),
                             demo ? made.configHome : QFileInfo(paths.config).absolutePath(), runtime + "/omago", favicons);
    // The home folder's index, kept in Omago's cache, and what GTK apps
    // opened lately: the demo's made-up home and its own list. Pictures of
    // PDFs and videos are made into the cache too; a file manager's are
    // looked up in the shared thumbnail cache, but not for the demo.
    const QString cacheHome = QFileInfo(paths.cache).absolutePath();
    const QString home = demo ? made.home : QDir::homePath();
    FileIndex files(home, paths.cache + "/files.idx",
                    demo ? made.recentFile : QFileInfo(paths.data).absolutePath() + "/recently-used.xbel");
    Thumbnailer thumbnails(paths.cache, demo ? QString() : cacheHome);
    // The media players on the session bus; the demo's are made up.
    MediaPlayers media;
    if (demo)
        media.setPlayers(Demo::players());
    else
        media.watch(QDBusConnection::sessionBus());
    Backend backend({&apps, &menu, &commands, &frecency, &calculator, &rates, &windows, &themes, &clipboard, &emoji, &scripts,
                     &snippets, &quicklinks, &bookmarks, &files, &thumbnails, &media},
                    platform, &hyprland, runtime);
    if (demo) {
        backend.setProgramPath(made.programs);
        backend.setMimeapps(made.mimeapps);
        backend.setProcessRoot(made.processes);
    }
    backend.setClientPath(Client::clientPath());
    QObject::connect(&backend, &Backend::failed, &app,
                     [](const QString &message) { qWarning("omago: %s", qPrintable(message)); });
    // The demo's history is made up and never watches the real clipboard.
    ClipboardWatcher watcher(clipboard.directory());
    QObject::connect(&watcher, &ClipboardWatcher::captured, &backend, &Backend::recordClipboard);
    QObject::connect(&watcher, &ClipboardWatcher::failed, &backend, &Backend::failed);

    ConfigStore config(paths.configFile());
    Launcher launcher;
    auto configure = [&] {
        launcher.setConfig(config.config(), config.problems());
        watcher.setEnabled(!demo && config.config().clipboardHistory);
        for (const QString &problem : config.problems())
            qWarning("omago: %s", qPrintable(problem));
    };
    configure();
    QObject::connect(&config, &ConfigStore::changed, &app, configure);
    launcher.setStateStore(&state);
    backend.rebuild();
    launcher.setBackend(&backend);
    QObject::connect(&translator, &Translator::changed, &launcher, &Launcher::retranslate);

    // On Wayland the launcher is a layer over the whole screen, above the
    // windows. Anywhere else, and for the offscreen look, it is an ordinary
    // window with a made-up backdrop behind the card.
    const bool overlay = !looking && QGuiApplication::platformName() == "wayland";

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.addImageProvider("icon", new IconProvider);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("icons", &icons);
    engine.rootContext()->setContextProperty("launcher", &launcher);
    engine.rootContext()->setContextProperty("overlay", overlay);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window)
        return 1;

    std::unique_ptr<LayerRole> role;
    if (overlay)
        role = std::make_unique<LayerRole>(window);
    // OMAGO_SURFACE=remap maps the surface on every show instead, to compare.
    const Surface::Mode mode = qEnvironmentVariable("OMAGO_SURFACE") == "remap" ? Surface::Mode::Remap
                                                                                : Surface::Mode::KeepMapped;
    // The demo's made-up monitors have nothing to do with the real ones the
    // window is on, so it stays on the one the compositor picks.
    Surface surface(window, role.get(), demo ? nullptr : &hyprland, mode);
    launcher.setSurface(&surface);
    // Super+J/K inside Omago's own submap while Super is held, when the
    // user's config has one.
    Submap submap(demo ? nullptr : &hyprland);
    submap.watch(window);
    QObject::connect(&launcher, &Launcher::shownChanged, &submap, [&launcher, &submap] { submap.setShown(launcher.shown()); });
    // Switch Windows follows Hyprland's events only while it can be seen.
    QObject::connect(&launcher, &Launcher::shownChanged, &windows, [&launcher, &windows] { windows.setWatching(launcher.shown()); });
    // A window focused from the launcher keeps the keyboard only once
    // Omago's layer has let go of it.
    backend.setKeyboardRelease([&surface](std::function<void()> then) { surface.whenKeyboardReleased(std::move(then)); });

    // exit() rather than quit(): quitting asks every window to close first,
    // and this window answers a close by hiding, which would call it off.
    auto leave = [] { QCoreApplication::exit(0); };
    // A demo in front has no key binding to bring it back, so hiding ends
    // it. A pick's ends with its answer.
    if (demo && command != "daemon" && command != "pick" && !looking) {
        QObject::connect(&launcher, &Launcher::shownChanged, &app, [&launcher, leave] {
            if (!launcher.shown())
                leave();
        }, Qt::QueuedConnection);
    }

    auto handle = [&](const Ipc::Request &request) -> Ipc::Reply {
        const QString what = request.words.value(0);
        if (what == "run") {
            const QString error = launcher.run(request.words.value(1), request.clock, request.words.mid(2));
            return {error.isEmpty(), error};
        }
        if (what == "deeplink") {
            const QString error = launcher.openLink(request.words.value(1), request.clock);
            return {error.isEmpty(), error};
        }
        if (what == "import") {
            // The demo's stores are made up and thrown away.
            if (demo)
                return {false, QStringLiteral("the demo imports nothing; it runs apart from your own Omago")};
            const QString kind = request.words.value(1);
            if (kind == "snippets" || kind == "quicklinks") {
                const QString path = request.words.value(2);
                const Transfer::Report report = kind == "snippets" ? Transfer::importSnippets(path, &snippets)
                                                                   : Transfer::importQuicklinks(path, &quicklinks);
                return {report.read, Transfer::summary(report, kind, path)};
            }
            const QString folder = request.words.size() > 2 ? request.words[2] : Import::omacastFolder();
            const Import::Report report = Import::omacast(folder, {&commands, &frecency, &calculator, &clipboard, &emoji},
                                                          QDateTime::currentMSecsSinceEpoch());
            return {report.found, Import::summary(report, folder)};
        }
        // The user's snippets or quicklinks, for Raycast or espanso, to
        // standard output.
        if (what == "export") {
            QString text = request.words.value(1) == "quicklinks"
                               ? QString::fromUtf8(Transfer::toRaycastQuicklinks(quicklinks.links()))
                           : request.words.value(2) == "espanso"
                               ? Transfer::toEspanso(snippets.snippets())
                               : QString::fromUtf8(Transfer::toRaycastSnippets(snippets.snippets()));
            while (text.endsWith('\n'))
                text.chop(1);
            return {true, text};
        }
        // A view by name (a key binding's `omago toggle clipboard`): opened
        // over the root, or hidden when it is what's in front.
        const QString view = request.words.value(1);
        if ((what == "toggle" || what == "show") && !view.isEmpty()) {
            const QString id = Client::viewCommand(view);
            if (id.isEmpty())
                return {false, QStringLiteral("there is no view '%1'").arg(view)};
            if (what == "toggle" && launcher.shown() && launcher.viewKind() == view && launcher.depth() == 1) {
                launcher.hide();
                return {};
            }
            const QString error = launcher.run(id, request.clock);
            return {error.isEmpty(), error};
        }
        // A reminder went off (`omago reminder <unit>`, run by its timer).
        if (what == "reminder") {
            if (!backend.remind(request.words.value(1)))
                return {false, QStringLiteral("there is no reminder '%1'").arg(request.words.value(1))};
            return {};
        }
        if (what == "selection") {
            // The made-up desktop's selection is made up too; its windows
            // aren't there to be sent a copy shortcut.
            launcher.openSelection(request.clock, !demo && config.config().selectionCopyFallback);
            return {};
        }
        if (what == "toggle")
            launcher.toggle(request.clock);
        else if (what == "show")
            launcher.show(request.clock);
        else if (what == "hide")
            launcher.hide();
        else if (what == "quit")
            QTimer::singleShot(0, &app, leave);
        else if (what == "call") {
            const QString method = request.words.value(1);
            if (method == "ping")
                return {true, QStringLiteral("pong %1").arg(QCoreApplication::applicationPid())};
            if (method == "window.timings")
                return {true, QString::fromUtf8(QJsonDocument(surface.timingsJson()).toJson(QJsonDocument::Compact))};
            if (method == "window.state")
                return {true, QString::fromUtf8(QJsonDocument(QJsonObject{
                                                                  {"shown", surface.shown()},
                                                                  {"contentVisible", surface.contentVisible()},
                                                                  {"active", window->isActive()},
                                                                  {"mode", mode == Surface::Mode::Remap ? "remap" : "keep-mapped"},
                                                                  {"view", launcher.viewKind()},
                                                                  {"rows", launcher.rows()->rowCount()},
                                                                  {"screen", window->screen() ? window->screen()->name() : QString()},
                                                              })
                                                  .toJson(QJsonDocument::Compact))};
            return {false, QStringLiteral("there is no method '%1'").arg(method)};
        } else if (what != "daemon")
            return {false, QStringLiteral("there is no command '%1'").arg(what)};
        return {};
    };

    Ipc ipc(Client::socketPath(demo));
    auto serve = [&](const Ipc::Request &request, const Ipc::Respond &respond) {
        // A pick answers once something is picked, or the window closes.
        if (request.words.value(0) == "pick") {
            const auto pick = Pick::fromWords(request.words);
            if (!pick)
                return respond({false, QStringLiteral("there is nothing to pick from")});
            const int number = launcher.pick(*pick, request.clock, [respond](bool picked, const QStringList &values) {
                respond({picked, values.join('\n')});
            });
            // An asker that gives up (Ctrl+C) takes its pick with it.
            if (request.asker)
                QObject::connect(request.asker, &QObject::destroyed, &launcher, [&launcher, number] { launcher.cancelPick(number); });
            return;
        }
        // `omago doctor` asks what only the daemon knows; Hyprland's binds
        // say whether it answers and has Omago's submap.
        if (request.words.value(0) == "call" && request.words.value(1) == "doctor") {
            Doctor::Daemon facts;
            facts.version = QStringLiteral(OMAGO_VERSION);
            facts.pid = QCoreApplication::applicationPid();
            facts.configFile = QFileInfo::exists(config.path());
            facts.problems = config.problems();
            facts.clipboard = !demo && config.config().clipboardHistory;
            facts.recording = watcher.running();
            facts.index = config.config().filesIndex;
            if (const auto snapshot = files.snapshot()) {
                facts.indexBuilt = snapshot->builtAt;
                facts.indexed = int(snapshot->items.size());
            }
            for (const QString &name : Doctor::programNames())
                facts.programs.insert(name, !QStandardPaths::findExecutable(name).isEmpty());
            hyprland.request("j/binds", [respond, facts](bool ok, const QByteArray &reply) mutable {
                const QJsonDocument binds = QJsonDocument::fromJson(reply);
                facts.hyprland = ok && binds.isArray();
                for (const QJsonValue &bind : binds.array())
                    facts.submap = facts.submap || bind.toObject().value("submap").toString() == "omago";
                respond({true, QString::fromUtf8(QJsonDocument(Doctor::toJson(facts)).toJson(QJsonDocument::Compact))});
            });
            return;
        }
        // A window command answers once Hyprland has taken it, so a key
        // binding's script learns what went wrong; the OSD says it too.
        const QString id = request.words.value(1);
        if (request.words.value(0) == "run" && id.startsWith(RootSearch::WindowCommandPrefix)) {
            backend.runWindowCommand(id.mid(RootSearch::WindowCommandPrefix.size()), [respond](const QString &error) {
                respond({error.isEmpty(), error});
            });
            return;
        }
        respond(handle(request));
    };
    if (!looking && !ipc.serve(serve)) {
        std::fprintf(stderr, "omago: could not listen on %s\n", qPrintable(ipc.path()));
        return 1;
    }

    // Mapped now, hidden, so the first show is as quick as every later one.
    surface.prepare();
    if (command == "pick") {
        // Printed where it was asked, and then this one is done. A look
        // keeps it to take its picture.
        Ipc::Request first;
        first.words = words;
        serve(first, [looking](const Ipc::Reply &reply) {
            if (!looking)
                QCoreApplication::exit(answer(reply));
        });
    } else if (command != "daemon") {
        Ipc::Request first;
        first.words = words;
        const Ipc::Reply reply = handle(first);
        if (!reply.ok)
            return answer(reply);
    }

    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty())
        look(app, window, shot);

    return app.exec();
}
