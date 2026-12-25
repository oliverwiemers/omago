#include "hyprsetup.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

namespace {

const QString OwnFile = QStringLiteral("omago.lua");
const QString OpenKeys = QStringLiteral("ALT + SPACE");

// A line without its comment: from `--` on, unless that is inside a string.
QString code(const QString &line) {
    QChar quote;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (!quote.isNull()) {
            if (c == '\\')
                ++i;
            else if (c == quote)
                quote = QChar();
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '-' && i + 1 < line.size() && line.at(i + 1) == '-') {
            return line.left(i);
        }
    }
    return line;
}

// The omago command a line runs, as in "omago toggle" or "uwsm-app -- omago
// daemon": `omago` at the start of a string or after a space, up to the
// string's end.
QString command(const QString &code) {
    static const QRegularExpression pattern(QStringLiteral("(?:\"|\\s)(omago(?:\\s[^\"]*)?)\""));
    const QRegularExpressionMatch match = pattern.match(code);
    return match.hasMatch() ? match.captured(1).simplified() : QString();
}

std::optional<HyprSetup::Bind> bindOn(const QString &code) {
    static const QRegularExpression pattern(QStringLiteral(
        "\\b(?:o\\.(?:re)?bind(?:_toggle|_hold)?|hl\\.bind)\\s*\\(\\s*\"([^\"]+)\"(?:\\s*,\\s*\"([^\"]*)\")?"));
    static const QRegularExpression universal(QStringLiteral("submap_universal\\s*=\\s*true"));
    const QRegularExpressionMatch match = pattern.match(code);
    if (!match.hasMatch())
        return std::nullopt;
    HyprSetup::Bind bind;
    bind.keys = match.captured(1).trimmed();
    bind.description = match.captured(2);
    bind.command = command(code);
    bind.universal = universal.match(code).hasMatch();
    return bind;
}

QStringList luaFiles(const QString &folder) {
    QStringList files;
    QDirIterator it(folder, {QStringLiteral("*.lua")}, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (!QFileInfo(path).fileName().contains(QLatin1String(".bak.")))
            files << path;
    }
    files.sort();
    return files;
}

QStringList linesOf(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).split('\n');
}

QString where(const HyprSetup::Found &found) { return QStringLiteral("%1:%2").arg(found.file).arg(found.line); }
QString where(const HyprSetup::Bind &bind) { return QStringLiteral("%1:%2").arg(bind.file).arg(bind.line); }

bool opens(const HyprSetup::Bind &bind) { return bind.command == "omago" || bind.command == "omago toggle"; }

QString home(const QString &path) {
    const QString root = QDir::homePath();
    return path.startsWith(root + '/') ? "~" + path.mid(root.size()) : path;
}

const char *header = "-- Omago's own Hyprland settings, written by `omago setup hyprland`.\n"
                     "-- hyprland.lua loads it with require(\"hypr.omago\"). Change it as you like:\n"
                     "-- setup asks before it writes this file again, and keeps the old one beside it.\n";

const char *openBlock = "-- Alt+Space opens Omago, and closes it again from inside its submap.\n"
                        "o.rebind(\"ALT + SPACE\", \"Omago\", \"omago toggle\", { submap_universal = true })\n";

const char *submapBlock = "-- While Omago is open and Super is held, Omago enters this submap, so\n"
                          "-- Super+J/K move in its list rather than between windows.\n"
                          "hl.define_submap(\"omago\", function()\n"
                          "  hl.bind(\"SUPER + F24\", hl.dsp.no_op()) -- a submap needs one bind to exist\n"
                          "end)\n";

const char *autostartBlock = "-- The daemon keeps the window ready, so the key opens it at once.\n"
                             "o.launch_on_start(\"omago daemon\")\n";

const char *examples =
    "-- More keys, to take as they are or change: remove the \"-- \" in front.\n"
    "-- o.bind(\"CTRL + ALT + H\", \"Clipboard History\", \"omago toggle clipboard\", { submap_universal = true })\n"
    "-- o.bind(\"CTRL + ALT + X\", \"Text Actions on Selection\", \"omago selection\")\n"
    "-- o.bind(\"CTRL + ALT + LEFT\", \"Left Half\", \"omago run builtin:window-management.leftHalf\")\n"
    "-- o.bind(\"CTRL + ALT + RIGHT\", \"Right Half\", \"omago run builtin:window-management.rightHalf\")\n"
    "-- o.bind(\"CTRL + ALT + F\", \"Maximize\", \"omago run builtin:window-management.maximize\")\n"
    "-- o.bind(\"CTRL + ALT + G\", \"Almost Maximize\", \"omago run builtin:window-management.maximizeAlmost\")\n"
    "-- o.bind(\"CTRL + ALT + BACKSPACE\", \"Restore\", \"omago run builtin:window-management.restore\")\n";

} // namespace

QString HyprSetup::normalKeys(const QString &keys) {
    static const QStringList order{"SUPER", "CTRL", "ALT", "SHIFT"};
    QStringList modifiers;
    QStringList rest;
    for (QString part : keys.split('+', Qt::SkipEmptyParts)) {
        part = part.trimmed().toUpper();
        if (part == "WIN" || part == "LOGO" || part == "MOD4")
            part = "SUPER";
        else if (part == "CONTROL")
            part = "CTRL";
        else if (part == "MOD1")
            part = "ALT";
        if (order.contains(part)) {
            if (!modifiers.contains(part))
                modifiers << part;
        } else if (!part.isEmpty()) {
            rest << part;
        }
    }
    std::sort(modifiers.begin(), modifiers.end(),
              [](const QString &a, const QString &b) { return order.indexOf(a) < order.indexOf(b); });
    return (modifiers + rest).join('+');
}

HyprSetup::Scan HyprSetup::scan(const QString &folder, const QString &omarchy) {
    static const QRegularExpression submap(QStringLiteral("define_submap\\s*\\(\\s*[\"']omago[\"']"));
    static const QRegularExpression require(QStringLiteral("require\\s*\\(?\\s*[\"']hypr\\.omago[\"']"));
    static const QRegularExpression omacast(QStringLiteral("[\"']omacast[: \"']"));
    Scan scan;
    const QDir root(folder);
    for (const QString &path : luaFiles(folder)) {
        const QString name = root.relativeFilePath(path);
        const bool own = name == OwnFile;
        const QStringList lines = linesOf(path);
        if (own) {
            scan.ownExists = true;
            scan.ownText = lines.join('\n');
        }
        for (int i = 0; i < lines.size(); ++i) {
            const QString line = code(lines[i]);
            const Found here{name, i + 1};
            if (std::optional<Bind> bind = bindOn(line)) {
                bind->file = name;
                bind->line = i + 1;
                (own ? scan.own : scan.binds) << *bind;
            }
            if (submap.match(line).hasMatch()) {
                if (own)
                    scan.ownSubmap = true;
                else if (!scan.submap)
                    scan.submap = here;
            }
            if (command(line).startsWith(QLatin1String("omago daemon"))) {
                if (own)
                    scan.ownAutostart = true;
                else if (!scan.autostart)
                    scan.autostart = here;
            }
            if (!own && !scan.required && require.match(line).hasMatch())
                scan.required = here;
            if (!own && !scan.omacast && omacast.match(line).hasMatch())
                scan.omacast = here;
        }
    }
    // Omarchy's: only what it binds, by its own paths.
    const QString defaults = omarchy + "/default/hypr";
    for (const QString &path : luaFiles(defaults)) {
        const QStringList lines = linesOf(path);
        for (int i = 0; i < lines.size(); ++i) {
            if (std::optional<Bind> bind = bindOn(code(lines[i]))) {
                bind->file = "default/hypr/" + QDir(defaults).relativeFilePath(path);
                bind->line = i + 1;
                scan.defaults << *bind;
            }
        }
    }
    return scan;
}

std::optional<HyprSetup::Bind> HyprSetup::opener(const Scan &scan) {
    for (const Bind &bind : scan.binds)
        if (opens(bind))
            return bind;
    if (scan.required)
        for (const Bind &bind : scan.own)
            if (opens(bind))
                return bind;
    return std::nullopt;
}

HyprSetup::Plan HyprSetup::plan(const Scan &scan) {
    Plan plan;
    QStringList blocks{QString::fromUtf8(header)};
    std::optional<Bind> open;
    for (const Bind &bind : scan.binds)
        if (opens(bind)) {
            open = bind;
            break;
        }
    if (open) {
        plan.kept << QStringLiteral("%1 opens Omago (%2)").arg(open->keys, where(*open));
        blocks << QStringLiteral("-- %1 opens Omago in %2 already.\n").arg(open->keys, where(*open));
    } else {
        plan.adds << QStringLiteral("%1 opens Omago (omago toggle)").arg(OpenKeys);
        blocks << QString::fromUtf8(openBlock);
        const QString keys = normalKeys(OpenKeys);
        for (const Bind &bind : scan.binds)
            if (normalKeys(bind.keys) == keys)
                plan.notes << QStringLiteral("%1 runs \"%2\" in %3: omago.lua takes the key, as long as hyprland.lua loads it after that file")
                                  .arg(bind.keys, bind.description.isEmpty() ? bind.command : bind.description, where(bind));
        for (const Bind &bind : scan.defaults)
            if (normalKeys(bind.keys) == keys)
                plan.notes << QStringLiteral("Omarchy binds %1 to \"%2\" (%3): omago.lua takes the key")
                                  .arg(bind.keys, bind.description, where(bind));
    }
    if (scan.submap) {
        plan.kept << QStringLiteral("the omago submap (%1)").arg(where(*scan.submap));
        blocks << QStringLiteral("-- The omago submap is defined in %1 already.\n").arg(where(*scan.submap));
    } else {
        plan.adds << QStringLiteral("the omago submap, so Super+J/K move in Omago's list");
        blocks << QString::fromUtf8(submapBlock);
    }
    if (scan.autostart) {
        plan.kept << QStringLiteral("omago daemon at login (%1)").arg(where(*scan.autostart));
        blocks << QStringLiteral("-- omago daemon starts at login from %1 already.\n").arg(where(*scan.autostart));
    } else {
        plan.adds << QStringLiteral("omago daemon at login, so the first press opens it at once");
        blocks << QString::fromUtf8(autostartBlock);
    }
    blocks << QString::fromUtf8(examples);
    plan.text = blocks.join('\n');

    // What omago.lua gives already, once hyprland.lua loads it: setup has
    // nothing to do while it gives what the other files lack.
    const bool loaded = scan.required.has_value();
    std::optional<Bind> ownOpen;
    for (const Bind &bind : scan.own)
        if (opens(bind) && !ownOpen)
            ownOpen = bind;
    const bool openMissing = !open && !(loaded && ownOpen);
    const bool submapMissing = !scan.submap && !(loaded && scan.ownSubmap);
    const bool autostartMissing = !scan.autostart && !(loaded && scan.ownAutostart);
    plan.needed = openMissing || submapMissing || autostartMissing;
    if (!plan.needed) {
        if (!open)
            plan.kept << QStringLiteral("%1 opens Omago (%2)").arg(ownOpen->keys, where(*ownOpen));
        if (!scan.submap)
            plan.kept << QStringLiteral("the omago submap (%1)").arg(OwnFile);
        if (!scan.autostart)
            plan.kept << QStringLiteral("omago daemon at login (%1)").arg(OwnFile);
    }
    return plan;
}

int HyprSetup::run(const Options &options) {
    const QString hyprland = options.folder + "/hyprland.lua";
    const QString file = options.folder + "/" + OwnFile;
    if (!QFileInfo(hyprland).isFile()) {
        options.out(QStringLiteral("omago: there is no %1; setup writes for Hyprland's Lua config, as Omarchy has it")
                        .arg(home(hyprland)));
        return 1;
    }
    const Scan scan = HyprSetup::scan(options.folder, options.omarchy);
    const Plan plan = HyprSetup::plan(scan);
    QStringList lines;
    if (scan.omacast)
        lines << QStringLiteral("! omacast still has a line in %1; it is disabled, so that key does nothing").arg(where(*scan.omacast));

    if (!plan.needed) {
        lines << QStringLiteral("Your Hyprland config has everything Omago needs:");
        for (const QString &kept : plan.kept)
            lines << "  = " + kept;
        if (scan.ownExists && !scan.required)
            lines << QStringLiteral("%1 is not loaded, and needn't be.").arg(home(file));
        options.out(lines.join('\n'));
        return 0;
    }

    if (scan.ownExists && scan.ownText == plan.text) {
        lines << QStringLiteral("%1 is up to date.").arg(home(file));
        if (!scan.required)
            lines << QStringLiteral("Hyprland loads it once you add this line to the end of %1:\n  require(\"hypr.omago\")")
                         .arg(home(hyprland));
        options.out(lines.join('\n'));
        return 0;
    }
    lines << QStringLiteral("Omago would write %1 with:").arg(home(file));
    for (const QString &add : plan.adds)
        lines << "  + " + add;
    if (!plan.kept.isEmpty()) {
        lines << QStringLiteral("Already in your config:");
        for (const QString &kept : plan.kept)
            lines << "  = " + kept;
    }
    for (const QString &note : plan.notes)
        lines << "  ! " + note;
    const QString backup = QStringLiteral("%1.bak.%2").arg(file).arg(options.now);
    if (scan.ownExists)
        lines << QStringLiteral("The omago.lua there now is kept as %1.").arg(home(backup));
    if (!scan.required)
        lines << QStringLiteral("Hyprland loads it once you add this line to the end of %1:\n  require(\"hypr.omago\")")
                     .arg(home(hyprland));
    if (options.print) {
        lines << QString() << QStringLiteral("-- %1").arg(home(file)) << plan.text;
        options.out(lines.join('\n'));
        return 0;
    }
    options.out(lines.join('\n'));

    if (!options.yes && !(options.ask && options.ask(QStringLiteral("Write %1? [y/N] ").arg(home(file))))) {
        options.out(QStringLiteral("Nothing was written."));
        return 1;
    }
    if (scan.ownExists && !QFile::copy(file, backup)) {
        options.out(QStringLiteral("omago: could not keep the old omago.lua as %1").arg(home(backup)));
        return 1;
    }
    QSaveFile save(file);
    save.setDirectWriteFallback(false);
    if (!save.open(QIODevice::WriteOnly) || save.write(plan.text.toUtf8()) < 0 || !save.commit()) {
        options.out(QStringLiteral("omago: could not write %1: %2").arg(home(file), save.errorString()));
        return 1;
    }
    options.out(QStringLiteral("Wrote %1.").arg(home(file)));

    if (!scan.required) {
        options.out(QStringLiteral("Add the line above to hyprland.lua; Hyprland reads the file once you save it."));
        return 0;
    }
    if (!options.hyprland || !options.hyprctl) {
        options.out(QStringLiteral("Hyprland reads it when it next starts."));
        return 0;
    }
    QByteArray output;
    if (options.hyprctl({QStringLiteral("reload")}, &output) != 0) {
        options.out(QStringLiteral("omago: hyprctl reload failed: %1").arg(QString::fromUtf8(output).trimmed()));
        return 1;
    }
    output.clear();
    options.hyprctl({QStringLiteral("configerrors")}, &output);
    const QString errors = QString::fromUtf8(output).trimmed();
    if (!errors.isEmpty()) {
        options.out(QStringLiteral("Hyprland reports problems in its config:\n%1").arg(errors));
        return 1;
    }
    options.out(QStringLiteral("Hyprland has loaded it."));
    return 0;
}
