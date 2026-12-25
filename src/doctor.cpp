#include "doctor.h"

#include "hyprsetup.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>

namespace {

using Doctor::Check;
using Doctor::State;

const QFileDevice::Permissions Others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
                                        | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;

QString tilde(const QString &path, const QString &home) {
    return path.startsWith(home + '/') ? "~" + path.mid(home.size()) : path;
}

QString mode(const QFileInfo &info) {
    const QFileDevice::Permissions p = info.permissions();
    int bits = 0;
    const QFileDevice::Permission each[] = {QFileDevice::ReadOwner, QFileDevice::WriteOwner, QFileDevice::ExeOwner,
                                            QFileDevice::ReadGroup, QFileDevice::WriteGroup, QFileDevice::ExeGroup,
                                            QFileDevice::ReadOther, QFileDevice::WriteOther, QFileDevice::ExeOther};
    for (QFileDevice::Permission permission : each)
        bits = bits << 1 | (p.testFlag(permission) ? 1 : 0);
    return QStringLiteral("%1").arg(bits, 4, 8, QLatin1Char('0'));
}

QString ago(qint64 ms) {
    const qint64 minutes = ms / 60000;
    if (minutes < 1)
        return QStringLiteral("just now");
    if (minutes < 120)
        return QStringLiteral("%1 minute%2 ago").arg(minutes).arg(minutes == 1 ? "" : "s");
    const qint64 hours = minutes / 60;
    if (hours < 48)
        return QStringLiteral("%1 hours ago").arg(hours);
    return QStringLiteral("%1 days ago").arg(hours / 24);
}

const QStringList OmarchyCommands{"omarchy-launch-editor", "omarchy-launch-browser", "omarchy-launch-terminal",
                                  "omarchy-theme-set", "omarchy-shell"};
const QStringList PasswordTools{"gpg", "rbw", "bw", "op"};

QString where(const HyprSetup::Found &found) { return QStringLiteral("%1:%2").arg(found.file).arg(found.line); }

void omago(const Doctor::Environment &environment, const std::optional<Doctor::Daemon> &daemon, QList<Check> &checks) {
    const QString group = QStringLiteral("Omago");
    if (!daemon && environment.answered) {
        checks << Check{group, State::Warning, QStringLiteral("The Omago that runs is too old to be asked"),
                        QStringLiteral("omago quit, then omago daemon, to run the one installed")};
    } else if (!daemon) {
        checks << Check{group, State::Failure, QStringLiteral("Omago is not running"),
                        QStringLiteral("omago daemon starts it; omago setup hyprland starts it at login")};
    } else {
        checks << Check{group, State::Ok, QStringLiteral("Omago %1 is running (process %2)").arg(daemon->version).arg(daemon->pid)};
        if (daemon->version != environment.version)
            checks << Check{group, State::Warning,
                            QStringLiteral("The running Omago is %1, but this omago is %2").arg(daemon->version, environment.version),
                            QStringLiteral("omago quit, then omago daemon, to run the one installed")};
        const QString config = tilde(environment.paths.configFile(), environment.home);
        if (!daemon->configFile)
            checks << Check{group, State::Note, QStringLiteral("No config.toml, so every setting is at its default"),
                            QStringLiteral("Open Configuration File in Omago writes one with every setting as a comment")};
        else if (daemon->problems.isEmpty())
            checks << Check{group, State::Ok, QStringLiteral("%1 has no mistakes").arg(config)};
        else
            for (const QString &problem : daemon->problems)
                checks << Check{group, State::Warning, problem,
                                QStringLiteral("that setting keeps its default until it is fixed in %1").arg(config)};
    }

    // Omago's folders are 0700, and what it keeps 0600.
    bool private_ = true;
    const QString runtime = environment.runtime.isEmpty() ? QString() : environment.runtime + "/omago";
    for (const QString &folder : {environment.paths.config, environment.paths.data, environment.paths.cache, runtime}) {
        const QFileInfo info(folder);
        if (!folder.isEmpty() && info.isDir() && (info.permissions() & Others)) {
            private_ = false;
            checks << Check{group, State::Warning,
                            QStringLiteral("%1 can be opened by others (mode %2)").arg(tilde(folder, environment.home), mode(info)),
                            QStringLiteral("chmod 700 %1").arg(tilde(folder, environment.home))};
        }
    }
    int readable = 0;
    QDirIterator it(environment.paths.data, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        if (it.fileInfo().permissions() & Others)
            ++readable;
    }
    const QString data = tilde(environment.paths.data, environment.home);
    if (readable > 0)
        checks << Check{group, State::Warning, QStringLiteral("%1 file%2 in %3 can be read by others").arg(readable).arg(readable == 1 ? "" : "s").arg(data),
                        QStringLiteral("chmod -R go= %1").arg(data)};
    else if (private_)
        checks << Check{group, State::Ok, QStringLiteral("Omago's folders and what it keeps are private")};
}

void hyprland(const Doctor::Environment &environment, const std::optional<Doctor::Daemon> &daemon, QList<Check> &checks) {
    const QString group = QStringLiteral("Hyprland");
    if (!environment.hyprland && !(daemon && daemon->hyprland))
        checks << Check{group, State::Failure, QStringLiteral("This is not a Hyprland session"),
                        QStringLiteral("Omago runs on Hyprland, as Omarchy has it")};
    else if (daemon && !daemon->hyprland)
        checks << Check{group, State::Failure, QStringLiteral("Omago can't reach Hyprland"),
                        QStringLiteral("omago quit, then start omago daemon from Hyprland (autostart, or a key)")};
    else if (daemon)
        checks << Check{group, State::Ok, QStringLiteral("Hyprland answers Omago")};
    else
        checks << Check{group, State::Ok, QStringLiteral("This is a Hyprland session")};

    const QString folder = environment.home + "/.config/hypr";
    const HyprSetup::Scan scan = HyprSetup::scan(folder, environment.omarchy);
    if (const auto open = HyprSetup::opener(scan))
        checks << Check{group, State::Ok, QStringLiteral("%1 opens Omago (%2:%3)").arg(open->keys, open->file).arg(open->line)};
    else
        checks << Check{group, State::Warning, QStringLiteral("No key in Hyprland's config opens Omago"),
                        QStringLiteral("omago setup hyprland offers ALT + SPACE")};
    if (scan.ownExists && !scan.required)
        checks << Check{group, State::Warning, QStringLiteral("~/.config/hypr/omago.lua is not loaded"),
                        QStringLiteral("add require(\"hypr.omago\") to the end of ~/.config/hypr/hyprland.lua")};
    const bool ownSubmap = scan.required && scan.ownSubmap;
    if ((daemon && daemon->submap) || scan.submap || ownSubmap)
        checks << Check{group, State::Ok,
                        scan.submap ? QStringLiteral("The omago submap is defined (%1), so Super+J/K reach Omago").arg(where(*scan.submap))
                                    : QStringLiteral("The omago submap is defined, so Super+J/K reach Omago")};
    else
        checks << Check{group, State::Warning, QStringLiteral("There is no omago submap, so Super+J/K don't move in Omago"),
                        QStringLiteral("omago setup hyprland adds it")};
    if (scan.autostart)
        checks << Check{group, State::Ok, QStringLiteral("omago daemon starts at login (%1)").arg(where(*scan.autostart))};
    else if (scan.required && scan.ownAutostart)
        checks << Check{group, State::Ok, QStringLiteral("omago daemon starts at login (omago.lua)")};
    else
        checks << Check{group, State::Note, QStringLiteral("Nothing in Hyprland's config starts omago daemon at login"),
                        QStringLiteral("the first key press starts it, a moment slower; omago setup hyprland adds it")};
    if (scan.omacast)
        checks << Check{group, State::Note, QStringLiteral("omacast still has a line in %1").arg(where(*scan.omacast)),
                        QStringLiteral("its plugin is disabled, so that line does nothing")};
}

void tools(const Doctor::Environment &environment, const std::optional<Doctor::Daemon> &daemon, QList<Check> &checks) {
    const QString group = QStringLiteral("Programs");
    auto has = [&](const QString &name) {
        if (daemon && daemon->programs.contains(name))
            return daemon->programs.value(name);
        return environment.hasProgram && environment.hasProgram(name);
    };
    int missing = 0;
    for (const Doctor::Program &program : Doctor::programs()) {
        if (has(program.name))
            continue;
        ++missing;
        checks << Check{group, program.needed ? State::Failure : State::Warning,
                        QStringLiteral("%1 is missing, so %2 %3").arg(program.name, program.use,
                                                                        program.needed ? "won't work" : "is not there"),
                        program.package.isEmpty() ? QString() : QStringLiteral("omarchy pkg add %1").arg(program.package)};
    }
    QStringList lacking;
    for (const QString &name : OmarchyCommands)
        if (!has(name))
            lacking << name;
    if (!lacking.isEmpty()) {
        ++missing;
        checks << Check{group, State::Failure, QStringLiteral("Omarchy's commands are missing (%1)").arg(lacking.join(", ")),
                        QStringLiteral("Omago is made for Omarchy: its menu, themes, editor and browser come from there")};
    }
    if (missing == 0)
        checks << Check{group, State::Ok, QStringLiteral("Every program Omago uses is installed")};

    QStringList managers;
    if (QFileInfo(environment.passwordStore).isDir() && has("gpg"))
        managers << "pass";
    for (const QString &name : PasswordTools.mid(1))
        if (has(name))
            managers << name;
    if (managers.isEmpty())
        checks << Check{group, State::Note, QStringLiteral("No password manager (pass, rbw, bw or op), so Search Passwords has none to search")};
    else
        checks << Check{group, State::Ok, QStringLiteral("Search Passwords can use %1").arg(managers.join(", "))};
}

void desktop(const Doctor::Environment &environment, const std::optional<Doctor::Daemon> &daemon, QList<Check> &checks) {
    const QString group = QStringLiteral("Desktop");
    if (QFileInfo::exists(environment.home + "/.local/state/omarchy/current/theme/colors.toml"))
        checks << Check{group, State::Ok, QStringLiteral("Omarchy's theme is followed")};
    else
        checks << Check{group, State::Warning, QStringLiteral("There is no Omarchy theme, so Omago shows its own colours")};

    bool handled = false;
    for (const QString &folder : environment.dataDirs) {
        QFile cache(folder + "/applications/mimeinfo.cache");
        if (cache.open(QIODevice::ReadOnly) && cache.readAll().contains("\nx-scheme-handler/omago=")) {
            handled = true;
            break;
        }
    }
    if (handled)
        checks << Check{group, State::Ok, QStringLiteral("omago:// links open Omago")};
    else
        checks << Check{group, State::Warning, QStringLiteral("omago:// links don't reach Omago"),
                        QStringLiteral("update-desktop-database ~/.local/share/applications")};

    if (!daemon)
        return;
    if (!daemon->clipboard)
        checks << Check{group, State::Note, QStringLiteral("Clipboard History is off ([clipboard] history = false)")};
    else if (daemon->recording)
        checks << Check{group, State::Ok, QStringLiteral("Clipboard History is recording")};
    else
        checks << Check{group, State::Failure, QStringLiteral("Clipboard History is on, but its watcher isn't running"),
                        QStringLiteral("wl-paste --watch has stopped; omago quit, then omago daemon, starts it again")};
    if (!daemon->index)
        checks << Check{group, State::Note, QStringLiteral("Search Files' index is off ([files] index = false)")};
    else if (daemon->indexBuilt <= 0)
        checks << Check{group, State::Note, QStringLiteral("Search Files is building its index")};
    else
        checks << Check{group, State::Ok,
                        QStringLiteral("Search Files has %1 files indexed (%2)")
                            .arg(QLocale(QLocale::English).toString(daemon->indexed), ago(environment.now - daemon->indexBuilt))};
}

QString stateName(State state) {
    switch (state) {
    case State::Ok:
        return QStringLiteral("ok");
    case State::Note:
        return QStringLiteral("note");
    case State::Warning:
        return QStringLiteral("warning");
    case State::Failure:
        return QStringLiteral("failure");
    }
    return QString();
}

} // namespace

QJsonObject Doctor::toJson(const Daemon &daemon) {
    QJsonObject programs;
    for (auto it = daemon.programs.cbegin(); it != daemon.programs.cend(); ++it)
        programs.insert(it.key(), it.value());
    return {{"version", daemon.version},
            {"pid", daemon.pid},
            {"configFile", daemon.configFile},
            {"problems", QJsonArray::fromStringList(daemon.problems)},
            {"hyprland", daemon.hyprland},
            {"submap", daemon.submap},
            {"clipboard", daemon.clipboard},
            {"recording", daemon.recording},
            {"index", daemon.index},
            {"indexBuilt", daemon.indexBuilt},
            {"indexed", daemon.indexed},
            {"programs", programs}};
}

std::optional<Doctor::Daemon> Doctor::fromJson(const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    if (!object.contains("version"))
        return std::nullopt;
    Daemon daemon;
    daemon.version = object.value("version").toString();
    daemon.pid = object.value("pid").toInteger();
    daemon.configFile = object.value("configFile").toBool();
    for (const QJsonValue &problem : object.value("problems").toArray())
        daemon.problems << problem.toString();
    daemon.hyprland = object.value("hyprland").toBool();
    daemon.submap = object.value("submap").toBool();
    daemon.clipboard = object.value("clipboard").toBool();
    daemon.recording = object.value("recording").toBool();
    daemon.index = object.value("index").toBool();
    daemon.indexBuilt = object.value("indexBuilt").toInteger();
    daemon.indexed = object.value("indexed").toInt();
    const QJsonObject programs = object.value("programs").toObject();
    for (auto it = programs.constBegin(); it != programs.constEnd(); ++it)
        daemon.programs.insert(it.key(), it.value().toBool());
    return daemon;
}

QList<Doctor::Program> Doctor::programs() {
    return {
        {"wl-copy", "copying and pasting", "wl-clipboard", true},
        {"wl-paste", "Clipboard History and the selection", "wl-clipboard", true},
        {"wtype", "pasting into the window you came from", "wtype", true},
        {"uwsm-app", "starting apps as Omarchy does", "uwsm", true},
        {"gtk-launch", "starting apps", "gtk3", true},
        {"xdg-open", "opening files and links", "xdg-utils", true},
        {"curl", "exchange rates, Translate and Ask AI", "curl", false},
        {"setpriv", "Clipboard History's watcher", "util-linux", false},
        {"systemd-run", "reminders and timers", "systemd", false},
        {"pactl", "Switch Audio Output and Input", "libpulse", false},
        {"hyprpicker", "Pick Color", "hyprpicker", false},
        {"secret-tool", "keeping AI keys in the keyring", "libsecret", false},
        {"tesseract", "copying the text in a picture", "tesseract", false},
        {"zbarimg", "reading a QR code in a picture", "zbar", false},
        {"pdftoppm", "previews of PDFs", "poppler", false},
        {"ffmpeg", "previews of videos", "ffmpeg", false},
    };
}

QStringList Doctor::programNames() {
    QStringList names;
    for (const Program &program : programs())
        names << program.name;
    return names + OmarchyCommands + PasswordTools;
}

QList<Doctor::Check> Doctor::check(const Environment &environment, const std::optional<Daemon> &daemon) {
    QList<Check> checks;
    omago(environment, daemon, checks);
    hyprland(environment, daemon, checks);
    tools(environment, daemon, checks);
    desktop(environment, daemon, checks);
    return checks;
}

QString Doctor::text(const QList<Check> &checks) {
    QStringList lines;
    QString group;
    for (const Check &check : checks) {
        if (check.group != group) {
            group = check.group;
            lines << group;
        }
        const char *mark = check.state == State::Ok        ? "\u2713"
                           : check.state == State::Note    ? "i"
                           : check.state == State::Warning ? "!"
                                                           : "\u2717";
        lines << QStringLiteral("  %1 %2").arg(QString::fromUtf8(mark), check.text);
        if (!check.hint.isEmpty() && check.state != State::Ok)
            lines << QStringLiteral("    %1").arg(check.hint);
    }
    return lines.join('\n');
}

QByteArray Doctor::json(const QList<Check> &checks) {
    QJsonArray array;
    for (const Check &check : checks)
        array << QJsonObject{{"group", check.group}, {"state", stateName(check.state)}, {"text", check.text}, {"hint", check.hint}};
    return QJsonDocument(array).toJson(QJsonDocument::Indented);
}

bool Doctor::failed(const QList<Check> &checks) {
    return std::any_of(checks.cbegin(), checks.cend(), [](const Check &check) { return check.state == State::Failure; });
}
