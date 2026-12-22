#include "scripts.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Scripts)
};

// The keys either header family takes, by their lowercase spelling.
const QStringList &keys() {
    static const QStringList all{"schemaVersion", "title",    "mode",          "packageName", "icon",
                                 "iconDark",      "description", "author",     "authorURL",   "currentDirectoryPath",
                                 "needsConfirmation", "refreshTime", "argument1", "argument2", "argument3",
                                 // Omago's own.
                                 "name", "subtitle", "input", "output", "placeholder"};
    return all;
}

QString canonicalKey(const QString &key) {
    for (const QString &known : keys())
        if (known.compare(key, Qt::CaseInsensitive) == 0)
            return known;
    return QString();
}

QString titleCase(QString name) {
    static const QRegularExpression separators("[-_]+");
    name.replace(separators, " ");
    bool start = true;
    for (QChar &c : name) {
        if (start && c.isLetterOrNumber())
            c = c.toUpper();
        start = !(c.isLetterOrNumber() || c == '\'');
    }
    return name.trimmed();
}

QString mode(const QString &word) {
    if (word == "fullOutput" || word == "full-output")
        return QStringLiteral("fullOutput");
    if (word == "compact" || word == "silent" || word == "inline")
        return word;
    return QString();
}

// Raycast writes a refresh time as "10s", "5m", "1h" or "1d".
int seconds(const QString &text) {
    static const QRegularExpression pattern("^\\s*(\\d+)\\s*([smhd]?)\\s*$");
    const QRegularExpressionMatch match = pattern.match(text);
    if (!match.hasMatch())
        return 0;
    const int number = match.captured(1).toInt();
    const QString unit = match.captured(2);
    const int factor = unit == "m" ? 60 : unit == "h" ? 3600 : unit == "d" ? 86400 : 1;
    return number * factor;
}

} // namespace

const QString Scripts::InputArgument = QStringLiteral("input");
const QString Scripts::TerminalGlyph = QStringLiteral(u"\uf120");
const QString Scripts::Prefix = QStringLiteral("script:");

Scripts::Parsed Scripts::parse(const QString &text, const QString &path) {
    static const QRegularExpression header("^(?:#|REM|::|//|--|;)\\s*@(raycast|omago)\\.([\\w-]+)\\s+(.*)$",
                                           QRegularExpression::CaseInsensitiveOption);
    QHash<QString, QString> raycast;
    QHash<QString, QString> omago;
    for (const QString &line : text.split('\n')) {
        const QRegularExpressionMatch match = header.match(line.trimmed());
        if (!match.hasMatch())
            continue;
        const QString key = canonicalKey(match.captured(2));
        if (key.isEmpty())
            continue;
        (match.captured(1).toLower() == "raycast" ? raycast : omago).insert(key, match.captured(3).trimmed());
    }

    // Omago's words win where a script says both; "name" and "subtitle" are
    // the Tuna-style Omago's for title and description.
    QHash<QString, QString> h = raycast;
    for (auto it = omago.constBegin(); it != omago.constEnd(); ++it)
        h.insert(it.key() == "name" ? QStringLiteral("title") : it.key() == "subtitle" ? QStringLiteral("description") : it.key(),
                 it.value());
    const QFileInfo info(path);

    Command command;
    command.path = path;
    if (!raycast.isEmpty()) {
        if (h.value("schemaVersion") != "1")
            return {std::nullopt, Text::tr("needs @raycast.schemaVersion 1")};
        if (h.value("title").isEmpty())
            return {std::nullopt, Text::tr("needs @raycast.title")};
        command.mode = mode(h.value("mode"));
        if (command.mode.isEmpty())
            return {std::nullopt, Text::tr("needs @raycast.mode (fullOutput, compact, silent or inline)")};
    } else {
        // A script of Omago's own needs no headers at all: its file name is
        // its title, and it reports its last line.
        if (h.value("title").isEmpty())
            h.insert("title", titleCase(info.completeBaseName()));
        command.mode = h.contains("mode") ? mode(h.value("mode")) : QStringLiteral("compact");
        if (command.mode.isEmpty())
            return {std::nullopt, Text::tr("@omago.mode must be fullOutput, compact, silent or inline")};
    }
    command.title = h.value("title");
    command.refreshSeconds = std::max(MinRefreshSeconds, seconds(h.value("refreshTime")));
    if (command.mode == "inline" && seconds(h.value("refreshTime")) <= 0)
        command.mode = QStringLiteral("compact");

    const QString output = h.value("output");
    if (!output.isEmpty() && output != "text" && output != "items")
        return {std::nullopt, Text::tr("@omago.output must be text or items")};
    command.output = output;
    const QString input = h.value("input", QStringLiteral("none"));
    if (input != "none" && input != "stdin" && input != "stdin-required")
        return {std::nullopt, Text::tr("@omago.input must be none, stdin or stdin-required")};

    if (command.mode != "inline" && output != "items") {
        for (int n = 1; n <= 3; ++n) {
            const QString raw = h.value(QStringLiteral("argument%1").arg(n));
            if (raw.isEmpty())
                continue;
            QJsonParseError error;
            const QJsonDocument document = QJsonDocument::fromJson(raw.toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !document.isObject())
                return {std::nullopt, Text::tr("argument%1 is not JSON").arg(n)};
            const QJsonObject a = document.object();
            RootSearch::Argument argument;
            argument.name = QStringLiteral("argument%1").arg(n);
            argument.type = a.value("type").toString(QStringLiteral("text"));
            if (argument.type != "text" && argument.type != "password" && argument.type != "dropdown")
                return {std::nullopt, Text::tr("argument%1 has unknown type %2").arg(n).arg(argument.type)};
            if (argument.type == "dropdown") {
                for (const QJsonValue &value : a.value("data").toArray()) {
                    const QJsonObject option = value.toObject();
                    if (!option.contains("value"))
                        continue;
                    const QString v = option.value("value").toVariant().toString();
                    argument.options << RootSearch::Argument::Option{option.value("title").toString(v), v};
                }
                if (argument.options.isEmpty())
                    return {std::nullopt, Text::tr("argument%1 dropdown has no data").arg(n)};
            }
            argument.placeholder = a.value("placeholder").toString();
            if (argument.placeholder.isEmpty())
                argument.placeholder = Text::tr("Argument %1").arg(n);
            argument.required = !a.value("optional").toBool();
            argument.percentEncoded = a.value("percentEncoded").toBool();
            command.arguments << argument;
        }
        if (input != "none") {
            RootSearch::Argument argument;
            argument.name = InputArgument;
            argument.placeholder = h.value("placeholder");
            if (argument.placeholder.isEmpty())
                argument.placeholder = Text::tr("Text");
            argument.required = input == "stdin-required";
            command.arguments << argument;
            command.stdinInput = true;
        }
    }
    // A script filter is given the query, each time it changes.
    if (output == "items")
        command.stdinInput = true;
    command.placeholder = h.value("placeholder");

    const QString dir = info.absolutePath();
    command.packageName = h.value("packageName");
    if (command.packageName.isEmpty())
        command.packageName = titleCase(QFileInfo(dir).fileName());
    command.description = h.value("description");
    command.icon = h.value("icon");
    // Relative to the script's folder; the shell's `cd` resolves "..".
    const QString cwd = h.value("currentDirectoryPath");
    command.cwd = cwd.startsWith('/') ? cwd : dir + "/" + (cwd.isEmpty() ? QStringLiteral(".") : cwd);
    command.needsConfirmation = h.value("needsConfirmation") == "true" && command.mode != "inline";
    return {command, QString()};
}

Scripts::Scan Scripts::scan(const QString &directory) {
    Scan result;
    const QFileInfoList files =
        QDir(directory).entryInfoList(QDir::Files | QDir::Executable, QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
    for (const QFileInfo &info : files) {
        if (!info.isFile() || !info.isExecutable() || info.fileName().contains(".template.") || info.size() <= 0
            || info.size() > MaxBytes)
            continue;
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        // Its first lines, and no more than a page of them for a program
        // that has no lines at all.
        QByteArray head;
        for (int i = 0; i < HeaderLines && !file.atEnd() && head.size() < 16384; ++i)
            head += file.readLine(16384 - head.size());
        const Parsed parsed = parse(QString::fromUtf8(head), info.absoluteFilePath());
        if (parsed.command)
            result.commands << *parsed.command;
        else
            result.problems << info.fileName() + ": " + parsed.error;
    }
    return result;
}

Scripts::Run Scripts::prepare(const Command &command, const QHash<QString, QString> &values) {
    Run run;
    for (int i = 0; i < command.arguments.size(); ++i) {
        const RootSearch::Argument &argument = command.arguments[i];
        QString value = values.value(argument.name);
        if (argument.type != "password")
            value = value.trimmed();
        if (value.isEmpty() && argument.required) {
            run.error = Text::tr("Fill in “%1” first").arg(argument.placeholder);
            run.index = i;
            return run;
        }
        if (!value.isEmpty() && argument.type == "dropdown") {
            bool known = false;
            for (const RootSearch::Argument::Option &option : argument.options)
                known = known || option.value == value;
            if (!known) {
                run.error = Text::tr("“%1” is not one of the choices for %2").arg(value, argument.placeholder);
                run.index = i;
                return run;
            }
        }
        if (command.stdinInput && argument.name == InputArgument)
            run.input = value.toUtf8();
        else
            run.arguments << (argument.percentEncoded ? RootSearch::encodeComponent(value) : value);
    }
    return run;
}

QStringList Scripts::commandLine(const Command &command, const QStringList &arguments) {
    // The arguments are the script's interface, and the script is the
    // user's own: the one place text typed into Omago goes into arguments.
    return QStringList{"bash", "-lc", "cd -- \"$1\" || exit; shift; exec \"$@\" 2>&1", "script", command.cwd, command.path}
           + arguments;
}

QString Scripts::stripAnsi(const QString &text) {
    static const QRegularExpression sequences("\\x1b\\[[0-9;?]*[A-Za-z]|\\x1b\\][^\\x07\\x1b]*(?:\\x07|\\x1b\\\\)");
    QString out = text;
    return out.remove(sequences);
}

QString Scripts::lastLine(const QString &output) {
    const QStringList lines = stripAnsi(output).split('\n');
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        // A line redrawn with carriage returns shows its last version.
        const QString line = it->section('\r', -1).trimmed();
        if (!line.isEmpty())
            return line;
    }
    return QString();
}

Scripts::Result Scripts::outcome(const Command &command, int exitCode, const QString &output) {
    const QString line = lastLine(output);
    if (exitCode == 0)
        return {false, line.isEmpty() ? Text::tr("%1 finished").arg(command.title) : line};
    if (exitCode < 0)
        return {true, Text::tr("%1 could not be started").arg(command.title)};
    return {true, line.isEmpty() ? Text::tr("%1 failed (exit %2)").arg(command.title).arg(exitCode) : line};
}

QString Scripts::cycleOption(const RootSearch::Argument &argument, const QString &value, int step) {
    const QList<RootSearch::Argument::Option> &options = argument.options;
    if (options.isEmpty())
        return QString();
    int at = -1;
    for (int i = 0; i < options.size(); ++i)
        if (options[i].value == value)
            at = i;
    if (at < 0)
        return options[step > 0 ? 0 : options.size() - 1].value;
    const int n = int(options.size());
    return options[((at + step) % n + n) % n].value;
}

QString Scripts::optionTitle(const RootSearch::Argument &argument, const QString &value) {
    for (const RootSearch::Argument::Option &option : argument.options)
        if (option.value == value)
            return option.title;
    return value;
}

QString Scripts::glyphFor(const QString &icon) {
    return !icon.isEmpty() && icon.size() <= 8 && !icon.contains('/') && !icon.contains('.') ? icon : TerminalGlyph;
}

RootSearch::Candidate Scripts::candidate(const Command &command) {
    RootSearch::Candidate c;
    c.id = Prefix + command.path;
    c.kind = QStringLiteral("script");
    c.title = command.title;
    c.subtitle = command.packageName;
    c.keywords << command.packageName;
    if (!command.description.isEmpty())
        c.keywords << command.description;
    c.typeLabel = command.output == "items" ? Text::tr("Script Filter") : Text::tr("Script Command");
    c.glyph = glyphFor(command.icon);
    c.arguments = command.arguments;
    c.target = command.path;
    c.scriptMode = command.output == "items" ? QStringLiteral("filter") : command.mode;
    return c;
}

const QString Scripts::ItemPrefix = QStringLiteral("script-item:");

Scripts::Items Scripts::parseItems(const QByteArray &output, const QString &folder) {
    Items result;
    const QByteArray trimmed = output.trimmed();
    if (trimmed.startsWith('{') || trimmed.startsWith('[')) {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(trimmed, &error);
        if (error.error != QJsonParseError::NoError) {
            result.error = Text::tr("The script printed no valid JSON: %1").arg(error.errorString());
            return result;
        }
        const QJsonArray list = document.isArray() ? document.array() : document.object().value("items").toArray();
        for (const QJsonValue &value : list) {
            const QJsonObject o = value.toObject();
            Item item;
            item.title = o.value("title").toVariant().toString().simplified();
            if (item.title.isEmpty())
                continue;
            item.subtitle = o.value("subtitle").toVariant().toString().simplified();
            // Alfred takes a list of args too; they go as one, a line each.
            const QJsonValue arg = o.value("arg");
            if (arg.isArray()) {
                QStringList args;
                for (const QJsonValue &a : arg.toArray())
                    args << a.toVariant().toString();
                item.arg = args.join('\n');
            } else {
                item.arg = arg.toVariant().toString();
            }
            item.uid = o.value("uid").toVariant().toString();
            item.valid = o.value("valid").toBool(true);
            const QJsonValue icon = o.value("icon");
            if (icon.isObject()) {
                // A file's own icon or its type's (`"type": "fileicon"`)
                // is Alfred's; only a picture to show is taken.
                const QJsonObject i = icon.toObject();
                if (i.value("type").toString().isEmpty() && !i.value("path").toString().isEmpty())
                    item.icon = QDir(folder).absoluteFilePath(i.value("path").toString());
            } else if (icon.isString()) {
                item.glyph = icon.toString().left(8);
            }
            item.copy = o.value("text").toObject().value("copy").toVariant().toString();
            QString url = o.value("url").toString();
            if (url.isEmpty())
                url = o.value("quicklookurl").toString();
            const QString scheme = QUrl(url).scheme();
            if (scheme == "http" || scheme == "https")
                item.url = url;
            result.items << item;
            if (result.items.size() >= MaxItems)
                break;
        }
        return result;
    }
    result.lines = true;
    for (const QString &line : stripAnsi(QString::fromUtf8(output)).split('\n')) {
        Item item;
        item.title = line.simplified();
        if (item.title.isEmpty())
            continue;
        item.arg = line.trimmed();
        result.items << item;
        if (result.items.size() >= MaxItems)
            break;
    }
    return result;
}

RootSearch::Candidate Scripts::itemCandidate(const Item &item, int index, const Command &command) {
    RootSearch::Candidate c;
    c.id = ItemPrefix + QString::number(index);
    c.kind = QStringLiteral("script-item");
    c.title = item.title;
    c.subtitle = item.subtitle;
    c.icon = item.icon;
    c.glyph = !item.glyph.isEmpty() ? item.glyph : item.icon.isEmpty() ? glyphFor(command.icon) : QString();
    c.target = command.path;
    c.url = item.valid ? item.url : QString();
    c.payload = item.valid ? item.arg : QString();
    c.copy = !item.copy.isEmpty() ? item.copy : !item.arg.isEmpty() ? item.arg : item.title;
    return c;
}
