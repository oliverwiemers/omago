#include "rootsearch.h"

#include "quicklinks.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "windowmanagement.h"
#include "clipboardhistory.h"
#include "files.h"

namespace {

// The texts' translation context, as a QObject's Text::tr() would give it.
struct Text {
    Q_DECLARE_TR_FUNCTIONS(RootSearch)
};

// An alias as words: "power-menu" -> "power menu", "nightLight" -> "night Light".
QString words(const QString &value) {
    static const QRegularExpression camel("([a-z0-9])([A-Z])");
    static const QRegularExpression separators("[._:/\\\\-]+");
    return QString(value).replace(camel, "\\1 \\2").replace(separators, " ").trimmed();
}

// The English text stays a keyword when the shown one is translated.
void keepEnglish(RootSearch::Candidate &candidate, const QString &english) {
    if (candidate.title != english && !candidate.keywords.contains(english))
        candidate.keywords << english;
}

bool passesFilter(const RootSearch::Candidate &candidate, const QString &filter) {
    if (filter.isEmpty() || filter == "all")
        return true;
    return (candidate.type == "application") == (filter == "applications");
}

Ranker::Options rankOptions(const RootSearch::Context &context) {
    Ranker::Options options;
    options.sensitivity = context.sensitivity;
    options.nowMs = context.nowMs;
    options.fleaHits = context.fleaHits;
    return options;
}

// Ranks decorated candidates and hands back the ones that matched, best
// first. The ranker sees only its own part of each candidate; a record's
// place in that list says which candidate it was.
QList<RootSearch::Candidate> ranked(const QList<RootSearch::Candidate> &candidates, const QString &query,
                                    const Ranker::Options &options) {
    QList<Ranker::Candidate> base;
    base.reserve(candidates.size());
    for (const RootSearch::Candidate &candidate : candidates)
        base << static_cast<const Ranker::Candidate &>(candidate);
    QList<RootSearch::Candidate> out;
    for (const Ranker::Record &record : Ranker::rank(base, query, options))
        out << candidates.at(record.candidate - base.constData());
    return out;
}

RootSearch::Candidate menuCandidateWith(const QStringList &crumbs, const OmarchyMenu::Item &item,
                                        const OmarchyMenu::Guards &guards) {
    RootSearch::Candidate c;
    c.id = "omarchy:" + item.id;
    c.type = "command";
    c.kind = item.kind == "action" ? "omarchy-action" : item.kind == "link" ? "omarchy-link" : "omarchy-menu";
    c.title = item.label;
    c.subtitle = crumbs.isEmpty() ? QStringLiteral("Omarchy") : crumbs.join(QStringLiteral(" › "));
    for (const QString &alias : item.aliases)
        if (const QString w = words(alias); !w.isEmpty())
            c.keywords << w;
    if (!item.title.isEmpty() && item.title != item.label)
        c.keywords << item.title;
    if (!item.description.isEmpty())
        c.keywords << item.description;
    for (const QString &term : item.searchTerms)
        if (!c.keywords.contains(term))
            c.keywords << term;
    c.typeLabel = item.kind == "action" ? Text::tr("Command") : Text::tr("Menu");
    c.menuId = item.id;
    c.action = item.action;
    c.target = item.target;
    c.provider = item.provider;
    c.glyph = item.icon;
    c.glyphFont = item.iconFont;
    c.checked = item.isCurrent || guards.checked.value(item.id, false);
    c.disabled = guards.disabled.value(item.id, false);
    c.when = crumbs.isEmpty() ? RootSearch::When::Always : RootSearch::When::Searching;
    return c;
}

RootSearch::Action action(const QString &id, const QString &title, const QString &shortcut, const QString &section,
                          const QString &icon) {
    return {id, title, shortcut, section, icon};
}

} // namespace

RootSearch::Candidate RootSearch::appCandidate(const Apps::Entry &entry) {
    Candidate c;
    c.id = "app:" + entry.id;
    c.type = "application";
    c.kind = "app";
    c.title = entry.name.isEmpty() ? entry.id : entry.name;
    if (!entry.genericName.isEmpty())
        c.keywords << entry.genericName;
    for (const QString &keyword : entry.keywords)
        if (!keyword.isEmpty() && !c.keywords.contains(keyword))
            c.keywords << keyword;
    c.bundleId = entry.id;
    c.typeLabel = Text::tr("Application");
    c.appId = entry.id;
    c.windowKeys = Apps::windowKeys(entry);
    c.icon = entry.icon;
    c.detail = entry.genericName;
    c.when = When::Always;
    return c;
}

QList<RootSearch::Candidate> RootSearch::appActionCandidates(const Apps::Entry &entry) {
    QList<Candidate> out;
    const QString app = entry.name.isEmpty() ? entry.id : entry.name;
    for (const Apps::Action &desktopAction : entry.actions) {
        Candidate c;
        c.id = "app:" + entry.id + "#" + desktopAction.id;
        c.type = "application";
        c.kind = "app-action";
        c.title = desktopAction.name;
        c.subtitle = app;
        c.keywords << app;
        if (!entry.genericName.isEmpty())
            c.keywords << entry.genericName;
        c.typeLabel = Text::tr("Action");
        c.appId = entry.id;
        c.appAction = desktopAction.id;
        c.icon = desktopAction.icon.isEmpty() ? entry.icon : desktopAction.icon;
        c.when = When::Searching;
        out << c;
    }
    return out;
}

RootSearch::Candidate RootSearch::menuCandidate(const OmarchyMenu::Tree &tree, const OmarchyMenu::Item &item,
                                                const OmarchyMenu::Guards &guards) {
    return menuCandidateWith(OmarchyMenu::breadcrumb(tree, item.id), item, guards);
}

QList<RootSearch::Candidate> RootSearch::menuCandidates(const OmarchyMenu::Tree &tree, const OmarchyMenu::Guards &guards,
                                                        const QHash<QString, QList<OmarchyMenu::Item>> &providerRows) {
    QList<Candidate> out;
    for (const QString &id : tree.order) {
        if (!OmarchyMenu::isVisible(tree, guards, id))
            continue;
        out << menuCandidate(tree, tree.items[id], guards);
    }
    // Provider rows in the order their menus come in the tree.
    for (const QString &menuId : tree.order) {
        const auto rows = providerRows.constFind(menuId);
        if (rows == providerRows.constEnd() || !OmarchyMenu::isVisible(tree, guards, menuId))
            continue;
        const QStringList crumbs = OmarchyMenu::breadcrumb(tree, menuId) << tree.items[menuId].label;
        for (const OmarchyMenu::Item &row : *rows)
            out << menuCandidateWith(crumbs, row, guards);
    }
    return out;
}

QList<RootSearch::Candidate> RootSearch::builtins() {
    QList<Candidate> out;
    auto webSearch = [&](const QString &name, const QString &title, const QString &english, const QString &glyph,
                         const QString &url, const QStringList &keywords) {
        Candidate c;
        c.id = "builtin:" + name + "-search";
        c.type = "command";
        c.kind = "builtin";
        c.title = title;
        c.subtitle = Text::tr("Quicklink");
        c.keywords = keywords;
        keepEnglish(c, english);
        c.typeLabel = Text::tr("Command");
        c.glyph = glyph;
        c.url = url;
        c.arguments << Argument{"query", Text::tr("Query"), true};
        out << c;
    };
    webSearch("google", Text::tr("Search Google"), "Search Google", QStringLiteral(u"\uf1a0"),
              "https://www.google.com/search?q={query}", {});
    webSearch("duckduckgo", Text::tr("Search DuckDuckGo"), "Search DuckDuckGo", QStringLiteral(u"\uf002"),
              "https://duckduckgo.com/?q={query}", {"ddg"});

    Candidate menu;
    menu.id = "builtin:omarchy-menu";
    menu.type = "command";
    menu.kind = "builtin";
    menu.title = Text::tr("Omarchy Menu");
    menu.subtitle = Text::tr("Open the original Omarchy menu");
    menu.keywords = {"menu", "omarchy"};
    keepEnglish(menu, "Omarchy Menu");
    menu.typeLabel = Text::tr("Command");
    menu.glyph = QStringLiteral(u"\ue900");
    menu.glyphFont = "omarchy";
    menu.summon = "omarchy.menu";
    menu.payload = "{\"menu\":\"root\"}";
    out << menu;

    Candidate history;
    history.id = "builtin:calculator-history";
    history.type = "command";
    history.kind = "builtin";
    history.title = Text::tr("Calculator History");
    history.subtitle = Text::tr("Calculator");
    history.keywords = {"calculator", "calc", "math", "history", "conversions"};
    keepEnglish(history, "Calculator History");
    history.typeLabel = Text::tr("Command");
    history.glyph = QStringLiteral(u"\uf1da");
    history.view = "calculator-history";
    out << history;

    Candidate windows;
    windows.id = "builtin:switch-windows";
    windows.type = "command";
    windows.kind = "builtin";
    windows.title = Text::tr("Switch Windows");
    windows.subtitle = Text::tr("Window Management");
    windows.keywords = {"windows", "window", "switch", "focus", "close", "workspace", "alt tab"};
    keepEnglish(windows, "Switch Windows");
    windows.typeLabel = Text::tr("Command");
    windows.glyph = QStringLiteral(u"\uf2d2");
    windows.view = "windows";
    out << windows;

    Candidate themes;
    themes.id = "builtin:switch-theme";
    themes.type = "command";
    themes.kind = "builtin";
    themes.title = Text::tr("Switch Theme");
    themes.subtitle = Text::tr("Omarchy");
    themes.keywords = {"theme", "themes", "appearance", "colors", "colours", "dark", "light", "omarchy"};
    keepEnglish(themes, "Switch Theme");
    themes.typeLabel = Text::tr("Command");
    themes.glyph = QStringLiteral(u"\uf1fc");
    themes.view = "themes";
    // It is Omarchy's theme picker with previews, in the launcher.
    themes.supersedes = {"omarchy:appearance.theme"};
    out << themes;

    auto command = [&](const QString &name, const QString &title, const QString &english, const QString &subtitle,
                       const QString &glyph, const QStringList &keywords) -> Candidate & {
        Candidate c;
        c.id = "builtin:" + name;
        c.type = "command";
        c.kind = "builtin";
        c.title = title;
        c.subtitle = subtitle;
        c.keywords = keywords;
        keepEnglish(c, english);
        c.typeLabel = Text::tr("Command");
        c.glyph = glyph;
        out << c;
        return out.last();
    };
    command("clipboard-history", Text::tr("Clipboard History"), "Clipboard History", Text::tr("Clipboard"),
            QStringLiteral(u"\uf0ea"), {"clipboard", "history", "paste", "copy", "pasteboard"})
        .view = "clipboard";
    command("paste-plain-text", Text::tr("Paste as Plain Text"), "Paste as Plain Text", Text::tr("Clipboard"),
            QStringLiteral(u"\uf15c"), {"paste", "plain", "text", "formatting", "strip"});
    command("paste-next", Text::tr("Paste Next"), "Paste Next", Text::tr("Clipboard"), QStringLiteral(u"\uf0ea"),
            {"paste", "next", "sequentially", "sequence", "stack"})
        .when = When::Searching;
    command("emoji-picker", Text::tr("Search Emoji & Symbols"), "Search Emoji & Symbols", Text::tr("Emoji & Symbols"),
            QStringLiteral(u"\uf118"), {"emoji", "emoticon", "smiley", "symbols", "picker"})
        .view = "emoji";
    Candidate &color = command("pick-color", Text::tr("Pick Color"), "Pick Color", Text::tr("Color"),
                               QStringLiteral(u"\uf1fb"), {"color", "colour", "picker", "eyedropper", "hyprpicker", "hex"});
    // It is Omarchy's colour picker, with the colour handed back as a row.
    color.supersedes = {"omarchy:trigger.capture.color"};

    // A new quicklink's name, link and how it opens, in pills.
    QList<Argument> linking;
    linking << Argument{"name", Text::tr("Name"), true};
    linking << Argument{"link", Text::tr("Link"), true};
    Argument opening{"openWith", Text::tr("Open With"), false, "dropdown"};
    opening.options = {{Text::tr("Browser"), "browser"}, {Text::tr("Private Window"), "private"}, {Text::tr("Web App"), "webapp"}};
    opening.defaultValue = QStringLiteral("browser");
    linking << opening;
    command("create-quicklink", Text::tr("Create Quicklink"), "Create Quicklink", Text::tr("Quicklinks"), QStringLiteral(u"\uf0c1"),
            {"quicklink", "link", "bookmark", "new", "add", "create", "url"})
        .arguments = linking;
    command("search-bookmarks", Text::tr("Search Bookmarks"), "Search Bookmarks", Text::tr("Bookmarks"),
            QStringLiteral(u"\uf02e"), {"bookmarks", "bookmark", "browser", "favorites", "links", "web"})
        .view = "bookmarks";

    command("search-files", Text::tr("Search Files"), "Search Files", Text::tr("Files"), QStringLiteral(u"\uf002"),
            {"files", "file", "find", "folders", "documents", "recent", "open", "locate"})
        .view = "files";
    command("search-snippets", Text::tr("Search Snippets"), "Search Snippets", Text::tr("Snippets"), QStringLiteral(u"\uf036"),
            {"snippets", "snippet", "text", "templates", "paste"})
        .view = "snippets";
    // A new snippet's name and keyword, asked in pills; its text is written
    // in the editor, or is what is selected.
    QList<Argument> naming;
    naming << Argument{"name", Text::tr("Name"), true};
    naming << Argument{"keyword", Text::tr("Keyword"), false};
    // Its name, keyword and text are asked in a form of its own.
    command("create-snippet", Text::tr("Create Snippet"), "Create Snippet", Text::tr("Snippets"), QStringLiteral(u"\uf067"),
            {"snippet", "new", "add", "create", "text"});
    command("save-selection-as-snippet", Text::tr("Save Selection as Snippet"), "Save Selection as Snippet",
            Text::tr("Snippets"), QStringLiteral(u"\uf0c7"), {"snippet", "selection", "save", "new", "text"})
        .arguments = naming;
    // What can be done with the text selected in the window behind (also
    // `omago selection`), or with the clipboard's text.
    command("selection-actions", Text::tr("Text Actions on Selection"), "Text Actions on Selection", Text::tr("Text"),
            QStringLiteral(u"\uf246"),
            {"selection", "selected", "text", "transform", "case", "uppercase", "lowercase", "encode", "decode", "actions"});
    command("clipboard-text-actions", Text::tr("Text Actions on Clipboard"), "Text Actions on Clipboard", Text::tr("Text"),
            QStringLiteral(u"\uf0ea"), {"clipboard", "text", "transform", "case", "encode", "decode", "actions"});
    // Audio, through Omarchy's commands; "vol 40" sets the volume.
    command("audio-output", Text::tr("Switch Audio Output"), "Switch Audio Output", Text::tr("Audio"),
            QStringLiteral(u"\uf028"), {"audio", "output", "speakers", "headphones", "sound", "sink", "device"})
        .view = "audio-outputs";
    command("audio-input", Text::tr("Switch Audio Input"), "Switch Audio Input", Text::tr("Audio"), QStringLiteral(u"\uf130"),
            {"audio", "input", "microphone", "mic", "source", "device"})
        .view = "audio-inputs";
    command("toggle-mute", Text::tr("Mute or Unmute Audio"), "Mute or Unmute Audio", Text::tr("Audio"),
            QStringLiteral(u"\uf026"), {"mute", "unmute", "sound", "volume", "audio", "silence"});
    command("toggle-microphone", Text::tr("Mute or Unmute Microphone"), "Mute or Unmute Microphone", Text::tr("Audio"),
            QStringLiteral(u"\uf131"), {"mute", "unmute", "microphone", "mic", "input"});
    // Bluetooth, Wi-Fi and keyboard layouts, through Omarchy and Hyprland.
    command("bluetooth", Text::tr("Bluetooth Devices"), "Bluetooth Devices", Text::tr("Bluetooth"), QStringLiteral(u"\uf293"),
            {"bluetooth", "bt", "headphones", "headset", "speaker", "connect", "pair", "devices"})
        .view = "bluetooth";
    command("toggle-bluetooth", Text::tr("Turn Bluetooth On or Off"), "Turn Bluetooth On or Off", Text::tr("Bluetooth"),
            QStringLiteral(u"\uf294"), {"bluetooth", "bt", "on", "off", "toggle", "power"});
    command("wifi", Text::tr("Wi-Fi Networks"), "Wi-Fi Networks", Text::tr("Network"), QStringLiteral(u"\uf1eb"),
            {"wifi", "wi-fi", "wlan", "wireless", "network", "internet", "connect", "ssid"})
        .view = "wifi";
    command("toggle-wifi", Text::tr("Turn Wi-Fi On or Off"), "Turn Wi-Fi On or Off", Text::tr("Network"),
            QStringLiteral(u"\uf1eb"), {"wifi", "wi-fi", "wlan", "wireless", "radio", "on", "off", "toggle", "airplane"});
    command("keyboard-layout", Text::tr("Switch Keyboard Layout"), "Switch Keyboard Layout", Text::tr("Keyboard"),
            QStringLiteral(u"\uf11c"), {"keyboard", "layout", "language", "keymap", "xkb", "input"})
        .view = "keyboard-layouts";
    command("next-keyboard-layout", Text::tr("Next Keyboard Layout"), "Next Keyboard Layout", Text::tr("Keyboard"),
            QStringLiteral(u"\uf11c"), {"keyboard", "layout", "next", "keymap", "xkb", "switch"});
    // The media player in front, over MPRIS; its rows say what plays.
    command("media-play-pause", Text::tr("Play or Pause Media"), "Play or Pause Media", Text::tr("Media"),
            QStringLiteral(u"\uf04b"), {"play", "pause", "resume", "music", "media", "song", "player"});
    command("media-next", Text::tr("Next Track"), "Next Track", Text::tr("Media"), QStringLiteral(u"\uf051"),
            {"next", "skip", "track", "song", "music", "media"});
    command("media-previous", Text::tr("Previous Track"), "Previous Track", Text::tr("Media"), QStringLiteral(u"\uf048"),
            {"previous", "back", "track", "song", "music", "media"});
    // Puts "translate " in the search field, to type the text after.
    command("translate", Text::tr("Translate"), "Translate", Text::tr("Text"), QStringLiteral(u"\uf1ab"),
            {"translate", "translation", "language", "google"});
    // Reminders as Omarchy keeps them, so the bar counts them, and the
    // user's own processes.
    command("set-reminder", Text::tr("Set a Reminder"), "Set a Reminder", Text::tr("Reminders"), QStringLiteral(u"\uf0f3"),
            {"reminder", "remind", "timer", "alarm", "countdown", "notify", "later"});
    command("reminders", Text::tr("Upcoming Reminders"), "Upcoming Reminders", Text::tr("Reminders"),
            QStringLiteral(u"\uf0f3"), {"reminders", "timers", "upcoming", "pending", "show"})
        .view = "reminders";
    command("clear-reminders", Text::tr("Cancel All Reminders"), "Cancel All Reminders", Text::tr("Reminders"),
            QStringLiteral(u"\uf0f3"), {"reminders", "timers", "clear", "cancel", "stop"});
    command("install-package", Text::tr("Install a Package"), "Install a Package", Text::tr("System"), QStringLiteral(u"\uf487"),
            {"install", "package", "pacman", "software", "aur", "remove", "uninstall"})
        .view = "packages";
    command("ssh-hosts", Text::tr("SSH Hosts"), "SSH Hosts", Text::tr("Network"), QStringLiteral(u"\uf489"),
            {"ssh", "server", "remote", "connect", "host", "shell"})
        .view = "ssh-hosts";
    command("kill-process", Text::tr("Quit a Process"), "Quit a Process", Text::tr("System"), QStringLiteral(u"\uf0e7"),
            {"kill", "process", "task", "manager", "quit", "force", "end", "pid", "htop", "top"})
        .view = "processes";
    command("ask-ai", Text::tr("Ask AI"), "Ask AI", Text::tr("AI"), QStringLiteral(u"\U000F0674"),
            {"ai", "ask", "chat", "claude", "gpt", "llm", "question", "quick ai", "assistant"})
        .view = "ai";
    command("ai-key-anthropic", Text::tr("Set Anthropic API Key"), "Set Anthropic API Key", Text::tr("AI"),
            QStringLiteral(u"\uf084"), {"ai", "anthropic", "claude", "key", "api", "token", "setup"});
    command("ai-key-openai", Text::tr("Set OpenAI API Key"), "Set OpenAI API Key", Text::tr("AI"), QStringLiteral(u"\uf084"),
            {"ai", "openai", "gpt", "openrouter", "key", "api", "token", "setup"});
    command("ai-forget-keys", Text::tr("Forget AI API Keys"), "Forget AI API Keys", Text::tr("AI"), QStringLiteral(u"\uf084"),
            {"ai", "key", "keys", "api", "forget", "remove", "delete", "keyring"});
    // The password manager's vault, read by its own command-line tool.
    command("search-passwords", Text::tr("Search Passwords"), "Search Passwords", Text::tr("Passwords"), QStringLiteral(u"\uf023"),
            {"password", "passwords", "vault", "bitwarden", "1password", "pass", "login", "otp", "totp", "2fa", "username"})
        .view = "passwords";
    // The daily note: "note …" in the search adds to it.
    command("daily-note-add", Text::tr("Add to Daily Note"), "Add to Daily Note", Text::tr("Notes"), QStringLiteral(u"\uf249"),
            {"note", "notes", "daily", "journal", "capture", "jot", "write", "log", "today"});
    command("daily-note-open", Text::tr("Open Daily Note"), "Open Daily Note", Text::tr("Notes"), QStringLiteral(u"\uf02d"),
            {"note", "notes", "daily", "journal", "today", "diary", "editor"});
    // config.toml, with every setting as a commented example the first time.
    command("open-config", Text::tr("Open Configuration File"), "Open Configuration File", Text::tr("Omago"),
            QStringLiteral(u"\uf013"), {"settings", "preferences", "config", "configure", "options", "toml", "omago"});
    return out;
}

const QString RootSearch::WindowCommandPrefix = QStringLiteral("builtin:window-management.");
const QString RootSearch::WindowPrefix = QStringLiteral("window:");
const QString RootSearch::ThemePrefix = QStringLiteral("theme:");
const QString RootSearch::ClipboardPrefix = QStringLiteral("clipboard:");

QList<RootSearch::Candidate> RootSearch::windowCommandCandidates() {
    QList<Candidate> out;
    for (const WindowManagement::Command &command : WindowManagement::commands()) {
        Candidate c;
        c.id = WindowCommandPrefix + command.name;
        c.type = "command";
        c.kind = "builtin";
        c.title = WindowManagement::title(command.name);
        c.subtitle = Text::tr("Window Management");
        c.keywords = QStringList{"window"} + command.keywords;
        keepEnglish(c, command.title);
        c.typeLabel = Text::tr("Command");
        c.glyph = QStringLiteral(u"\uf2d0");
        c.windowCommand = command.name;
        // 67 of them would bury the empty root.
        c.when = When::Searching;
        out << c;
    }
    return out;
}

namespace {

// The app a window belongs to, by the keys its class stands for.
QHash<QString, const Apps::Entry *> appsByWindowKey(const QList<Apps::Entry> &apps) {
    QHash<QString, const Apps::Entry *> out;
    for (const Apps::Entry &entry : apps)
        for (const QString &key : Apps::windowKeys(entry))
            if (!out.contains(key))
                out.insert(key, &entry);
    return out;
}

} // namespace

QString RootSearch::appName(const QList<Apps::Entry> &apps, const QString &windowClass) {
    if (windowClass.isEmpty())
        return {};
    const QHash<QString, const Apps::Entry *> byKey = appsByWindowKey(apps);
    for (const QString &key : Apps::windowClassKeys(windowClass))
        if (const Apps::Entry *app = byKey.value(key))
            return app->name;
    return windowClass;
}

namespace {

RootSearch::Candidate windowRow(const QJsonObject &client, const QHash<QString, const Apps::Entry *> &apps, bool blocks) {
    RootSearch::Candidate c;
    const QString windowClass = client.value("class").toString();
    const Apps::Entry *app = nullptr;
    for (const QString &key : Apps::windowClassKeys(windowClass))
        if ((app = apps.value(key)))
            break;
    c.address = client.value("address").toString();
    c.id = RootSearch::WindowPrefix + c.address;
    c.type = "command";
    c.kind = "window";
    const QString title = client.value("title").toString().trimmed();
    const QString appName = app ? app->name : windowClass;
    c.title = title.isEmpty() ? appName : title;
    c.subtitle = appName == c.title ? QString() : appName;
    c.icon = app && !app->icon.isEmpty() ? app->icon : windowClass.toLower();
    c.glyph = QStringLiteral(u"\uf2d0");
    c.appId = app ? app->id : QString();
    c.keywords = {windowClass};
    c.workspace = client.value("workspace").toObject().value("name").toString();
    const int id = client.value("workspace").toObject().value("id").toInt();
    if (c.workspace.startsWith("special:minimized"))
        c.typeLabel = Text::tr("Minimized");
    else if (c.workspace.startsWith("special:"))
        c.typeLabel = c.workspace.mid(QStringLiteral("special:").size());
    else if (blocks && id > 0 && c.workspace == QString::number(id))
        // As Omarchy's bar numbers it: each monitor's block of ten from 1.
        c.typeLabel = Text::tr("Workspace %1").arg((id - 1) % 10 + 1);
    else if (!c.workspace.isEmpty())
        c.typeLabel = Text::tr("Workspace %1").arg(c.workspace);
    return c;
}

} // namespace

QList<RootSearch::Section> RootSearch::windowSections(const QJsonArray &clients, const QList<Apps::Entry> &apps,
                                                      const QString &query, bool blocks) {
    const QHash<QString, const Apps::Entry *> byKey = appsByWindowKey(apps);
    const QStringList words = Ranker::transliterate(query.trimmed().toLower()).split(' ', Qt::SkipEmptyParts);
    QList<Candidate> rows;
    for (const QJsonValue &value : clients) {
        const Candidate c = windowRow(value.toObject(), byKey, blocks);
        const QString haystack = Ranker::transliterate(QStringList{c.title, c.subtitle, c.keywords.join(' ')}.join(' ').toLower());
        bool matches = true;
        for (const QString &word : words)
            matches = matches && haystack.contains(word);
        if (matches)
            rows << c;
    }
    if (rows.isEmpty())
        return {};
    return {Section{"windows", QString(), rows}};
}

std::optional<RootSearch::Candidate> RootSearch::windowCandidate(const QJsonArray &clients, const QList<Apps::Entry> &apps,
                                                                 const QString &address, bool blocks) {
    for (const QJsonValue &value : clients)
        if (value.toObject().value("address").toString() == address)
            return windowRow(value.toObject(), appsByWindowKey(apps), blocks);
    return std::nullopt;
}

RootSearch::Candidate RootSearch::themeCandidate(const Themes::Theme &theme, const QString &current) {
    Candidate c;
    c.id = ThemePrefix + theme.slug;
    c.type = "command";
    c.kind = "theme";
    c.title = theme.name;
    c.keywords = {theme.slug};
    c.checked = theme.slug == current;
    c.typeLabel = c.checked ? Text::tr("Current") : QString();
    c.glyph = QStringLiteral(u"\uf1fc");
    c.image = theme.image;
    return c;
}

QList<RootSearch::Section> RootSearch::themeSections(const QList<Themes::Theme> &themes, const QString &current,
                                                     const QString &query) {
    const QString needle = query.trimmed().toLower();
    QList<Candidate> rows;
    for (const Themes::Theme &theme : themes)
        if (needle.isEmpty() || theme.name.toLower().contains(needle) || theme.slug.contains(needle))
            rows << themeCandidate(theme, current);
    if (rows.isEmpty())
        return {};
    return {Section{"themes", QString(), rows}};
}

QList<RootSearch::Section> RootSearch::kindSections(const QList<Candidate> &candidates, const QString &kind,
                                                    const QString &sectionId, const QString &query,
                                                    const Context &context) {
    QList<Candidate> rows;
    for (const Candidate &c : candidates)
        if (c.kind == kind && isEnabled(c, context))
            rows << decorate(c, context);
    if (query.trimmed().isEmpty()) {
        std::sort(rows.begin(), rows.end(), [](const Candidate &a, const Candidate &b) {
            const int order = QString::localeAwareCompare(a.title, b.title);
            return order != 0 ? order < 0 : a.id < b.id;
        });
    } else {
        Ranker::Options options;
        options.sensitivity = context.sensitivity;
        options.nowMs = context.nowMs;
        rows = ranked(rows, query, options);
    }
    if (rows.isEmpty())
        return {};
    return {Section{sectionId, QString(), rows}};
}

QList<RootSearch::Candidate> RootSearch::fallbacks(const QString &query) {
    QList<Candidate> out;
    auto fallback = [&](const QString &name, const QString &title, const QString &glyph, const QString &url) {
        Candidate c;
        c.id = "fallback:" + name;
        c.type = "command";
        c.kind = "fallback";
        c.title = title;
        c.subtitle = query;
        c.typeLabel = Text::tr("Fallback");
        c.glyph = glyph;
        c.url = url;
        c.when = When::Searching;
        out << c;
    };
    fallback("google", Text::tr("Search Google"), QStringLiteral(u"\uf1a0"), "https://www.google.com/search?q={query}");
    fallback("duckduckgo", Text::tr("Search DuckDuckGo"), QStringLiteral(u"\uf002"), "https://duckduckgo.com/?q={query}");
    return out;
}

const QString RootSearch::CalculatorId = QStringLiteral("calculator:result");
const QString RootSearch::HistoryPrefix = QStringLiteral("calculator-history:");

RootSearch::Candidate RootSearch::calculatorCandidate(const Calculator::Result &result) {
    Candidate c;
    c.id = CalculatorId;
    c.type = "command";
    c.kind = "calculator";
    c.title = result.result;
    c.subtitle = result.input;
    c.typeLabel = Text::tr("Calculator");
    c.glyph = QStringLiteral(u"\uf1ec");
    c.calcKind = result.kind;
    c.questionCaption = result.inputCaption;
    c.answerCaption = result.resultCaption;
    c.copy = result.copy;
    c.swatch = result.color;
    c.when = When::Searching;
    return c;
}

RootSearch::Candidate RootSearch::historyCandidate(const Calculator::HistoryEntry &entry, qint64 nowMs) {
    Candidate c;
    c.id = HistoryPrefix + entry.id;
    c.type = "command";
    c.kind = "calculator-history";
    c.title = entry.result;
    c.subtitle = entry.query;
    c.typeLabel = relativeTime(entry.createdAt, nowMs);
    c.glyph = QStringLiteral(u"\uf1ec");
    c.calcKind = entry.kind;
    c.copy = entry.copy;
    c.historyId = entry.id;
    return c;
}

QList<RootSearch::Section> RootSearch::historySections(const QList<Calculator::HistoryEntry> &history,
                                                       const QString &query, qint64 nowMs) {
    const qint64 midnight = QDateTime::fromMSecsSinceEpoch(nowMs).date().startOfDay().toMSecsSinceEpoch();
    QList<Candidate> today, earlier;
    for (const Calculator::HistoryEntry &entry : Calculator::filterHistory(history, query))
        (entry.createdAt >= midnight ? today : earlier) << historyCandidate(entry, nowMs);
    QList<Section> out;
    if (!today.isEmpty())
        out << Section{"history-today", Text::tr("Today"), today};
    if (!earlier.isEmpty())
        out << Section{"history-older", Text::tr("Earlier"), earlier};
    return out;
}

RootSearch::Candidate RootSearch::decorate(const Candidate &candidate, const Context &context) {
    Candidate out = candidate;
    const Settings settings = context.commands.value(candidate.id);
    // An alias the user set; a snippet's keyword otherwise.
    out.alias = settings.alias.isEmpty() ? candidate.alias : settings.alias.toLower();
    out.favoriteOrder = settings.favoriteOrder;
    const auto visits = context.frecency.constFind(candidate.id);
    if (visits != context.frecency.constEnd()) {
        out.frecency = Frecency::score(visits->anchor, double(context.nowMs) / 1000);
        out.openedAt = visits->openedAt;
        out.searchTerms = visits->searchTerms;
    } else {
        out.frecency = 1;
        out.openedAt = std::nullopt;
        out.searchTerms.clear();
    }
    return out;
}

bool RootSearch::isEnabled(const Candidate &candidate, const Context &context) {
    const auto settings = context.commands.constFind(candidate.id);
    return settings == context.commands.constEnd() || settings->enabled;
}

QList<RootSearch::Section> RootSearch::rootSections(const QList<Candidate> &candidates, const QString &query,
                                                    const Context &context) {
    const QString q = query.trimmed();
    const bool filtered = !context.filter.isEmpty() && context.filter != "all";
    QList<Candidate> decorated;
    for (const Candidate &candidate : candidates)
        if (isEnabled(candidate, context) && passesFilter(candidate, context.filter))
            decorated << decorate(candidate, context);
    const Ranker::Options options = rankOptions(context);

    QList<Section> sections;
    if (!q.isEmpty()) {
        QList<Candidate> searchable;
        for (const Candidate &c : decorated)
            if (c.when != When::Empty)
                searchable << c;
        const QList<Candidate> results = ranked(searchable, q, options);
        if (context.link && !filtered)
            sections << Section{"link", Text::tr("Link"), {*context.link}};
        if (context.calculation && !filtered)
            sections << Section{"calculator", Text::tr("Calculator"), {calculatorCandidate(*context.calculation)}};
        if (!results.isEmpty())
            sections << Section{"results", Text::tr("Results"), results};
        const QList<Candidate> offered = context.fallbacks ? *context.fallbacks : fallbacks(q);
        if (!filtered && !offered.isEmpty())
            sections << Section{"fallback-commands", Text::tr("Use “%1” with…").arg(q), offered};
        return sections;
    }

    QList<Candidate> shown;
    for (const Candidate &c : decorated)
        if (c.when != When::Searching || c.favoriteOrder)
            shown << c;
    QSet<QString> taken;
    QList<Candidate> favorites;
    for (const Candidate &c : shown)
        if (c.favoriteOrder)
            favorites << c;
    std::stable_sort(favorites.begin(), favorites.end(),
                     [](const Candidate &a, const Candidate &b) { return *a.favoriteOrder < *b.favoriteOrder; });
    for (const Candidate &c : favorites)
        taken << c.id;

    QList<Candidate> visited;
    for (const Candidate &c : decorated)
        if (!taken.contains(c.id) && c.frecency > 1)
            visited << c;
    const QList<Candidate> suggestions = ranked(visited, QString(), options).mid(0, SuggestionsLimit);
    for (const Candidate &c : suggestions)
        taken << c.id;

    QList<Candidate> commands, apps;
    for (const Candidate &c : shown) {
        if (taken.contains(c.id))
            continue;
        (c.type == "application" ? apps : commands) << c;
    }
    if (!favorites.isEmpty())
        sections << Section{"favorites", Text::tr("Favorites"), favorites};
    if (!suggestions.isEmpty())
        sections << Section{"suggestions", Text::tr("Suggestions"), suggestions};
    if (const QList<Candidate> rows = ranked(commands, QString(), options); !rows.isEmpty())
        sections << Section{"commands", Text::tr("Commands"), rows};
    if (const QList<Candidate> rows = ranked(apps, QString(), options); !rows.isEmpty())
        sections << Section{"apps", Text::tr("Applications"), rows};
    return sections;
}

QList<RootSearch::Section> RootSearch::submenuSections(const QList<Candidate> &candidates, const QString &menuId,
                                                       const QString &query, const Context &context) {
    const QString prefix = "omarchy:" + menuId + ".";
    const QString q = query.trimmed();
    QList<Candidate> inside;
    for (const Candidate &c : candidates) {
        if (!c.id.startsWith(prefix) || !isEnabled(c, context))
            continue;
        if (q.isEmpty() && c.id.mid(prefix.size()).contains('.'))
            continue;
        inside << decorate(c, context);
    }
    if (q.isEmpty()) {
        if (inside.isEmpty())
            return {};
        // Inside the menu its own path says nothing.
        for (Candidate &c : inside)
            c.subtitle.clear();
        return {Section{"menu", QString(), inside}};
    }
    Context own = context;
    own.fleaHits = nullptr;
    const QList<Candidate> results = ranked(inside, q, rankOptions(own));
    if (results.isEmpty())
        return {};
    return {Section{"results", Text::tr("Results"), results}};
}

QList<RootSearch::Action> RootSearch::actionsFor(const Candidate &candidate) {
    QList<Action> list;
    const QString &kind = candidate.kind;
    if (kind == "calculator" || kind == "calculator-history") {
        // ↵ copies and Ctrl ↵ pastes, as Raycast's calculator; the delete
        // keys are Raycast's for a history.
        list << action("copy-answer", Text::tr("Copy Answer"), "↵", "primary", QStringLiteral(u"\uf0c5"));
        list << action("paste-answer", Text::tr("Paste Answer"), "Ctrl ↵", "primary", QStringLiteral(u"\uf0ea"));
        list << action("copy-question-answer", Text::tr("Copy Question and Answer"), "Ctrl Shift C", "copy",
                       QStringLiteral(u"\uf0c5"));
        // A date or a time reads as words that don't calculate again.
        if (candidate.calcKind != "date" && candidate.calcKind != "time")
            list << action("keep-calculating", Text::tr("Keep Calculating"), "Tab", "copy", QStringLiteral(u"\uf1ec"));
        if (kind == "calculator") {
            list << action("open-history", Text::tr("Open Calculator History"), "", "configure", QStringLiteral(u"\uf1da"));
        } else {
            list << action("delete-entry", Text::tr("Delete Entry"), "Ctrl D", "delete", QStringLiteral(u"\uf1f8"));
            list << action("delete-all-entries", Text::tr("Delete All Entries"), "Ctrl Shift D", "delete",
                           QStringLiteral(u"\uf1f8"));
        }
        return list;
    }
    if (kind == "window") {
        list << action("open", Text::tr("Switch to Window"), "↵", "primary", QStringLiteral(u"\uf2d2"));
        list << action("close-window", Text::tr("Close Window"), "Ctrl W", "primary", QStringLiteral(u"\uf00d"));
        // Every command of Window Management on this window: Omago's own
        // (monitors, Minimize, Fullscreen, Always on Top), the workspaces,
        // then omacast's layouts.
        const QList<WindowManagement::Command> &commands = WindowManagement::commands();
        for (int i = WindowManagement::LayoutCount; i < commands.size(); ++i)
            if (!WindowManagement::workspaceSlot(commands[i].name))
                list << action("window:" + commands[i].name, WindowManagement::title(commands[i].name), "", "window",
                               QStringLiteral(u"\uf2d0"));
        for (int slot = 1; slot <= 10; ++slot)
            list << action("window:" + WindowManagement::workspace(slot), WindowManagement::title(WindowManagement::workspace(slot)),
                           "", "workspaces", QStringLiteral(u"\uf24d"));
        for (int i = 0; i < WindowManagement::LayoutCount; ++i)
            list << action("window:" + commands[i].name, WindowManagement::title(commands[i].name), "", "layouts",
                           QStringLiteral(u"\uf2d0"));
        return list;
    }
    if (kind == "theme") {
        list << action("open", candidate.checked ? Text::tr("Reapply Theme") : Text::tr("Apply Theme"), "↵", "primary",
                       QStringLiteral(u"\uf1fc"));
        return list;
    }
    if (kind == "open-with") {
        list << action("open", Text::tr("Open with %1").arg(candidate.title), "↵", "primary", QStringLiteral(u"\uf08e"));
        return list;
    }
    const bool file = kind == "file" || kind == "folder" || kind == "project";
    if (file) {
        // Raycast's File Search: open, then show where it is; a project
        // opens in the editor.
        if (kind == "project") {
            list << action("open", Text::tr("Open in Editor"), "↵", "primary", QStringLiteral(u"\uf044"));
            list << action("open-terminal", Text::tr("Open Terminal Here"), "Ctrl ↵", "primary", QStringLiteral(u"\uf120"));
            list << action("open-folder", Text::tr("Open in File Manager"), "", "primary", QStringLiteral(u"\uf07c"));
        } else if (kind == "folder") {
            list << action("open", Text::tr("Open in File Manager"), "↵", "primary", QStringLiteral(u"\uf07c"));
            list << action("show-in-file-manager", Text::tr("Show in File Manager"), "Ctrl ↵", "primary", QStringLiteral(u"\uf07c"));
            list << action("open-terminal", Text::tr("Open Terminal Here"), "", "primary", QStringLiteral(u"\uf120"));
        } else {
            list << action("open", Text::tr("Open"), "↵", "primary", QStringLiteral(u"\uf08e"));
            list << action("show-in-file-manager", Text::tr("Show in File Manager"), "Ctrl ↵", "primary", QStringLiteral(u"\uf07c"));
            list << action("open-with", Text::tr("Open With…"), "Ctrl O", "primary", QStringLiteral(u"\uf08e"));
        }
        if (kind != "file")
            list << action("browse", Text::tr("Browse Folder"), "Tab", "primary", QStringLiteral(u"\uf061"));
        if (kind != "project")
            list << action("open-in-editor", Text::tr("Open in Editor"), "Ctrl E", "primary", QStringLiteral(u"\uf044"));
        if (kind == "file")
            list << action("open-terminal", Text::tr("Open Terminal Here"), "", "primary", QStringLiteral(u"\uf120"));
        list << action("copy-path", Text::tr("Copy Path"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5"));
        list << action("copy-name", Text::tr("Copy Name"), "", "copy", QStringLiteral(u"\uf0c5"));
        if (kind != "project") {
            list << action("copy-file", Text::tr("Copy File"), "", "copy", QStringLiteral(u"\uf0c5"));
            list << action("share", Text::tr("Share with LocalSend"), "", "copy", QStringLiteral(u"\uf1e0"));
        }
    }
    if (kind == "app" || kind == "app-action")
        list << action("open", Text::tr("Open Application"), "↵", "primary", QStringLiteral(u"\uf08e"));
    else if (kind == "omarchy-action")
        list << action("open", Text::tr("Run"), "↵", "primary", QStringLiteral(u"\uf04b"));
    else if (kind == "omarchy-menu" || kind == "omarchy-link")
        list << action("open", Text::tr("Open Menu"), "↵", "primary", QStringLiteral(u"\uf054"));
    else if (kind == "fallback" && !candidate.target.isEmpty())
        list << Quicklinks::openActions(candidate.provider);
    else if (kind == "fallback")
        list << action("open", candidate.title, "↵", "primary", QStringLiteral(u"\uf002"));
    else if (kind == "quicklink" || kind == "url" || kind == "bookmark")
        list << Quicklinks::openActions(candidate.provider)
             << action("copy", Text::tr("Copy Link"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5"));
    else if (kind == "script")
        list << action("open", candidate.scriptMode == "filter" ? Text::tr("Open Command") : Text::tr("Run Script"), "↵",
                       "primary", QStringLiteral(u"\uf04b"));
    else if (kind == "snippet")
        list << action("open", Text::tr("Paste Snippet"), "↵", "primary", QStringLiteral(u"\uf0ea"))
             << action("copy", Text::tr("Copy to Clipboard"), "Ctrl ↵", "primary", QStringLiteral(u"\uf0c5"));
    else if (!file)
        list << action("open", Text::tr("Open Command"), "↵", "primary", QStringLiteral(u"\uf054"));

    if (kind.startsWith("omarchy-"))
        list << action("open-in-omarchy-menu", Text::tr("Open in Omarchy Menu"), "Ctrl ↵", "primary", QStringLiteral(u"\ue900"));
    if (kind == "fallback" || kind == "url")
        return list;

    if (kind == "app")
        list << action("open-new", Text::tr("Open New Window"), "Shift ↵", "primary", QStringLiteral(u"\uf2d2"));
    // A link that runs it, from a note, a web page or another app.
    if (kind != "file" && kind != "folder")
        list << action("copy-deeplink", Text::tr("Copy Deeplink"), "", "copy", QStringLiteral(u"\uf0c1"));
    if (kind == "app")
        list << action("copy-id", Text::tr("Copy Desktop ID"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5"));
    if (kind == "omarchy-action")
        list << action("copy-command", Text::tr("Copy Command"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5"));
    if (kind == "app" || kind == "script")
        list << action("show-in-file-manager", Text::tr("Show in File Manager"), "", "copy", QStringLiteral(u"\uf07c"));
    if (kind == "app")
        list << action("uninstall", Text::tr("Uninstall…"), "", "delete", QStringLiteral(u"\uf1f8"));
    if (kind == "script")
        list << action("edit-script", Text::tr("Edit Script"), "", "copy", QStringLiteral(u"\uf044"));
    if (kind == "quicklink") {
        list << action("edit-quicklinks", Text::tr("Edit Quicklinks"), "", "copy", QStringLiteral(u"\uf044"));
        list << (candidate.fallback ? action("remove-fallback", Text::tr("Remove from Fallbacks"), "", "configure", QStringLiteral(u"\uf00d"))
                                   : action("use-as-fallback", Text::tr("Use as Fallback"), "", "configure", QStringLiteral(u"\uf002")));
    }
    if (kind == "snippet") {
        list << action("edit-snippet", Text::tr("Edit Snippet"), "Ctrl E", "copy", QStringLiteral(u"\uf044"));
        list << action("open-in-editor", Text::tr("Open in Editor"), "", "copy", QStringLiteral(u"\uf15c"));
        list << action("show-in-file-manager", Text::tr("Show in File Manager"), "", "copy", QStringLiteral(u"\uf07c"));
    }

    if (!candidate.favoriteOrder) {
        list << action("favorite-add", Text::tr("Add to Favorites"), "Ctrl Shift F", "favorites", QStringLiteral(u"\uf005"));
    } else {
        list << action("favorite-remove", Text::tr("Remove from Favorites"), "Ctrl Shift F", "favorites", QStringLiteral(u"\uf006"));
        list << action("favorite-up", Text::tr("Move Up in Favorites"), "Ctrl Alt ↑", "favorites", QStringLiteral(u"\uf062"));
        list << action("favorite-down", Text::tr("Move Down in Favorites"), "Ctrl Alt ↓", "favorites", QStringLiteral(u"\uf063"));
    }
    list << action("set-alias", candidate.alias.isEmpty() ? Text::tr("Set Alias") : Text::tr("Change Alias"), "", "configure",
                   QStringLiteral(u"\uf02b"));
    if (!candidate.alias.isEmpty())
        list << action("remove-alias", Text::tr("Remove Alias"), "", "configure", QStringLiteral(u"\uf02b"));
    if (candidate.frecency > 1)
        list << action("reset-ranking", Text::tr("Reset Ranking"), "", "configure", QStringLiteral(u"\uf0e2"));
    if (kind == "snippet")
        list << action("delete-snippet", Text::tr("Delete Snippet"), "Ctrl D", "delete", QStringLiteral(u"\uf1f8"));
    if (kind == "quicklink")
        list << action("delete-quicklink", Text::tr("Delete Quicklink"), "Ctrl D", "delete", QStringLiteral(u"\uf1f8"));
    if (kind == "file" || kind == "folder")
        list << action("move-to-trash", Text::tr("Move to Trash"), "Ctrl D", "delete", QStringLiteral(u"\uf1f8"));
    // A file or folder is no command: it is in the list only when found.
    if (kind != "file" && kind != "folder")
        list << action("disable", kind == "project" ? Text::tr("Hide Project") : Text::tr("Disable Command"), "Alt Shift D",
                       "delete", QStringLiteral(u"\uf05e"));
    return list;
}

QHash<QString, std::optional<int>> RootSearch::reorderFavorites(const QHash<QString, Settings> &commands,
                                                                const QString &id, const QString &action) {
    QList<QPair<int, QString>> favorites;
    for (auto it = commands.constBegin(); it != commands.constEnd(); ++it)
        if (it->favoriteOrder)
            favorites << qMakePair(*it->favoriteOrder, it.key());
    std::sort(favorites.begin(), favorites.end());
    QStringList ids;
    for (const auto &favorite : favorites)
        ids << favorite.second;
    const qsizetype at = ids.indexOf(id);
    if (action == "favorite-add" && at < 0) {
        ids << id;
    } else if (action == "favorite-remove" && at >= 0) {
        ids.removeAt(at);
    } else if (action == "favorite-up" && at > 0) {
        ids.move(at, at - 1);
    } else if (action == "favorite-down" && at >= 0 && at < ids.size() - 1) {
        ids.move(at, at + 1);
    }
    QHash<QString, std::optional<int>> out;
    for (const auto &favorite : favorites)
        out.insert(favorite.second, std::nullopt);
    for (int i = 0; i < ids.size(); ++i)
        out.insert(ids[i], i);
    return out;
}

QString RootSearch::encodeComponent(const QString &text) {
    return QString::fromLatin1(QUrl::toPercentEncoding(text, "!*'()"));
}

QString RootSearch::fallbackUrl(const QString &url, const QString &query) {
    return QString(url).replace("{query}", encodeComponent(query.trimmed()));
}

QString RootSearch::fillArguments(const QString &pattern, const QHash<QString, QString> &values) {
    static const QRegularExpression placeholder("\\{(\\w+)\\}");
    QString out;
    qsizetype last = 0;
    for (auto it = placeholder.globalMatch(pattern); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += pattern.mid(last, m.capturedStart() - last);
        out += encodeComponent(values.value(m.captured(1)).trimmed());
        last = m.capturedEnd();
    }
    return out + pattern.mid(last);
}

int RootSearch::missingArgument(const QList<Argument> &arguments, const QHash<QString, QString> &values) {
    for (int i = 0; i < arguments.size(); ++i)
        if (arguments[i].required && values.value(arguments[i].name).trimmed().isEmpty())
            return i;
    return -1;
}

std::optional<RootSearch::Confirmation> RootSearch::confirmationFor(const QString &id, const QString &action) {
    if (action == "delete-all-entries" && id.startsWith(HistoryPrefix))
        return Confirmation{Text::tr("Delete All Entries?"), Text::tr("This removes every calculation from Calculator History."),
                            Text::tr("Delete All")};
    if (action == "clear-recent" && id.startsWith(EmojiPrefix))
        return Confirmation{Text::tr("Clear Recently Used?"), Text::tr("This forgets every emoji you have pasted or copied."),
                            Text::tr("Clear")};
    if (action == "delete-all-entries" && id.startsWith(ClipboardPrefix))
        return Confirmation{Text::tr("Delete All Entries?"),
                            Text::tr("This removes every unpinned entry from Clipboard History. Pinned entries are kept."),
                            Text::tr("Delete All")};
    if (action == "delete-quicklink" && id.startsWith(QStringLiteral("quicklink:")))
        return Confirmation{Text::tr("Delete Quicklink?"), Text::tr("This removes the quicklink from quicklinks.json."),
                            Text::tr("Delete")};
    if (action == "delete-snippet" && id.startsWith(QStringLiteral("snippet:")))
        return Confirmation{Text::tr("Delete Snippet?"), Text::tr("This deletes the snippet's file."), Text::tr("Delete")};
    if (action == "move-to-trash" && id.startsWith(Files::Prefix))
        return Confirmation{Text::tr("Move to Trash?"),
                            Text::tr("%1 goes to the trash, where it can be put back from.")
                                .arg(QFileInfo(id.mid(Files::Prefix.size())).fileName()),
                            Text::tr("Move to Trash")};
    // Raycast's System commands ask before they act; Omarchy's scripts don't.
    if (action != "open")
        return std::nullopt;
    if (id == "omarchy:system.shutdown")
        return Confirmation{Text::tr("Shut Down"), Text::tr("Are you sure you want to shut down?"), Text::tr("Shut Down")};
    if (id == "omarchy:system.reboot")
        return Confirmation{Text::tr("Restart"), Text::tr("Are you sure you want to restart?"), Text::tr("Restart")};
    if (id == "builtin:clear-reminders")
        return Confirmation{Text::tr("Cancel All Reminders?"),
                            Text::tr("Every reminder still waiting is cancelled, those set with Omarchy too."),
                            Text::tr("Cancel All")};
    if (id == "omarchy:system.logout")
        return Confirmation{Text::tr("Log Out"), Text::tr("Are you sure you want to log out?"), Text::tr("Log Out")};
    if (id == "builtin:ai-forget-keys")
        return Confirmation{Text::tr("Forget AI API Keys?"),
                            Text::tr("The Anthropic and OpenAI keys Omago keeps in your keyring are removed."),
                            Text::tr("Forget Keys")};
    return std::nullopt;
}

QList<QPair<QString, QString>> RootSearch::aboutFor(const Candidate &c, qint64 nowMs) {
    QList<QPair<QString, QString>> rows;
    auto add = [&](const QString &label, const QString &value) {
        if (!value.isEmpty())
            rows << qMakePair(label, value);
    };
    if (c.kind == "calculator" || c.kind == "calculator-history") {
        add(Text::tr("Question"), c.subtitle);
        add(Text::tr("Answer"), c.title);
        if (c.kind == "calculator")
            add(Text::tr("Type"), c.answerCaption);
        else
            add(Text::tr("Saved"), c.typeLabel);
        return rows;
    }
    if (c.kind == "window") {
        add(Text::tr("Title"), c.title);
        add(Text::tr("Application"), c.subtitle);
        add(Text::tr("Workspace"), c.workspace);
        add(Text::tr("Class"), c.keywords.value(0));
        add(Text::tr("Address"), c.address);
        return rows;
    }
    if (c.kind == "clipboard")
        return rows; // the detail pane says it all
    if (c.kind == "theme") {
        add(Text::tr("Theme"), c.title);
        if (c.checked)
            add(Text::tr("Status"), Text::tr("Current theme"));
        add(Text::tr("Preview"), c.image);
        return rows;
    }
    add(Text::tr("Title"), c.title);
    add(Text::tr("Type"), c.typeLabel);
    if (c.kind != "fallback")
        add(Text::tr("Location"), c.subtitle);
    if (c.kind == "bookmark") {
        add(Text::tr("Browser"), c.origin);
        add(Text::tr("Folder"), c.detail);
    }
    add(Text::tr("ID"), c.id);
    if (c.kind == "app" || c.kind == "app-action")
        add(Text::tr("Desktop Entry"), c.appId + ".desktop");
    if (c.kind == "omarchy-action")
        add(Text::tr("Command"), c.action);
    if (c.kind == "omarchy-link")
        add(Text::tr("Opens"), c.target);
    if (c.kind == "script") {
        add(Text::tr("Script"), c.target);
        const QString mode = c.scriptMode == "silent"       ? Text::tr("Silent")
                             : c.scriptMode == "fullOutput" ? Text::tr("Full Output")
                             : c.scriptMode == "inline"     ? Text::tr("Inline")
                             : c.scriptMode == "filter"     ? Text::tr("Filter")
                                                            : Text::tr("Compact");
        add(Text::tr("Mode"), mode);
    }
    add(Text::tr("URL"), c.url);
    QStringList arguments;
    for (const Argument &argument : c.arguments)
        arguments << (argument.required ? argument.name : Text::tr("%1 (optional)").arg(argument.name));
    add(Text::tr("Arguments"), arguments.join(", "));
    add(Text::tr("Keywords"), c.keywords.join(", "));
    add(Text::tr("Alias"), c.alias);
    if (c.favoriteOrder)
        add(Text::tr("Favorite"), "#" + QString::number(*c.favoriteOrder + 1));
    if (c.openedAt && *c.openedAt > 0)
        add(Text::tr("Last Opened"), relativeTime(*c.openedAt, nowMs));
    if (c.frecency > 1)
        add(Text::tr("Frecency"), QString::number(std::round(c.frecency * 10) / 10));
    return rows;
}

QString RootSearch::relativeTime(qint64 ms, qint64 nowMs) {
    const qint64 s = std::max<qint64>(0, qRound64(double(nowMs - ms) / 1000));
    if (s < 60)
        return Text::tr("Just now");
    if (s < 3600)
        return Text::tr("%n min ago", "", int(s / 60));
    if (s < 86400)
        return Text::tr("%n h ago", "", int(s / 3600));
    const qint64 d = s / 86400;
    return d == 1 ? Text::tr("Yesterday") : Text::tr("%n days ago", "", int(d));
}

void RootSearch::Index::load(const QList<Candidate> &candidates) {
    QList<Flea::Entry> entries;
    m_ids.clear();
    entries.reserve(candidates.size());
    auto fold = [](const QStringList &values) {
        QStringList out;
        for (const QString &value : values)
            out << Ranker::transliterate(value);
        return out;
    };
    for (const Candidate &c : candidates) {
        Flea::Entry entry;
        entry.title = Ranker::transliterate(c.title);
        entry.subtitle = Ranker::transliterate(c.subtitle);
        entry.alternateTitles = fold(c.alternateTitles);
        entry.keywords = fold(c.keywords);
        entry.bundleId = Ranker::transliterate(c.bundleId);
        entries << entry;
        m_ids << c.id;
    }
    m_catalog.load(entries);
}

bool RootSearch::Index::usable(const QString &query) {
    const QString q = query.trimmed();
    return !q.isEmpty() && q.size() <= Flea::MaxQueryChars;
}

QHash<QString, Flea::Hit> RootSearch::Index::hits(const QString &query, const QString &sensitivity) const {
    QHash<QString, Flea::Hit> out;
    if (!usable(query))
        return out;
    const QString folded = Ranker::transliterate(query.toLower()).trimmed();
    const QHash<int, Flea::Hit> found = m_catalog.search(folded, Flea::sensitivity(sensitivity));
    for (auto it = found.constBegin(); it != found.constEnd(); ++it)
        if (it.key() >= 0 && it.key() < m_ids.size())
            out.insert(m_ids[it.key()], it.value());
    return out;
}

RootSearch::Candidate RootSearch::clipboardCandidate(const ClipboardHistory::Entry &entry, qint64 nowMs) {
    const QString category = ClipboardHistory::primaryCategory(entry);
    Candidate c;
    c.id = ClipboardPrefix + entry.id;
    c.type = "command";
    c.kind = "clipboard";
    c.title = ClipboardHistory::title(entry);
    c.typeLabel = relativeTime(entry.updatedAt, nowMs);
    c.glyph = ClipboardHistory::glyph(category);
    return c;
}

QList<RootSearch::Section> RootSearch::clipboardSections(const QList<ClipboardHistory::Entry> &entries, const QString &query,
                                                         const QString &filter, qint64 nowMs) {
    const QString needle = query.trimmed();
    const qint64 today = QDateTime::fromMSecsSinceEpoch(nowMs).date().startOfDay().toMSecsSinceEpoch();
    const qint64 yesterday = QDateTime::fromMSecsSinceEpoch(nowMs).date().addDays(-1).startOfDay().toMSecsSinceEpoch();
    QList<QPair<int, Candidate>> pinned;
    QList<Candidate> todays, yesterdays, earlier;
    for (const ClipboardHistory::Entry &e : entries) {
        if (!ClipboardHistory::matches(e, needle, filter))
            continue;
        const Candidate c = clipboardCandidate(e, nowMs);
        if (e.pinned)
            pinned << qMakePair(*e.pinned, c);
        else
            (e.updatedAt >= today ? todays : e.updatedAt >= yesterday ? yesterdays : earlier) << c;
    }
    std::stable_sort(pinned.begin(), pinned.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QList<Section> out;
    if (!pinned.isEmpty()) {
        Section section{"clipboard-pinned", Text::tr("Pinned"), {}};
        for (const auto &p : pinned)
            section.rows << p.second;
        out << section;
    }
    if (!todays.isEmpty())
        out << Section{"clipboard-today", Text::tr("Today"), todays};
    if (!yesterdays.isEmpty())
        out << Section{"clipboard-yesterday", Text::tr("Yesterday"), yesterdays};
    if (!earlier.isEmpty())
        out << Section{"clipboard-earlier", Text::tr("Earlier"), earlier};
    return out;
}

QList<RootSearch::Action> RootSearch::clipboardActions(const ClipboardHistory::Entry &entry, const QString &appName) {
    const QString category = ClipboardHistory::primaryCategory(entry);
    const bool files = !ClipboardHistory::filePaths(entry.text).isEmpty();
    QList<Action> list;
    list << action("paste", appName.isEmpty() ? Text::tr("Paste to Active App") : Text::tr("Paste to %1").arg(appName), "↵",
                    "primary", QStringLiteral(u"\uf0ea"));
    list << action("copy", Text::tr("Copy to Clipboard"), "Ctrl ↵", "primary", QStringLiteral(u"\uf0c5"));
    if (files)
        list << action("paste-plain", Text::tr("Paste as Plain Text"), "Ctrl Shift ↵", "primary", QStringLiteral(u"\uf15c"));
    if (category == "link" || category == "email")
        list << action("open-link", category == "email" ? Text::tr("Compose Email") : Text::tr("Open in Browser"), "Ctrl O",
                       "primary", QStringLiteral(u"\uf08e"));
    else if (files)
        list << action("open-link", Text::tr("Open File"), "Ctrl O", "primary", QStringLiteral(u"\uf08e"));
    list << action("paste-sequence", Text::tr("Paste Sequentially from Here"), "", "paste", QStringLiteral(u"\uf0cb"));
    if (entry.type == "text" && !files)
        list << action("save-as-snippet", Text::tr("Save as Snippet"), "", "paste", QStringLiteral(u"\uf036"));
    if (entry.type == "text")
        list << action("text-actions", Text::tr("Text Actions"), "Tab", "paste", QStringLiteral(u"\uf246"));
    if (category == "image") {
        list << action("copy-image-text", Text::tr("Copy Text from Image"), "", "image", QStringLiteral(u"\uf031"));
        list << action("copy-qr-code", Text::tr("Copy Text from QR Code"), "", "image", QStringLiteral(u"\uf029"));
    }
    list << action(entry.pinned ? "unpin" : "pin", entry.pinned ? Text::tr("Unpin Entry") : Text::tr("Pin Entry"),
                   "Ctrl Shift P", "pin", QStringLiteral(u"\uf08d"));
    list << action("delete-entry", Text::tr("Delete Entry"), "Ctrl D", "delete", QStringLiteral(u"\uf1f8"));
    list << action("delete-all-entries", Text::tr("Delete All Entries"), "Ctrl Shift D", "delete", QStringLiteral(u"\uf1f8"));
    return list;
}

const QString RootSearch::EmojiPrefix = QStringLiteral("emoji:");

RootSearch::Candidate RootSearch::emojiCandidate(const Emoji::Item &item, const Emoji::State &state) {
    Candidate c;
    c.id = EmojiPrefix + item.symbol;
    c.type = "command";
    c.kind = "emoji";
    c.title = item.title;
    c.subtitle = Emoji::groupTitle(item.group);
    c.glyph = item.toneable ? Emoji::applyTone(item.symbol, state.tone) : item.symbol;
    c.copy = c.glyph;
    c.checked = state.pinned.contains(item.symbol);
    return c;
}

QList<RootSearch::Section> RootSearch::emojiSections(const Emoji::Data &data, const QString &query,
                                                     const Emoji::State &state) {
    QList<Section> out;
    for (const Emoji::Section &section : Emoji::sections(data, query, state)) {
        Section s;
        s.id = "emoji-" + section.id;
        s.title = section.id == "pinned"   ? Text::tr("Pinned")
                  : section.id == "recent" ? Text::tr("Recently Used")
                  : section.id == "results" ? Text::tr("Results")
                                            : Emoji::groupTitle(section.title);
        for (const Emoji::Item *item : section.items)
            s.rows << emojiCandidate(*item, state);
        out << s;
    }
    return out;
}

QList<RootSearch::Action> RootSearch::emojiActions(const Emoji::Item &item, const Emoji::State &state,
                                                   const QString &appName) {
    const bool pinned = state.pinned.contains(item.symbol);
    QList<Action> list;
    list << action("paste", appName.isEmpty() ? Text::tr("Paste to Active App") : Text::tr("Paste to %1").arg(appName), "↵",
                   "primary", QStringLiteral(u"\uf0ea"));
    list << action("copy", Text::tr("Copy to Clipboard"), "Ctrl ↵", "primary", QStringLiteral(u"\uf0c5"));
    list << action("copy-name", Text::tr("Copy Name"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5"));
    list << action(pinned ? "unpin" : "pin", pinned ? Text::tr("Unpin Emoji") : Text::tr("Pin Emoji"), "Ctrl Shift P", "pin",
                   QStringLiteral(u"\uf08d"));
    list << action("remove-recent", Text::tr("Remove from Recently Used"), "Ctrl D", "delete", QStringLiteral(u"\uf1f8"));
    list << action("clear-recent", Text::tr("Clear Recently Used"), "Ctrl Shift D", "delete", QStringLiteral(u"\uf1f8"));
    // The tones change every emoji that takes one, so they are offered on
    // each, the one in use marked.
    for (const Emoji::Tone &tone : Emoji::tones())
        list << action("tone:" + tone.id,
                       Text::tr("Skin Tone: %1").arg(QCoreApplication::translate("Emoji", tone.title)), "", "tone",
                       tone.id == state.tone ? QStringLiteral("✓") : QString());
    return list;
}

QList<QPair<QString, QString>> RootSearch::emojiAbout(const Emoji::Item &item, const QString &tone) {
    const QString symbol = item.toneable ? Emoji::applyTone(item.symbol, tone) : item.symbol;
    QStringList points;
    for (const QString &point : Emoji::codePoints(symbol))
        points << "U+" + QString::number(point.toUcs4().value(0), 16).toUpper();
    QList<QPair<QString, QString>> rows;
    rows << qMakePair(Text::tr("Emoji"), symbol) << qMakePair(Text::tr("Name"), item.title)
         << qMakePair(Text::tr("Category"), Emoji::groupTitle(item.group))
         << qMakePair(Text::tr("Code Points"), points.join(' '));
    // Omarchy's keywords often repeat the name; those words say nothing new.
    QStringList words;
    const QStringList name = item.name.split(' ', Qt::SkipEmptyParts);
    for (const QString &word : Emoji::keywords(item))
        if (!name.contains(word) && !words.contains(word))
            words << word;
    if (!words.isEmpty())
        rows << qMakePair(Text::tr("Keywords"), words.join(", "));
    return rows;
}
