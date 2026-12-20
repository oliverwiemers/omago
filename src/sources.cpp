#include "sources.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <algorithm>

#include "windowlayout.h"

namespace {

bool truthy(const QString &value) { return value.compare("true", Qt::CaseInsensitive) == 0; }

QStringList listValue(const QString &value) { return value.split(';', Qt::SkipEmptyParts); }

// JSONC is JSON with comments and trailing commas, which QJsonDocument takes
// neither of. Both are removed outside of strings only, so a "//" in a URL
// or a comma in a label stays.
QByteArray plainJson(const QByteArray &jsonc) {
    QByteArray withoutComments;
    withoutComments.reserve(jsonc.size());
    bool inString = false, escaped = false;
    for (qsizetype i = 0; i < jsonc.size(); ++i) {
        const char c = jsonc[i];
        if (inString) {
            withoutComments += c;
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == '"')
                inString = false;
        } else if (c == '"') {
            inString = true;
            withoutComments += c;
        } else if (c == '/' && i + 1 < jsonc.size() && jsonc[i + 1] == '/') {
            i = jsonc.indexOf('\n', i);
            if (i < 0)
                break;
            withoutComments += '\n';
        } else if (c == '/' && i + 1 < jsonc.size() && jsonc[i + 1] == '*') {
            i = jsonc.indexOf("*/", i + 2);
            if (i < 0)
                break;
            ++i;
        } else {
            withoutComments += c;
        }
    }

    QByteArray plain;
    plain.reserve(withoutComments.size());
    inString = escaped = false;
    for (qsizetype i = 0; i < withoutComments.size(); ++i) {
        const char c = withoutComments[i];
        if (inString) {
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == '"')
                inString = false;
        } else if (c == '"') {
            inString = true;
        } else if (c == ',') {
            qsizetype next = i + 1;
            while (next < withoutComments.size() && QChar::isSpace(uchar(withoutComments[next])))
                ++next;
            if (next < withoutComments.size() && (withoutComments[next] == '}' || withoutComments[next] == ']'))
                continue;
        }
        plain += c;
    }
    return plain;
}

Item pathItem(const QFileInfo &info) {
    Item item;
    item.kind = info.isDir() ? Item::Folder : Item::File;
    item.value = info.absoluteFilePath();
    item.id = "file:" + item.value;
    item.title = info.fileName().isEmpty() ? item.value : info.fileName();
    item.subtitle = Sources::shortened(info.absolutePath());
    item.icon = info.isDir() ? "glyph:folder" : "glyph:file";
    item.source = "files";
    return item;
}

// A path as it was written, read the one way everything else names what is
// there: "~" as the home directory and no slash at the end, so "~/Documents/"
// is the same item as the Documents a walk of "~" finds.
QFileInfo located(const QString &path) { return QFileInfo(QDir::cleanPath(Config::expand(path))); }

QString shellQuoted(const QString &text) { return "'" + QString(text).replace("'", "'\\''") + "'"; }

} // namespace

namespace {
QString homeOverride;
}

void Sources::setHome(const QString &path) { homeOverride = path; }

QString Sources::shortened(const QString &path) {
    const QString home = homeOverride.isEmpty() ? QDir::homePath() : homeOverride;
    if (path == home)
        return "~";
    if (path.startsWith(home + "/"))
        return "~" + path.mid(home.size());
    return path;
}

QStringList Sources::hides(const QByteArray &contents) {
    QStringList ids;
    for (const QByteArray &line : contents.split('\n')) {
        const QString id = QString::fromUtf8(line).trimmed();
        if (!id.isEmpty() && !id.startsWith('#'))
            ids << id;
    }
    return ids;
}

Item Sources::desktopEntry(const QString &path, const QString &id, const QString &language) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QHash<QString, QString> entry;
    bool main = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith('[')) {
            // Only the entry itself; its [Desktop Action …] groups come after.
            main = line == "[Desktop Entry]";
            continue;
        }
        const qsizetype equals = line.indexOf('=');
        if (!main || line.startsWith('#') || equals <= 0)
            continue;
        const QString key = line.left(equals).trimmed();
        if (!entry.contains(key))
            entry[key] = line.mid(equals + 1).trimmed();
    }
    if (entry.value("Type") != "Application" || truthy(entry.value("NoDisplay")) || truthy(entry.value("Hidden")))
        return {};

    // An entry can be for some desktops only; Omarchy's is Hyprland.
    const QStringList desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP", "Hyprland").split(':', Qt::SkipEmptyParts);
    auto names = [&](const QString &key) {
        const QStringList listed = listValue(entry.value(key));
        return std::any_of(listed.begin(), listed.end(), [&](const QString &name) { return desktops.contains(name); });
    };
    if ((entry.contains("OnlyShowIn") && !names("OnlyShowIn")) || names("NotShowIn"))
        return {};

    // Name[pt_BR], then Name[pt], then Name.
    auto localized = [&](const QString &key) {
        const QString full = QString(language).replace('-', '_');
        for (const QString &code : {full, full.section('_', 0, 0)}) {
            const QString value = entry.value(key + "[" + code + "]");
            if (!value.isEmpty())
                return value;
        }
        return entry.value(key);
    };

    Item item;
    item.kind = Item::App;
    item.id = "app:" + id;
    item.title = localized("Name");
    if (item.title.isEmpty())
        return {};
    item.subtitle = localized("GenericName");
    item.icon = entry.value("Icon");
    item.value = id;
    item.source = "applications";

    // The program's own name finds it too: "code" for Visual Studio Code.
    QString program;
    for (const QString &word : entry.value("Exec").split(' ', Qt::SkipEmptyParts)) {
        if (word == "env" || word.contains('='))
            continue;
        program = QFileInfo(QString(word).remove('"')).fileName();
        break;
    }
    QStringList keys{item.subtitle, entry.value("Name"), program};
    keys += listValue(localized("Keywords"));
    for (const QString &key : keys)
        if (!key.isEmpty() && key.compare(item.title, Qt::CaseInsensitive) != 0 && !item.keys.contains(key))
            item.keys << key;

    item.extra["path"] = path;
    item.extra["class"] = entry.value("StartupWMClass");
    item.extra["program"] = program;
    return item;
}

QList<Item> Sources::applications(const QStringList &dataDirectories, const QStringList &hidden, const QString &language) {
    QList<Item> apps;
    QSet<QString> seen;
    for (const QString &directory : dataDirectories) {
        const QDir root(directory + "/applications");
        QDirIterator files(root.path(), {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (files.hasNext()) {
            const QString path = files.next();
            QString id = root.relativeFilePath(path).replace('/', '-');
            id.chop(QString(".desktop").size());
            // An entry seen earlier wins even when it says to hide the app:
            // that is how a user masks a system entry.
            if (seen.contains(id))
                continue;
            seen << id;
            if (hidden.contains(id))
                continue;
            const Item item = desktopEntry(path, id, language);
            if (item.isValid())
                apps << item;
        }
    }
    std::sort(apps.begin(), apps.end(),
              [](const Item &a, const Item &b) { return a.title.compare(b.title, Qt::CaseInsensitive) < 0; });
    return apps;
}

Item Sources::path(const QString &path) {
    const QFileInfo info = located(path);
    return info.exists() ? pathItem(info) : Item();
}

QList<Item> Sources::folder(const QString &path, int limit) {
    QList<Item> items;
    const QDir directory(Config::expand(path));
    for (const QFileInfo &info : directory.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
                                                         QDir::Name | QDir::DirsFirst | QDir::IgnoreCase)) {
        if (items.size() >= limit)
            break;
        items << pathItem(info);
    }
    return items;
}

QList<Item> Sources::files(const QList<Config::Folder> &folders, const QStringList &ignore, int limit) {
    QList<Item> items;
    QSet<QString> seen;
    // Folder by folder, the nearer levels first, so when the limit cuts the
    // list short it is the deep end that goes missing.
    QList<QPair<QString, int>> queue;
    for (const Config::Folder &folder : folders) {
        const QFileInfo root = located(folder.path);
        if (!root.isDir())
            continue;
        if (!seen.contains(root.absoluteFilePath())) {
            seen << root.absoluteFilePath();
            items << pathItem(root);
        }
        queue << qMakePair(root.absoluteFilePath(), folder.depth);
    }
    for (qsizetype next = 0; next < queue.size() && items.size() < limit; ++next) {
        const auto [directory, depth] = queue[next];
        for (const QFileInfo &info : QDir(directory).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
                                                                   QDir::Name | QDir::DirsFirst | QDir::IgnoreCase)) {
            if (items.size() >= limit)
                break;
            if (ignore.contains(info.fileName()))
                continue;
            const QString path = info.absoluteFilePath();
            // A link to a folder is listed like any folder, but not walked
            // into: it may lead back to where the walk came from.
            if (info.isDir() && !info.isSymLink() && depth > 1)
                queue << qMakePair(path, depth - 1);
            if (seen.contains(path))
                continue;
            seen << path;
            items << pathItem(info);
        }
    }
    return items;
}

QList<Item> Sources::omarchyMenu(const QByteArray &jsonc, const QJsonObject &translations) {
    static const QRegularExpression route("^[A-Za-z0-9._-]+$");
    const QJsonObject menu = QJsonDocument::fromJson(plainJson(jsonc)).object();
    auto label = [&](const QString &id) {
        const QString translated = translations.value(id).toObject().value("label").toString();
        return translated.isEmpty() ? menu.value(id).toObject().value("label").toString() : translated;
    };

    QList<Item> items;
    for (auto entry = menu.begin(); entry != menu.end(); ++entry) {
        const QString id = entry.key();
        const QJsonObject fields = entry.value().toObject();
        if (!route.match(id).hasMatch() || label(id).isEmpty())
            continue;

        Item item;
        item.kind = Item::Command;
        item.id = "omarchy:" + id;
        item.title = label(id);
        item.source = "omarchy";
        // Where the entry sits in the menu: "Appearance › Windows".
        QStringList crumbs;
        const QStringList parts = id.split('.');
        for (int depth = 1; depth < parts.size(); ++depth) {
            const QString ancestor = label(parts.mid(0, depth).join('.'));
            if (!ancestor.isEmpty())
                crumbs << ancestor;
        }
        item.subtitle = crumbs.isEmpty() ? "Omarchy" : crumbs.join(" › ");
        const QString glyph = fields.value("icon").toString();
        item.icon = glyph.isEmpty() ? "glyph:command" : "text:" + glyph;
        for (const QJsonValue &alias : fields.value("aliases").toArray())
            item.keys << alias.toString();
        const QString description = translations.value(id).toObject().value("description").toString();
        item.keys << (description.isEmpty() ? fields.value("description").toString() : description);
        item.keys.removeAll(QString());

        // An entry with an action runs it; one without is a submenu, which
        // the Omarchy menu itself opens.
        const QString action = fields.value("action").toString();
        item.value = action.isEmpty() ? "omarchy menu summon " + id : action;
        item.extra["submenu"] = action.isEmpty();
        item.extra["when"] = fields.value("when").toString();
        item.extra["route"] = id;
        items << item;
    }
    return items;
}

QByteArray Sources::menuConditions(const QList<Item> &menu) {
    QString script = "check() { if eval \"$2\" >/dev/null 2>&1; then printf '%s\\n' \"$1\"; fi; }\n";
    for (const Item &item : menu) {
        const QString condition = item.extra.value("when").toString();
        if (!condition.isEmpty())
            script += "check " + shellQuoted(item.id) + " " + shellQuoted(condition) + " &\n";
    }
    return (script + "wait\n").toUtf8();
}

QList<Item> Sources::links(const QList<Config::Link> &links) {
    QList<Item> items;
    for (const Config::Link &link : links) {
        Item item;
        item.kind = Item::Link;
        item.id = "link:" + link.name;
        item.title = link.name;
        item.subtitle = QUrl(QString(link.url).replace("{{input}}", "x").replace("{{clipboard}}", "x")).host();
        item.keys = {item.subtitle};
        item.icon = "glyph:link";
        item.value = link.url;
        item.source = "links";
        items << item;
    }
    return items;
}

QList<Item> Sources::custom(const QList<Config::Custom> &custom) {
    static const QRegularExpression scheme("^[a-z][a-z0-9+.-]*:(//)?\\S+$", QRegularExpression::CaseInsensitiveOption);
    QList<Item> items;
    for (const Config::Custom &entry : custom) {
        // Only what is written out as a path is looked for on disk: a word
        // that names a file wherever Bonito happened to start stays text.
        Item item = QDir::isAbsolutePath(Config::expand(entry.value)) ? path(entry.value) : Item();
        if (!item.isValid() && scheme.match(entry.value).hasMatch()) {
            item.kind = Item::Url;
            item.value = entry.value;
            item.icon = "glyph:link";
        } else if (!item.isValid()) {
            item = Item::text(entry.value);
        }
        item.id = "item:" + entry.name;
        item.title = entry.name;
        item.subtitle = entry.value.simplified().left(80);
        item.source = "items";
        items << item;
    }
    return items;
}

QList<Item> Sources::emoji(const QByteArray &json) {
    QList<Item> items;
    for (const QJsonValue &entry : QJsonDocument::fromJson(json).array()) {
        const QString symbol = entry.toObject().value("e").toString();
        if (symbol.isEmpty())
            continue;
        Item item;
        item.kind = Item::Emoji;
        item.id = "emoji:" + symbol;
        item.title = entry.toObject().value("k").toString();
        item.icon = "text:" + symbol;
        item.value = symbol;
        item.source = "emoji";
        items << item;
    }
    return items;
}

QList<Item> Sources::clipboard(const QByteArray &json) {
    QList<Item> items;
    const QJsonArray entries = QJsonDocument::fromJson(json).array();
    for (int i = 0; i < entries.size(); ++i) {
        const QJsonObject entry = entries[i].toObject();
        Item item;
        if (entry.value("type").toString() == "text") {
            const QString text = entry.value("text").toString();
            if (text.trimmed().isEmpty())
                continue;
            item = Item::text(text);
            item.title = text.simplified().left(200);
            item.icon = "glyph:clipboard";
        } else if (entry.value("type").toString() == "image") {
            item = path(entry.value("path").toString());
            if (!item.isValid())
                continue;
            item.title = QObject::tr("Image");
            // The picture itself is its icon.
            item.icon = item.value;
            item.extra["mime"] = entry.value("mime").toString();
        } else {
            continue;
        }
        item.id = "clip:" + QString::number(i);
        item.subtitle = entry.value("capturedAt").toString();
        item.source = "clipboard";
        items << item;
    }
    return items;
}

namespace {

// A script names its icon as a theme icon, a picture beside it or anywhere,
// or a character to show, which is how Raycast's emoji arrive.
QString scriptIcon(const QString &icon, const QString &directory) {
    if (icon.isEmpty() || icon.startsWith("http:") || icon.startsWith("https:"))
        return "glyph:script";
    // "org.gnome.Nautilus" is a theme icon's name, "icon.png" a picture.
    const QString path = QDir(directory).absoluteFilePath(Config::expand(icon));
    if (icon.contains('/') || QFileInfo(path).isFile())
        return QFileInfo(path).isFile() ? path : QString("glyph:script");
    for (const QChar c : icon)
        if (c.unicode() > 127)
            return "text:" + icon;
    return icon;
}

} // namespace

Item Sources::script(const QString &path) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray first = file.readLine();
    // A script is something that can be run: marked executable, or opening
    // with the line that says what runs it.
    if (!info.isExecutable() && !first.startsWith("#!"))
        return {};
    if (first.contains('\0'))
        return {};

    // What the script declares about itself, in the comment lines it opens
    // with: "# @bonito.name Resize Images".
    QHash<QString, QString> header;
    QHash<QString, QString> raycast;
    QStringList options;
    QByteArray line = first;
    for (int read = 0; read < 80; ++read) {
        QString text = QString::fromUtf8(line).trimmed();
        if (!text.isEmpty()) {
            bool comment = false;
            for (const QString &prefix : {QString("#"), QString("//"), QString("--"), QString(";")}) {
                if (text.startsWith(prefix)) {
                    text = text.mid(prefix.size()).trimmed();
                    comment = true;
                    break;
                }
            }
            if (!comment)
                break;
            // Tuna's scripts say the same as Bonito's under their own name,
            // and Raycast's script commands are read for what they share.
            const QString word = text.section(' ', 0, 0);
            const QString value = text.section(' ', 1).trimmed();
            if (word.startsWith("@bonito.") || word.startsWith("@tuna.")) {
                const QString key = word.section('.', 1);
                if (key == "input-option")
                    options << value;
                else
                    header[key] = value;
            } else if (word.startsWith("@raycast.")) {
                raycast[word.mid(9)] = value;
            }
        }
        if (file.atEnd())
            break;
        line = file.readLine();
    }

    // A Raycast script command, in Bonito's words. Its own words win where a
    // script has both.
    if (!raycast.isEmpty()) {
        auto adopt = [&](const QString &key, const QString &value) {
            if (!value.isEmpty() && !header.contains(key))
                header[key] = value;
        };
        adopt("name", raycast.value("title"));
        adopt("subtitle", raycast.value("description", raycast.value("packageName")));
        adopt("icon", raycast.value("icon"));
        // Full output and an inline line are something to go on with; a
        // compact or silent script reports its last line once it is done.
        const QString mode = raycast.value("mode").toLower();
        if (mode == "fulloutput" || mode == "inline") {
            adopt("output", "text");
        } else if (mode == "compact" || mode == "silent") {
            adopt("output", "text");
            adopt("mode", "background");
        }
        // Bonito passes one text, so the first argument is the one it fills.
        const QJsonObject argument = QJsonDocument::fromJson(raycast.value("argument1").toUtf8()).object();
        if (!argument.isEmpty()) {
            adopt("input", "arguments");
            adopt("input-required", argument.value("optional").toBool() ? "false" : "true");
            adopt("placeholder", argument.value("placeholder").toString());
            for (const QJsonValue choice : argument.value("data").toArray())
                options << choice.toObject().value("value").toString();
        } else {
            adopt("input", "none");
        }
    }

    Item item;
    item.kind = Item::Script;
    item.id = "script:" + info.absoluteFilePath();
    item.value = info.absoluteFilePath();
    item.source = "scripts";
    item.title = header.value("name", header.value("title"));
    if (item.title.isEmpty()) {
        item.title = info.completeBaseName().replace('-', ' ').replace('_', ' ');
        if (!item.title.isEmpty())
            item.title[0] = item.title[0].toUpper();
    }
    item.subtitle = header.value("subtitle", QObject::tr("Script"));
    item.icon = scriptIcon(header.value("icon"), info.absolutePath());
    item.keys = {info.fileName()};

    // A value the script got wrong falls back to the default rather than
    // making the script unusable.
    QString input = header.value("input", "arguments");
    bool required = header.value("input-required") == "true";
    if (input == "required" || input == "arguments-required") {
        input = "arguments";
        required = true;
    } else if (input == "stdin-required") {
        input = "stdin";
        required = true;
    } else if (input != "stdin" && input != "none") {
        input = "arguments";
    }
    const QString output = header.value("output");
    item.extra["input"] = input;
    item.extra["required"] = required && input != "none";
    item.extra["options"] = options;
    item.extra["output"] = output == "text" || output == "files" ? output : "none";
    item.extra["background"] = header.value("mode") == "background";
    item.extra["placeholder"] = header.value("placeholder");
    return item;
}

QList<Item> Sources::scripts(const QStringList &directories) {
    QList<Item> items;
    for (const QString &directory : directories) {
        for (const QFileInfo &info : QDir(Config::expand(directory)).entryInfoList(QDir::Files, QDir::Name | QDir::IgnoreCase)) {
            const Item item = script(info.absoluteFilePath());
            if (item.isValid())
                items << item;
        }
    }
    return items;
}

QList<Item> Sources::windows(const QByteArray &json) {
    QList<Item> items;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject client = value.toObject();
        const QString address = client.value("address").toString();
        if (address.isEmpty() || !client.value("mapped").toBool(true))
            continue;
        Item item;
        item.kind = Item::Window;
        item.id = "window:" + address;
        item.value = address;
        item.source = "windows";
        const QString application = client.value("class").toString();
        item.title = client.value("title").toString();
        if (item.title.isEmpty())
            item.title = application;
        const QString workspace = client.value("workspace").toObject().value("name").toString();
        item.subtitle = workspace.isEmpty() ? application : QObject::tr("%1 · Workspace %2").arg(application, workspace);
        item.keys = {application};
        item.icon = "glyph:window";
        item.extra["class"] = application;
        item.extra["initialClass"] = client.value("initialClass").toString();
        item.extra["recency"] = client.value("focusHistoryID").toInt(1000);
        items << item;
    }
    std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        return a.extra.value("recency").toInt() < b.extra.value("recency").toInt();
    });
    return items;
}

QList<Item> Sources::context() {
    auto meta = [](const QString &name, const QString &title, const QString &subtitle, const QString &icon) {
        Item item;
        item.kind = Item::Meta;
        item.id = "meta:" + name;
        item.value = name;
        item.title = title;
        item.subtitle = subtitle;
        item.icon = icon;
        item.source = "context";
        return item;
    };
    return {meta("selection", QObject::tr("Current Selection"), QObject::tr("The text selected in the window behind"),
                 "glyph:text"),
            meta("clipboard", QObject::tr("Current Clipboard"), QObject::tr("What was copied last"), "glyph:clipboard"),
            meta("download", QObject::tr("Last Download"), QObject::tr("The newest file in Downloads"), "glyph:file")};
}

QList<Item> Sources::themes(const QStringList &folders, const QStringList &directories, const QString &current) {
    QList<Item> items;
    for (const QString &folder : folders) {
        if (folder.isEmpty())
            continue;
        Item item;
        item.kind = Item::Theme;
        item.id = "theme:" + folder;
        item.value = folder;
        // Named as Omarchy names it: "tokyo-night" is Tokyo Night.
        QString title = folder;
        for (qsizetype i = 0; i < title.size(); ++i) {
            if (i == 0 || title[i - 1] == '-')
                title[i] = title[i].toUpper();
        }
        item.title = title.replace('-', ' ');
        item.subtitle = folder == current ? QObject::tr("Current Theme") : QObject::tr("Theme");
        item.keys = {folder, QObject::tr("Theme")};
        item.icon = "glyph:theme";
        for (const QString &directory : directories) {
            const QString preview = directory + "/" + folder + "/preview.png";
            if (QFileInfo(directory + "/" + folder).isDir()) {
                if (QFileInfo(preview).isFile())
                    item.icon = preview;
                break;
            }
        }
        item.extra["current"] = folder == current;
        item.source = "themes";
        items << item;
    }
    return items;
}

QList<Item> Sources::layouts() {
    QList<Item> items;
    for (const WindowLayout::Command &command : WindowLayout::commands()) {
        Item item;
        item.kind = Item::Command;
        item.id = "layout:" + command.name;
        item.value = "bonito:layout:" + command.name;
        item.title = command.title;
        item.subtitle = QObject::tr("Window Layout");
        item.icon = "glyph:layout";
        item.source = "layouts";
        items << item;
    }
    return items;
}

QList<Item> Sources::combo(const QList<Config::Binding> &bindings) {
    QList<Item> items;
    std::function<void(const QList<Config::Binding> &, const QStringList &, const QStringList &)> walk;
    walk = [&](const QList<Config::Binding> &level, const QStringList &keys, const QStringList &trail) {
        for (const Config::Binding &binding : level) {
            const QStringList pressed = keys + QStringList{binding.key};
            const QString name = binding.label.isEmpty() ? binding.key : binding.label;
            Item item;
            item.kind = Item::Command;
            item.id = "keys:" + pressed.join(' ');
            item.value = "bonito:combo:" + pressed.join(' ');
            item.title = name;
            // Where it is, and the keys that reach it in Combo Mode.
            item.subtitle = (trail.isEmpty() ? QObject::tr("Combo Keys") : trail.join(" › ")) + " · " + pressed.join(' ');
            item.icon = "glyph:keys";
            item.source = "combo";
            items << item;
            if (binding.isGroup())
                walk(binding.bindings, pressed, trail + QStringList{name});
        }
    };
    walk(bindings, {}, {});
    return items;
}

QList<Item> Sources::commands() {
    auto command = [](const QString &name, const QString &title) {
        Item item;
        item.kind = Item::Command;
        item.id = "bonito:" + name;
        item.value = "bonito:" + name;
        item.title = title;
        item.subtitle = "Bonito";
        item.icon = "glyph:command";
        item.source = "commands";
        return item;
    };
    Item color = command("color", QObject::tr("Color Picker"));
    color.icon = "glyph:theme";
    return {command("rescan", QObject::tr("Rescan Sources")), command("config", QObject::tr("Open Configuration File")),
            command("shortcuts", QObject::tr("Keyboard Shortcuts")), command("quit", QObject::tr("Quit Bonito")), color};
}

Item Sources::catalog(const QString &source) {
    Item item;
    item.kind = Item::Catalog;
    item.id = "catalog:" + source;
    item.value = source;
    item.subtitle = QObject::tr("Source");
    item.source = "catalogs";
    item.icon = "glyph:catalog";
    if (source == "applications")
        item.title = QObject::tr("Applications");
    else if (source == "omarchy")
        item.title = QObject::tr("Omarchy Menu");
    else if (source == "windows")
        item.title = QObject::tr("Open Windows");
    else if (source == "links")
        item.title = QObject::tr("Smart Links");
    else if (source == "emoji")
        item.title = QObject::tr("Emoji");
    else if (source == "clipboard")
        item.title = QObject::tr("Clipboard History");
    else if (source == "scripts")
        item.title = QObject::tr("Scripts");
    else if (source == "themes")
        item.title = QObject::tr("Themes");
    else if (source == "layouts")
        item.title = QObject::tr("Window Layouts");
    else if (source == "combo")
        item.title = QObject::tr("Combo Keys");
    else
        return {};
    return item;
}
