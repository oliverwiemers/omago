#include "client.h"

#include "doctor.h"
#include "hyprsetup.h"
#include "paths.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {

const char *usage = "Usage: omago [command]\n"
                    "\n"
                    "  toggle [view]         Show the launcher, or hide it (the default); with a\n"
                    "                        view, open it, or hide it when it is in front:\n"
                    "                        bookmarks, clipboard, emoji, files, snippets,\n"
                    "                        themes or windows\n"
                    "  show [view], hide     Show it, or hide it\n"
                    "  selection             Open it on what's selected in the window in front, with\n"
                    "                        what can be done with it: open a link, change its case,\n"
                    "                        decode it, translate it, replace it\n"
                    "  daemon                Start without showing it; the key binding finds it running\n"
                    "  reminder <unit>       What a reminder Omago set runs when it goes off: the\n"
                    "                        running Omago shows its message as a notification\n"
                    "  quit                  Stop the running Omago\n"
                    "  deeplink <url>        Open an omago:// link: omago://search?query=<text>,\n"
                    "                        or omago://run/<id>?arguments=<json>, asked first\n"
                    "                        unless it only opens an app, a view or a link\n"
                    "  run <id> [--arg <value>]...\n"
                    "                        Run a command without showing the launcher, or open its\n"
                    "                        view: builtin:window-management.leftHalf,\n"
                    "                        builtin:switch-windows, app:<desktop id>, script:<path>;\n"
                    "                        each --arg fills the command's next argument\n"
                    "  pick [--prompt <text>] [--files] [--multi]\n"
                    "                        Choose from the lines on standard input and print the\n"
                    "                        choice; --files shows them as files, --multi lets Tab\n"
                    "                        mark several. Exits with 1 when closed without one\n"
                    "  import omacast [dir]  Add omacast's aliases, favorites, disabled commands,\n"
                    "                        what it learned, Calculator and Clipboard History and\n"
                    "                        emoji to Omago's; nothing Omago has is replaced\n"
                    "  import snippets <path>\n"
                    "                        Add snippets from Raycast's JSON export, an espanso\n"
                    "                        match file or espanso's match folder\n"
                    "  import quicklinks <path>\n"
                    "                        Add quicklinks from Raycast's JSON export\n"
                    "  export snippets [raycast|espanso], export quicklinks\n"
                    "                        Print them for Raycast (the default) or espanso\n"
                    "  call <method> [json]  Call a method of the running Omago and print its answer\n"
                    "  doctor [--json]       Check that everything Omago needs is installed and\n"
                    "                        wired up, and say what to do about what isn't\n"
                    "  setup hyprland [--print] [--yes]\n"
                    "                        Offer what Hyprland's config lacks for Omago (a key, its\n"
                    "                        submap, the daemon at login) as ~/.config/hypr/omago.lua,\n"
                    "                        asked first; --print only shows it. No other file of\n"
                    "                        Hyprland's is changed\n"
                    "\n"
                    "Options:\n"
                    "  --demo         A made-up desktop instead of yours, for trying it out and\n"
                    "                 for screenshots; it runs apart from your own Omago\n"
                    "  -h, --help     Show this\n"
                    "  -v, --version  Show the version\n";

const QStringList commands{"toggle", "show", "hide", "selection", "daemon", "quit", "call", "run", "import", "export", "pick",
                           "reminder", "deeplink", "doctor", "setup"};

const struct {
    const char *name;
    const char *command;
} views[] = {
    {"clipboard", "builtin:clipboard-history"},
    {"emoji", "builtin:emoji-picker"},
    {"themes", "builtin:switch-theme"},
    {"windows", "builtin:switch-windows"},
    {"snippets", "builtin:search-snippets"},
    {"bookmarks", "builtin:search-bookmarks"},
    {"files", "builtin:search-files"},
};

QString runtimeDirectory() {
    // An XDG directory counts only when it is absolute, as the spec says.
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.startsWith('/'))
        return runtime;
    const QString user = QStringLiteral("/run/user/%1").arg(getuid());
    return QFileInfo(user).isDir() ? user : QDir::tempPath();
}

QByteArray readAll(int fd) {
    QByteArray input;
    char buffer[65536];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count > 0)
            input.append(buffer, count);
        else if (count == 0 || errno != EINTR)
            return input;
    }
}

// The demo's daemon is this process, which has read its input already: it
// gets the same input again on its standard input, from memory.
bool giveBack(const QByteArray &input) {
    const int fd = ::memfd_create("omago-pick", MFD_CLOEXEC);
    if (fd < 0)
        return false;
    qsizetype written = 0;
    while (written < input.size()) {
        const ssize_t count = ::write(fd, input.constData() + written, size_t(input.size() - written));
        if (count <= 0) {
            ::close(fd);
            return false;
        }
        written += count;
    }
    const bool given = ::lseek(fd, 0, SEEK_SET) == 0 && ::dup2(fd, STDIN_FILENO) == STDIN_FILENO;
    ::close(fd);
    return given;
}

int answer(const Client::Reply &reply) {
    if (!reply.message.isEmpty())
        std::fprintf(reply.ok ? stdout : stderr, reply.ok ? "%s\n" : "omago: %s\n", qPrintable(reply.message));
    return reply.ok ? 0 : 1;
}

// Becomes the daemon, keeping this process: started by autostart through
// uwsm-app, it stays in the scope uwsm made for it.
[[noreturn]] void becomeDaemon(const QString &daemon, int argc, char **argv) {
    const QByteArray program = QFile::encodeName(daemon);
    std::vector<char *> arguments{const_cast<char *>(program.constData())};
    for (int i = 1; i < argc; ++i)
        arguments.push_back(argv[i]);
    arguments.push_back(nullptr);
    ::execv(program.constData(), arguments.data());
    std::fprintf(stderr, "omago: could not start %s: %s\n", program.constData(), std::strerror(errno));
    std::exit(1);
}

// In the background, in an app scope of its own when uwsm runs the session,
// as Omarchy starts everything, rather than as a child of whatever ran this.
bool startDetached(const QString &daemon, bool viaUwsm) {
    QProcess process;
    if (viaUwsm) {
        process.setProgram(QStringLiteral("uwsm-app"));
        process.setArguments({"--", daemon, "daemon"});
    } else {
        process.setProgram(daemon);
        process.setArguments({"daemon"});
    }
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    return process.startDetached();
}

QStringList dataDirectories() {
    const QString home = qEnvironmentVariable("XDG_DATA_HOME");
    QStringList folders{home.startsWith('/') ? home : QDir::homePath() + "/.local/share"};
    QStringList system;
    for (const QString &folder : qEnvironmentVariable("XDG_DATA_DIRS").split(':', Qt::SkipEmptyParts))
        if (folder.startsWith('/'))
            system << folder;
    return folders + (system.isEmpty() ? QStringList{"/usr/local/share", "/usr/share"} : system);
}

// `omago doctor`: the running daemon's facts, if one answers, and what the
// client can see itself. It never starts a daemon: that it doesn't run is
// one of the answers.
int doctor(const QStringList &arguments, const QString &socket) {
    bool json = false;
    for (const QString &argument : arguments) {
        if (argument != "--json") {
            std::fputs("omago: doctor takes --json, and nothing else\n", stderr);
            return 2;
        }
        json = true;
    }
    Client::Reply reply;
    Doctor::Environment environment;
    environment.answered = Client::send(socket, {"call", "doctor"}, &reply, 10000);
    const std::optional<Doctor::Daemon> daemon =
        environment.answered && reply.ok ? Doctor::fromJson(reply.message.toUtf8()) : std::nullopt;
    environment.home = QDir::homePath();
    environment.omarchy = qEnvironmentVariable("OMARCHY_PATH", QStringLiteral("/usr/share/omarchy"));
    environment.runtime = runtimeDirectory();
    environment.paths = Paths::standard();
    environment.dataDirs = dataDirectories();
    environment.version = QStringLiteral(OMAGO_VERSION);
    environment.passwordStore = qEnvironmentVariable("PASSWORD_STORE_DIR", environment.home + "/.password-store");
    environment.hyprland = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    environment.now = QDateTime::currentMSecsSinceEpoch();
    environment.hasProgram = [](const QString &name) { return !QStandardPaths::findExecutable(name).isEmpty(); };
    const QList<Doctor::Check> checks = Doctor::check(environment, daemon);
    if (json)
        std::fputs(Doctor::json(checks).constData(), stdout);
    else
        std::printf("%s\n", qPrintable(Doctor::text(checks)));
    return Doctor::failed(checks) ? 1 : 0;
}

// `omago setup hyprland`, on the terminal it was run from.
int setup(const QStringList &arguments) {
    HyprSetup::Options options;
    bool known = arguments.value(0) == "hyprland";
    for (const QString &argument : arguments.mid(1)) {
        if (argument == "--yes" || argument == "-y")
            options.yes = true;
        else if (argument == "--print")
            options.print = true;
        else
            known = false;
    }
    if (!known) {
        std::fputs("omago: setup takes hyprland, then --print or --yes\n", stderr);
        return 2;
    }
    options.folder = QDir::homePath() + "/.config/hypr";
    options.omarchy = qEnvironmentVariable("OMARCHY_PATH", QStringLiteral("/usr/share/omarchy"));
    options.hyprland = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    options.now = QDateTime::currentSecsSinceEpoch();
    options.out = [](const QString &text) {
        std::printf("%s\n", qPrintable(text));
        std::fflush(stdout);
    };
    options.ask = [](const QString &question) {
        if (!::isatty(STDIN_FILENO)) {
            std::fputs("omago: setup asks before it writes; pass --yes to write without asking\n", stderr);
            return false;
        }
        std::fputs(qPrintable(question), stdout);
        std::fflush(stdout);
        char line[64] = {};
        if (!std::fgets(line, sizeof(line), stdin))
            return false;
        const QString answer = QString::fromLocal8Bit(line).trimmed().toLower();
        return answer == "y" || answer == "yes";
    };
    options.hyprctl = [](const QStringList &arguments, QByteArray *output) {
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QStringLiteral("hyprctl"), arguments);
        if (!process.waitForFinished(10000)) {
            process.kill();
            process.waitForFinished();
            return -1;
        }
        *output = process.readAll();
        return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    };
    return HyprSetup::run(options);
}

} // namespace

QString Client::socketPath(bool demo) { return runtimeDirectory() + (demo ? "/omago-demo.sock" : "/omago.sock"); }

QString Client::lockPath(bool demo) { return runtimeDirectory() + (demo ? "/omago-demo.lock" : "/omago.lock"); }

qint64 Client::now() {
    timespec time{};
    clock_gettime(CLOCK_REALTIME, &time);
    return qint64(time.tv_sec) * 1000000000 + time.tv_nsec;
}

bool Client::send(const QString &path, const QStringList &words, Reply *reply, int timeoutMs, qint64 clock) {
    const QByteArray name = QFile::encodeName(path);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (name.size() >= qsizetype(sizeof(address.sun_path)))
        return false;
    std::memcpy(address.sun_path, name.constData(), size_t(name.size()));

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    if (::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        ::close(fd);
        return false;
    }
    QJsonObject request{{"words", QJsonArray::fromStringList(words)}};
    if (clock > 0)
        request.insert("clock", QString::number(clock));
    const QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    qsizetype written = 0;
    while (written < line.size()) {
        const ssize_t count = ::send(fd, line.constData() + written, size_t(line.size() - written), MSG_NOSIGNAL);
        if (count <= 0) {
            ::close(fd);
            return false;
        }
        written += count;
    }
    QByteArray received;
    pollfd waiting{fd, POLLIN, 0};
    while (!received.contains('\n') && ::poll(&waiting, 1, timeoutMs) > 0) {
        char buffer[4096];
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count <= 0)
            break;
        received.append(buffer, count);
    }
    ::close(fd);
    // Connected, so one is running, whatever became of the answer.
    const QJsonObject object = QJsonDocument::fromJson(received).object();
    if (received.isEmpty() || object.isEmpty()) {
        reply->ok = false;
        reply->message = QStringLiteral("Omago did not answer");
    } else {
        reply->ok = object.value("ok").toBool();
        reply->message = object.value("message").toString();
    }
    return true;
}

QStringList Client::viewNames() {
    QStringList names;
    for (const auto &view : views)
        names << QLatin1String(view.name);
    return names;
}

QString Client::viewCommand(const QString &name) {
    for (const auto &view : views)
        if (name == QLatin1String(view.name))
            return QLatin1String(view.command);
    return QString();
}

QStringList Client::pickWords(const QStringList &options, const QByteArray &input, const QString &folder, QString *error) {
    QString prompt;
    bool files = false;
    bool multi = false;
    for (int i = 0; i < options.size(); ++i) {
        const QString &option = options[i];
        if (option == "--files" || option == "-f") {
            files = true;
        } else if (option == "--multi" || option == "-m") {
            multi = true;
        } else if ((option == "--prompt" || option == "-p") && i + 1 < options.size()) {
            prompt = options[++i];
        } else {
            *error = QStringLiteral("pick takes --prompt <text>, --files and --multi, not '%1'").arg(option);
            return {};
        }
    }
    QStringList words{"pick", prompt, files ? "files" : "text", multi ? "multi" : "one", files ? folder : QString()};
    for (QString line : QString::fromUtf8(input).split('\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        if (!line.trimmed().isEmpty())
            words << line;
    }
    return words.size() > 5 ? words : QStringList();
}

QString Client::daemonPath() {
    const QString self = QFileInfo(QStringLiteral("/proc/self/exe")).canonicalFilePath();
    const QString directory = QFileInfo(self).absolutePath();
    const QString beside = directory + "/omago-daemon";
    if (QFileInfo(beside).isExecutable())
        return beside;
    return QDir::cleanPath(directory + "/" + OMAGO_DAEMON_FROM_BIN + "/omago-daemon");
}

QString Client::clientPath() {
    const QString self = QFileInfo(QStringLiteral("/proc/self/exe")).canonicalFilePath();
    const QString directory = QFileInfo(self).absolutePath();
    const QString beside = directory + "/omago";
    if (QFileInfo(beside).isExecutable())
        return beside;
    return QDir::cleanPath(directory + "/" + OMAGO_BIN_FROM_DAEMON + "/omago");
}

bool Client::reminderUnit(const QString &word) {
    static const QRegularExpression unit(QStringLiteral("^omarchy-reminder-\\d{1,6}m-\\d{1,12}$"));
    return unit.match(word).hasMatch();
}

int Client::main(int argc, char **argv, Options options) {
    // Taken first, so what it measures includes reading the arguments.
    const qint64 started = now();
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
        std::puts("omago " OMAGO_VERSION);
        return 0;
    }
    if (!commands.contains(command)) {
        std::fprintf(stderr, "omago: there is no command '%s'\n\n%s", qPrintable(command), usage);
        return 2;
    }
    if (command == "reminder" && (words.size() != 2 || !reminderUnit(words[1]))) {
        std::fputs("omago: reminder takes the unit of a reminder Omago set, such as omarchy-reminder-10m-1766580000\n", stderr);
        return 2;
    }
    if (command == "reminder" && demo) {
        std::fputs("omago: the demo sets no reminders, so it has none to show\n", stderr);
        return 1;
    }
    if (command == "deeplink" && (words.size() != 2 || !words[1].startsWith(QLatin1String("omago:"), Qt::CaseInsensitive))) {
        std::fputs("omago: deeplink takes one omago:// link, such as omago://search?query=hello\n", stderr);
        return 2;
    }
    if (command == "call" && words.size() < 2) {
        std::fputs("omago: call needs a method, such as: omago call ping\n", stderr);
        return 2;
    }
    if (command == "run") {
        // `--arg <value>`, again for each argument, in the command's order.
        QStringList values;
        for (int i = 2; i < words.size(); i += 2) {
            if (words[i] != "--arg" || i + 1 >= words.size()) {
                std::fputs("omago: run takes a command id and then --arg <value> for each of its arguments\n", stderr);
                return 2;
            }
            values << words[i + 1];
        }
        if (words.size() < 2) {
            std::fputs("omago: run needs one command id, such as: omago run builtin:window-management.leftHalf\n", stderr);
            return 2;
        }
        words = QStringList{"run", words[1]} + values;
    }
    if ((command == "toggle" || command == "show") && words.size() == 2 && viewCommand(words[1]).isEmpty()) {
        std::fprintf(stderr, "omago: there is no view '%s'; there are %s\n", qPrintable(words[1]),
                     qPrintable(viewNames().join(", ")));
        return 2;
    }
    if (command == "import"
        && !((words.value(1) == "omacast" && words.size() <= 3)
             || ((words.value(1) == "snippets" || words.value(1) == "quicklinks") && words.size() == 3))) {
        std::fputs("omago: import takes omacast [folder], snippets <file or folder> or quicklinks <file>\n", stderr);
        return 2;
    }
    if (command == "export"
        && !((words.value(1) == "snippets" && words.size() <= 3
              && (words.size() == 2 || words[2] == "raycast" || words[2] == "espanso"))
             || (words.value(1) == "quicklinks" && words.size() == 2))) {
        std::fputs("omago: export takes snippets [raycast|espanso] or quicklinks\n", stderr);
        return 2;
    }
    // The daemon runs elsewhere: a folder goes to it whole.
    if (command == "import" && words.size() == 3)
        words[2] = QFileInfo(words[2]).absoluteFilePath();
    // The options are checked first; the lines are read once it is clear
    // where they go.
    if (command == "pick") {
        QString error;
        Client::pickWords(words.mid(1), "-", QString(), &error);
        if (!error.isEmpty()) {
            std::fprintf(stderr, "omago: %s\n", qPrintable(error));
            return 2;
        }
    }
    const bool takesView = command == "toggle" || command == "show";
    if (command != "call" && command != "run" && command != "import" && command != "export" && command != "pick"
        && command != "reminder" && command != "deeplink" && command != "doctor" && command != "setup"
        && words.size() > (takesView ? 2 : 1)) {
        std::fprintf(stderr, "omago: %s takes no arguments\n", qPrintable(command));
        return 2;
    }

    // Neither needs the daemon, and neither starts one.
    if (command == "doctor")
        return doctor(words.mid(1), options.socket.isEmpty() ? socketPath(demo) : options.socket);
    if (command == "setup")
        return setup(words.mid(1));

    const QString daemon = options.daemon.isEmpty() ? daemonPath() : options.daemon;
    // `omarchy agent look app` runs its own offscreen instance, which leaves
    // a running Omago alone.
    if (qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT"))
        becomeDaemon(daemon, argc, argv);

    // What to pick from comes on standard input, never in arguments, which
    // every local user can read; and so it goes on, over the socket.
    QByteArray input;
    if (command == "pick") {
        if (::isatty(STDIN_FILENO)) {
            std::fputs("omago: pick reads what to pick from standard input, one item a line\n", stderr);
            return 2;
        }
        input = readAll(STDIN_FILENO);
        QString error;
        words = pickWords(words.mid(1), input, QDir::currentPath(), &error);
        if (words.isEmpty())
            return 1;
    }

    const QString socket = options.socket.isEmpty() ? socketPath(demo) : options.socket;
    Reply reply;
    // A pick waits for the user, however long they take.
    const int timeout = command == "pick" ? -1 : command == "import" ? 60000 : command == "call" || command == "run" || command == "export" ? 10000 : 3000;
    if (send(socket, words, &reply, timeout, started))
        return answer(reply);

    // Nothing is running.
    if (command == "hide" || command == "quit")
        return 0;
    // Started by a timer, which is no place for the daemon to live: without
    // Omago to read the message, Omarchy's own words for the time that is
    // up, and nothing of what the message said in any arguments.
    if (command == "reminder") {
        const QString unit = words[1];
        const QString minutes = unit.section('-', 2, 2).chopped(1);
        QProcess::execute(QStringLiteral("bash"),
                          {QStringLiteral("-c"),
                           QStringLiteral("omarchy-notification-send -g \U000F088C \"$(omarchy-i18n reminder.title)\" "
                                          "\"$(omarchy-i18n --count \"$1\" reminder.minutesUp \"$1\")\"; "
                                          "omarchy-shell -q omarchy.indicators refresh >/dev/null 2>&1 || true"),
                           QStringLiteral("bash"), minutes});
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR", QStringLiteral("/tmp"));
        QFile::remove(runtime + "/omarchy-reminders/" + unit + ".message");
        return 0;
    }
    if (command == "call") {
        std::fputs("omago: Omago is not running\n", stderr);
        return 1;
    }
    // The demo runs in front, and goes when it is hidden.
    if (command == "pick" && demo && !giveBack(input)) {
        std::fputs("omago: could not pass the lines on to the demo\n", stderr);
        return 1;
    }
    if (command == "daemon" || demo)
        becomeDaemon(daemon, argc, argv);

    // Two quick presses may both get here; the daemon's lock lets only one
    // of the daemons stay, and both presses reach it.
    auto reached = [&] {
        for (int attempt = 0; attempt < 100; ++attempt) {
            QThread::msleep(30);
            if (send(socket, words, &reply, timeout, started))
                return true;
        }
        return false;
    };
    if (options.start) {
        if (!options.start(daemon)) {
            std::fprintf(stderr, "omago: could not start %s\n", qPrintable(daemon));
            return 1;
        }
        if (reached())
            return answer(reply);
    } else {
        const bool uwsm = !QStandardPaths::findExecutable(QStringLiteral("uwsm-app")).isEmpty();
        if (startDetached(daemon, uwsm) && reached())
            return answer(reply);
        // uwsm-app can fail after it has detached: a daemon of our own then.
        if (uwsm && startDetached(daemon, false) && reached())
            return answer(reply);
    }
    std::fputs("omago: Omago started but does not answer\n", stderr);
    return 1;
}
