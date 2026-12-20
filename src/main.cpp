// bonito — a keyboard launcher for Omarchy: pick a thing, then what to do with it.

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QLockFile>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <cstdio>
#include <memory>
#include <unistd.h>

#include <LayerShellQt/Window>

#include "actions.h"
#include "catalogs.h"
#include "config.h"
#include "demo.h"
#include "icons.h"
#include "ipc.h"
#include "launcher.h"
#include "learning.h"
#include "platform.h"
#include "sources.h"
#include "theme.h"
#include "translator.h"

namespace {

const char *usage = "Usage: bonito [command]\n"
                    "\n"
                    "  toggle                             Show the launcher, or hide it (the default)\n"
                    "  show, hide                         Show it, or hide it\n"
                    "  daemon                             Start in the background without showing it\n"
                    "  stage <subject> [action] [target]  Show it with a command filled in\n"
                    "  run <subject> [action] [target]    Run a command without showing it\n"
                    "  text [text]                        Show it in Text Mode, holding the text\n"
                    "  combo                              Show it in Combo Mode\n"
                    "  pick [--files] [--prompt <name>]   Pick one of the lines on standard input and\n"
                    "                                     print it; exits 1 when closed instead\n"
                    "  rescan                             Read the sources again\n"
                    "  quit                               Stop the running Bonito\n"
                    "\n"
                    "A subject or target is an item id (app:firefox, file:~/notes.md, text:hello,\n"
                    "link:Wikipedia), a path (. is the folder you are in), or - for the text on\n"
                    "standard input. Copy Item ID in the launcher gives the id of anything, and\n"
                    "Ctrl+Shift+C there copies the whole command.\n"
                    "\n"
                    "Options:\n"
                    "  --demo         A made-up desktop instead of yours, for trying it out\n"
                    "  -h, --help     Show this\n"
                    "  -v, --version  Show the version\n";

const QStringList commands{"toggle", "show", "hide", "daemon", "stage", "run", "text", "combo", "pick", "rescan", "quit"};

QString readInput() {
    QByteArray input;
    char buffer[65536];
    size_t count;
    while ((count = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0)
        input.append(buffer, qsizetype(count));
    return QString::fromUtf8(input);
}

// The running Bonito can't know the folder a command was typed in, so a
// path relative to it is made whole here, and - is read from the pipe.
QString located(const QString &word) {
    if (word == "-") {
        QString text = readInput();
        while (text.endsWith('\n') || text.endsWith('\r'))
            text.chop(1);
        return "text:" + text;
    }
    const bool relative = word == "." || word == ".." || word.startsWith("./") || word.startsWith("../")
                          || (!word.startsWith('/') && !word.startsWith('~') && word.contains('/') && !word.contains(':')
                              && QFileInfo::exists(word));
    return relative ? QDir::cleanPath(QDir::current().absoluteFilePath(word)) : word;
}

// A Bonito in the background for `bonito pick`, whose own output must not
// hold the asker's pipe open.
bool startDaemon() {
    QProcess daemon;
    daemon.setProgram(QFileInfo("/proc/self/exe").symLinkTarget());
    daemon.setArguments({"daemon"});
    daemon.setStandardInputFile(QProcess::nullDevice());
    daemon.setStandardOutputFile(QProcess::nullDevice());
    daemon.setStandardErrorFile(QProcess::nullDevice());
    return daemon.startDetached();
}

int answer(const Ipc::Reply &reply) {
    if (!reply.message.isEmpty())
        std::fprintf(reply.ok ? stdout : stderr, reply.ok ? "%s\n" : "bonito: %s\n", qPrintable(reply.message));
    return reply.ok ? 0 : 1;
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
    if (command == "-h" || command == "--help" || command == "help") {
        std::fputs(usage, stdout);
        return 0;
    }
    if (command == "-v" || command == "--version") {
        std::puts("bonito 0.1.0");
        return 0;
    }
    if (!commands.contains(command)) {
        std::fprintf(stderr, "bonito: there is no command '%s'\n\n%s", qPrintable(command), usage);
        return 2;
    }
    if ((command == "stage" || command == "run") && words.size() < 2) {
        std::fprintf(stderr, "bonito: %s needs a subject\n", qPrintable(command));
        return 2;
    }
    if (command == "stage" || command == "run") {
        words[1] = located(words[1]);
        if (words.size() > 3)
            words[3] = located(words[3]);
    }
    if (command == "text") {
        const QString text = words.mid(1).join(' ');
        words = {"text", text == "-" ? located(text).mid(5) : text};
    }
    if (command == "pick") {
        QString prompt;
        bool files = false;
        for (int i = 1; i < words.size(); ++i) {
            if (words[i] == "--files" || words[i] == "-f") {
                files = true;
            } else if ((words[i] == "--prompt" || words[i] == "-p") && i + 1 < words.size()) {
                prompt = words[++i];
            } else if (words[i] != "-") {
                std::fprintf(stderr, "bonito: pick takes --files and --prompt <name>, not '%s'\n", qPrintable(words[i]));
                return 2;
            }
        }
        if (isatty(STDIN_FILENO)) {
            std::fputs("bonito: pick reads what to pick from standard input, one a line\n", stderr);
            return 2;
        }
        QStringList lines;
        for (QString line : readInput().split('\n', Qt::SkipEmptyParts)) {
            if (line.endsWith('\r'))
                line.chop(1);
            if (!line.trimmed().isEmpty())
                lines << (files ? located(line.startsWith('/') || line.startsWith('~') ? line : "./" + line) : line);
        }
        if (lines.isEmpty())
            return 1;
        words = QStringList{"pick", prompt, files ? "files" : "text"} + lines;
    }

    // `omarchy agent look app` and the demo are an instance of their own, and
    // leave a running Bonito alone.
    const bool looking = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    const bool standalone = looking || demo;

    // If one is running, this is only a messenger: pass the words on and go.
    // No Qt application is made for that, so the key binding answers at once.
    std::unique_ptr<QLockFile> lock;
    if (!standalone && command == "pick") {
        // The pick waits for the user, however long they take.
        Ipc::Reply reply;
        if (Ipc::send(Ipc::defaultPath(), words, &reply, -1))
            return answer(reply);
        if (!startDaemon()) {
            std::fputs("bonito: could not start Bonito in the background\n", stderr);
            return 1;
        }
        for (int attempt = 0; attempt < 100; ++attempt) {
            QThread::msleep(50);
            if (Ipc::send(Ipc::defaultPath(), words, &reply, -1))
                return answer(reply);
        }
        std::fputs("bonito: Bonito started but does not answer\n", stderr);
        return 1;
    }
    if (!standalone) {
        Ipc::Reply reply;
        if (Ipc::send(Ipc::defaultPath(), words, &reply))
            return answer(reply);
        if (command == "hide" || command == "quit" || command == "rescan")
            return 0; // nothing is running, so there is nothing to do
        // Two keypresses in quick succession must not start two of them: the
        // second waits for the first to listen and talks to it.
        lock = std::make_unique<QLockFile>(Ipc::defaultPath() + ".lock");
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0)) {
            for (int attempt = 0; attempt < 40; ++attempt) {
                QThread::msleep(50);
                if (Ipc::send(Ipc::defaultPath(), words, &reply))
                    return answer(reply);
            }
            std::fputs("bonito: another Bonito is starting but does not answer\n", stderr);
            return 1;
        }
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("bonito");
    app.setApplicationVersion("0.1.0");

    // Matches the window to bonito.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("bonito");
    app.setWindowIcon(QIcon::fromTheme("bonito", QIcon(":/bonito.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Icons icons;

    // The demo swaps the machine for a made-up one: its own apps and files,
    // nothing started, nothing learned, nothing read from the user's config.
    QTemporaryDir demoDirectory;
    SystemPlatform system;
    Demo::Stage stage;
    Platform *platform = demo ? static_cast<Platform *>(&stage) : &system;
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/bonito";
    ConfigStore store(demo ? demoDirectory.path() + "/config.toml" : QString());
    Catalogs catalogs(platform, demo ? Demo::populate(demoDirectory.path()) : Catalogs::Paths::system());
    Learning learning(demo ? QString() : state + "/learning.json");
    Actions actions(platform, &catalogs, store.path());
    Launcher launcher(&catalogs, &actions, &learning);

    catalogs.setLanguage(translator.language());
    auto configure = [&] {
        launcher.setConfig(demo ? Demo::config(demoDirectory.path()) : store.config(), store.error());
    };
    configure();
    QObject::connect(&store, &ConfigStore::changed, &app, configure);
    // The names of apps and menu entries are in the desktop's language too.
    QObject::connect(&translator, &Translator::changed, &app, [&] { catalogs.setLanguage(translator.language()); });

    // On Wayland the launcher is a layer over the whole screen, above the
    // windows, holding the keyboard while it is up. Anywhere else, and for
    // the offscreen look, it is an ordinary window.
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

    if (overlay && window) {
        // This has to be said before the window is first shown.
        auto *layer = LayerShellQt::Window::get(window);
        layer->setLayer(LayerShellQt::Window::LayerOverlay);
        layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom
                                                         | LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight));
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
        // Over the bar as well, rather than squeezed beside it.
        layer->setExclusiveZone(-1);
        layer->setScope("bonito");
        // On the screen being worked on, each time it is shown.
        layer->setWantsToBeOnActiveScreen(true);
    }

    // exit() rather than quit(): quitting asks every window to close first,
    // and this window answers a close by hiding, which would call it off.
    auto leave = [] { QCoreApplication::exit(0); };
    QObject::connect(&launcher, &Launcher::quitRequested, &app, leave, Qt::QueuedConnection);
    // The demo has no key binding to bring it back, so hiding it ends it.
    if (demo && !looking) {
        QObject::connect(&launcher, &Launcher::shownChanged, &app, [&launcher, leave] {
            if (!launcher.shown())
                leave();
        }, Qt::QueuedConnection);
    }

    auto handle = [&](const QStringList &asked) -> Ipc::Reply {
        const QString what = asked.value(0);
        QString error;
        if (what == "toggle")
            launcher.toggle();
        else if (what == "show")
            launcher.shown() ? void() : launcher.summon();
        else if (what == "hide")
            launcher.dismiss();
        else if (what == "rescan")
            launcher.rescan();
        else if (what == "quit")
            QTimer::singleShot(0, &app, leave);
        else if (what == "stage")
            error = launcher.stage(asked.value(1), asked.value(2), asked.value(3));
        else if (what == "run")
            error = launcher.run(asked.value(1), asked.value(2), asked.value(3));
        else if (what == "text" || what == "combo")
            launcher.open(what, asked.value(1));
        else if (what != "daemon")
            error = QStringLiteral("there is no command '%1'").arg(what);
        return {error.isEmpty(), error};
    };

    // A pick is answered once something is picked; the rest at once.
    auto serve = [&](const QStringList &asked, const Ipc::Respond &respond) {
        if (asked.value(0) != "pick")
            return respond(handle(asked));
        const bool files = asked.value(2) == "files";
        QList<Item> items;
        for (const QString &line : asked.mid(3)) {
            Item item = files ? Sources::path(line) : Item();
            items << (item.isValid() ? item : Item::text(line));
        }
        launcher.pick(items, asked.value(1), [respond](bool picked, const QStringList &values) {
            respond({picked, picked ? values.join('\n') : QString()});
        });
    };

    Ipc ipc;
    if (!standalone) {
        if (!ipc.serve(serve)) {
            std::fprintf(stderr, "bonito: could not listen on %s\n", qPrintable(Ipc::defaultPath()));
            return 1;
        }
        // Hidden is not gone: it stays for the next keypress.
        app.setQuitOnLastWindowClosed(false);
        lock.reset();
    }
    // A standalone run has nothing to stay hidden for.
    if (command == "pick") {
        serve(words, [](const Ipc::Reply &reply) { QCoreApplication::exit(answer(reply)); });
    } else {
        const Ipc::Reply first = handle(standalone && command == "daemon" ? QStringList{"show"} : words);
        if (!first.ok)
            return answer(first);
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS, save it once it has settled, and
    // quit. A key that is one of the window's Shortcuts goes through it; any
    // other is typed into the launcher, as the window's key handler would.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, &launcher, name = keys[i]] {
                const QKeySequence key(name);
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        return;
                    }
                }
                if (key.isEmpty())
                    return;
                const QKeyCombination combination = key[0];
                const QString text = name.size() == 1 ? name : combination.key() == Qt::Key_Space ? QStringLiteral(" ") : QString();
                // What the launcher leaves to the editor in Text Mode is typed.
                if (!launcher.key(combination.key(), int(combination.keyboardModifiers()), text) && !text.isEmpty())
                    launcher.type(text);
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [window, shot] {
            if (window)
                window->grabWindow().save(shot);
            QCoreApplication::exit(0);
        });
    }

    return app.exec();
}
