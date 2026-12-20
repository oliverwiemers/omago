#include "actions.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>
#include <QUrl>
#include <optional>

#include "sources.h"
#include "windowlayout.h"

namespace {

bool isTextual(const Item &item) {
    return item.kind == Item::Text || item.kind == Item::Number || item.kind == Item::Url || item.kind == Item::Emoji;
}

// A picture from the clipboard history is a file that also knows its type.
bool isPicture(const Item &item) { return item.kind == Item::File && !item.extra.value("mime").toString().isEmpty(); }

// Base64 that decodes to text, which is what the action is for: a word
// like "cafe" is valid Base64 too, but decodes to bytes nobody can read.
std::optional<QString> fromBase64(const QString &text) {
    const QString packed = text.simplified().remove(' ');
    if (packed.size() < 4 || packed.size() % 4 != 0)
        return std::nullopt;
    const auto decoded = QByteArray::fromBase64Encoding(packed.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.isEmpty())
        return std::nullopt;
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString result = utf8(decoded.decoded);
    if (utf8.hasError())
        return std::nullopt;
    for (const QChar c : result)
        if (!c.isPrint() && !c.isSpace())
            return std::nullopt;
    return result;
}

bool isJson(const QString &text) {
    const QString trimmed = text.trimmed();
    if (!trimmed.startsWith('{') && !trimmed.startsWith('['))
        return false;
    QJsonParseError error;
    QJsonDocument::fromJson(trimmed.toUtf8(), &error);
    return error.error == QJsonParseError::NoError;
}

bool applies(const QString &id, const Item &item) {
    const Item::Kind kind = item.kind;
    if (id == "browse") return kind == Item::Catalog;
    if (id == "resolve") return kind == Item::Meta;
    if (id == "run") return kind == Item::Command || (kind == Item::Script && !item.extra.value("required").toBool());
    if (id == "run-with-input") return kind == Item::Script && item.extra.value("input").toString() != "none";
    if (id == "focus" || id == "close") return kind == Item::Window;
    if (id == "apply-theme") return kind == Item::Theme;
    if (id.startsWith("layout:") || id == "to-workspace") return kind == Item::Window;
    if (id == "open") return kind == Item::App || item.isPath() || kind == Item::Url;
    if (id == "open-link") return kind == Item::Link;
    if (id == "copy") return isTextual(item) || item.isPath();
    if (id == "paste") return isTextual(item) || isPicture(item);
    if (id == "open-new" || id == "open-file") return kind == Item::App;
    if (id == "open-with" || id == "reveal" || id == "copy-path" || id == "move-to" || id == "copy-to" || id == "trash")
        return item.isPath();
    if (id == "terminal") return kind == Item::Folder;
    if (id == "send-to-link" || id == "append") return kind == Item::Text || kind == Item::Number || kind == Item::Url;
    if (id == "send-to-script") return kind == Item::Text || kind == Item::Number || kind == Item::Url || item.isPath();
    if (id == "large-type") return isTextual(item);
    if (id == "keep-calculating") return kind == Item::Number;
    if (id == "upper" || id == "lower" || id == "title-case" || id == "alternating") return kind == Item::Text;
    // The codings are offered only where they mean something, so text that
    // isn't JSON or Base64 doesn't list actions that would fail on it.
    if (id == "slug" || id == "count") return kind == Item::Text;
    if (id == "trim") return kind == Item::Text && item.value != item.value.trimmed();
    if (id == "url-encode") return kind == Item::Text;
    if (id == "url-decode")
        return (kind == Item::Text || kind == Item::Url) && item.value.contains(QRegularExpression("%[0-9A-Fa-f]{2}"));
    if (id == "base64-encode" || id == "sha256") return kind == Item::Text || kind == Item::Url;
    if (id == "base64-decode") return kind == Item::Text && fromBase64(item.value).has_value();
    if (id == "json") return kind == Item::Text && isJson(item.value);
    if (id == "copy-id")
        return kind == Item::App || item.isPath() || kind == Item::Command || kind == Item::Link || kind == Item::Script
               || kind == Item::Theme;
    return false;
}

QList<Action> table() {
    auto plain = [](const char *id, const QString &title) { return Action{id, title, Action::None, {}, QString()}; };
    auto typed = [](const char *id, const QString &title) {
        return Action{id, title, Action::TextInput, {}, QObject::tr("Type text")};
    };
    auto aimed = [](const char *id, const QString &title, const QList<Item::Kind> &accepts, const QString &prompt) {
        return Action{id, title, Action::ItemTarget, accepts, prompt};
    };
    // In the order they are offered: the first that fits a subject is what
    // Return does.
    QList<Action> actions{
        plain("browse", QObject::tr("Browse")),
        plain("resolve", QObject::tr("Resolve")),
        plain("run", QObject::tr("Run")),
        typed("run-with-input", QObject::tr("Run with Input…")),
        plain("focus", QObject::tr("Switch To")),
        plain("apply-theme", QObject::tr("Apply Theme")),
        plain("open", QObject::tr("Open")),
        typed("open-link", QObject::tr("Open Smart Link…")),
        plain("copy", QObject::tr("Copy")),
        plain("paste", QObject::tr("Paste")),
        plain("open-new", QObject::tr("Open New Window")),
        aimed("open-file", QObject::tr("Open File…"), {Item::File, Item::Folder}, QObject::tr("Choose a file")),
        aimed("open-with", QObject::tr("Open With…"), {Item::App}, QObject::tr("Choose an app")),
        plain("reveal", QObject::tr("Show in Files")),
        plain("copy-path", QObject::tr("Copy Path")),
        aimed("move-to", QObject::tr("Move To…"), {Item::Folder}, QObject::tr("Choose a folder")),
        aimed("copy-to", QObject::tr("Copy To…"), {Item::Folder}, QObject::tr("Choose a folder")),
        plain("trash", QObject::tr("Move to Trash")),
        plain("terminal", QObject::tr("Open Terminal Here")),
        aimed("send-to-link", QObject::tr("Send to Smart Link…"), {Item::Link}, QObject::tr("Choose a Smart Link")),
        aimed("append", QObject::tr("Append to File…"), {Item::File}, QObject::tr("Choose a file")),
        aimed("send-to-script", QObject::tr("Send to Script…"), {Item::Script}, QObject::tr("Choose a script")),
        plain("large-type", QObject::tr("Show in Large Type")),
        plain("keep-calculating", QObject::tr("Keep Calculating")),
        plain("upper", QObject::tr("UPPERCASE")),
        plain("lower", QObject::tr("lowercase")),
        plain("title-case", QObject::tr("Title Case")),
        plain("alternating", QObject::tr("aLtErNaTiNg cAsE")),
        plain("json", QObject::tr("Format JSON")),
        plain("base64-decode", QObject::tr("Decode Base64")),
        plain("url-decode", QObject::tr("Decode URL")),
        plain("trim", QObject::tr("Trim Spaces")),
        plain("slug", QObject::tr("Make a Slug")),
        plain("count", QObject::tr("Count Words")),
        plain("url-encode", QObject::tr("Encode for a URL")),
        plain("base64-encode", QObject::tr("Encode as Base64")),
        plain("sha256", QObject::tr("SHA-256 Hash")),
        plain("close", QObject::tr("Close")),
        Action{"to-workspace", QObject::tr("Move to Workspace…"), Action::TextInput, {}, QObject::tr("Workspace 1 to 10")},
        plain("copy-id", QObject::tr("Copy Item ID")),
    };
    // A window can be put in any of the layouts, after the usual actions.
    for (const WindowLayout::Command &command : WindowLayout::commands())
        actions << Action{"layout:" + command.name, command.title, Action::None, {}, QString()};
    return actions;
}

QString joined(const QList<Item> &items) {
    QStringList values;
    for (const Item &item : items)
        values << item.value;
    return values.join('\n');
}

QStringList values(const QList<Item> &items) {
    QStringList all;
    for (const Item &item : items)
        all << item.value;
    return all;
}

QString lastLine(const QByteArray &output) {
    const QStringList lines = QString::fromUtf8(output).split('\n', Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.constLast().trimmed();
}

const char *starterConfiguration =
    "# Omago reads this file as you save it. It holds only what differs from the\n"
    "# defaults; everything below is an example, commented out.\n"
    "\n"
    "# [settings]\n"
    "# results_delay = 0.0        # seconds before the list shows; Down shows it at once\n"
    "# typing_timeout = 2.5       # seconds of pause after which typing starts over; 0 is never\n"
    "# navigation = \"arrows\"      # \"arrows\", \"emacs\" (Ctrl+N/P/F/B) or \"vim\" (Ctrl+J/K/L/H)\n"
    "# backspace = \"clear\"        # \"clear\" or \"delete\"\n"
    "# space = \"normal\"           # \"normal\", \"text\" or \"target\"\n"
    "# text_when_no_results = false # Text Mode when nothing matches, rather than a web search\n"
    "# exchange_rates = true      # ask the European Central Bank for rates to convert currencies\n"
    "\n"
    "# [sources]                  # \"search\", \"browse\" (only by entering it) or \"off\"\n"
    "# emoji = \"browse\"\n"
    "# clipboard = \"browse\"\n"
    "# combo = \"browse\"          # \"search\" finds Combo keys by name too\n"
    "\n"
    "# [aliases]                  # an abbreviation for an item; Copy Item ID gives the id\n"
    "# ff = \"app:firefox\"\n"
    "\n"
    "# [[files.folders]]          # a list here replaces the default folders\n"
    "# path = \"~/Projects\"\n"
    "# depth = 2\n"
    "\n"
    "# [[links]]                  # a list here replaces the default Smart Links\n"
    "# name = \"Arch Wiki\"\n"
    "# url = \"https://wiki.archlinux.org/index.php?search={{input}}\"\n"
    "\n"
    "# [[items]]\n"
    "# name = \"shrug\"\n"
    "# value = \"¯\\\\_(ツ)_/¯\"\n"
    "\n"
    "# [[combo]]                  # a list here replaces the default Combo Mode keys\n"
    "# key = \"t\"\n"
    "# label = \"Terminal\"\n"
    "# command = \"omarchy-launch-terminal\"\n";

} // namespace

Actions::Actions(Platform *platform, Catalogs *catalogs, const QString &configPath)
    : m_platform(platform), m_catalogs(catalogs), m_configPath(configPath) {}

QList<Action> Actions::available(const QList<Item> &subjects) const {
    QList<Action> fitting;
    if (subjects.isEmpty())
        return fitting;
    for (const Action &action : table()) {
        const bool all = std::all_of(subjects.begin(), subjects.end(),
                                     [&](const Item &subject) { return applies(action.id, subject); });
        // A script takes one input, a source is entered one at a time, and a
        // window is placed by itself.
        const bool single = action.id == "run-with-input" || action.id == "browse" || action.id == "resolve"
                            || action.id == "open-link" || action.id.startsWith("layout:") || action.id == "to-workspace";
        if (all && (!single || subjects.size() == 1))
            fitting << action;
    }
    // Something picked from the emoji set or the clipboard history is on its
    // way into the window behind, so Paste comes before Copy for those.
    const bool inserting = std::all_of(subjects.begin(), subjects.end(), [](const Item &subject) {
        return subject.kind == Item::Emoji || subject.source == "clipboard";
    });
    if (inserting) {
        for (int i = 0; i < fitting.size(); ++i)
            if (fitting[i].id == "paste")
                fitting.move(i, 0);
    }
    return fitting;
}

Action Actions::byId(const QString &id) const {
    for (const Action &action : table())
        if (action.id == id)
            return action;
    return {};
}

QString Actions::filled(const QString &urlTemplate, const QString &input, const QString &clipboard) {
    auto encoded = [](const QString &text) { return QString::fromLatin1(QUrl::toPercentEncoding(text)); };
    QString url = urlTemplate;
    url.replace("{{input|plusify}}", encoded(input).replace("%20", "+"));
    url.replace("{{input}}", encoded(input));
    url.replace("{{clipboard}}", encoded(clipboard));
    return url;
}

QString Actions::transformed(const QString &id, const QString &text) {
    if (id == "upper")
        return text.toUpper();
    if (id == "lower")
        return text.toLower();
    if (id == "trim")
        return text.trimmed();
    if (id == "url-encode")
        return QString::fromLatin1(QUrl::toPercentEncoding(text));
    if (id == "url-decode")
        return QUrl::fromPercentEncoding(text.toUtf8());
    if (id == "base64-encode")
        return QString::fromLatin1(text.toUtf8().toBase64());
    if (id == "base64-decode")
        return fromBase64(text).value_or(text);
    if (id == "sha256")
        return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
    if (id == "json") {
        const QJsonDocument document = QJsonDocument::fromJson(text.trimmed().toUtf8());
        return document.isNull() ? text : QString::fromUtf8(document.toJson(QJsonDocument::Indented)).trimmed();
    }
    if (id == "slug") {
        // Letters lose their accents rather than the letter: "Café" is "cafe".
        QString slug;
        for (const QChar c : text.normalized(QString::NormalizationForm_KD)) {
            if (c.isMark())
                continue;
            if (c.isLetterOrNumber() && c.unicode() < 128)
                slug += c.toLower();
            else if (!slug.isEmpty() && !slug.endsWith('-'))
                slug += '-';
        }
        while (slug.endsWith('-'))
            slug.chop(1);
        return slug;
    }
    if (id == "count") {
        const int words = int(text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts).size());
        const int lines = text.isEmpty() ? 0 : int(text.count('\n')) + 1;
        return QString("%1 · %2 · %3")
            .arg(QObject::tr("%Ln words", "", words), QObject::tr("%Ln characters", "", int(text.size())),
                 QObject::tr("%Ln lines", "", lines));
    }
    QString result = text;
    if (id == "title-case") {
        bool start = true;
        for (QChar &c : result) {
            c = start ? c.toUpper() : c.toLower();
            start = !c.isLetterOrNumber() && c != '\'';
        }
    } else if (id == "alternating") {
        bool upper = false;
        for (QChar &c : result) {
            if (!c.isLetter())
                continue;
            c = upper ? c.toUpper() : c.toLower();
            upper = !upper;
        }
    }
    return result;
}

void Actions::perform(const Action &action, const QList<Item> &subjects, const Item &target, Done done) {
    // What these hand back is the changed text, to go on with.
    static const QStringList transforms{"upper", "lower", "title-case", "alternating", "json", "base64-decode", "url-decode",
                                        "trim", "slug", "count", "url-encode", "base64-encode", "sha256"};
    Outcome outcome;
    const QString id = action.id;
    Platform &platform = *m_platform;
    auto missing = [&](const QString &program) { outcome.error = QObject::tr("%1 could not be started").arg(program); };
    if (subjects.isEmpty())
        return done(outcome);
    const Item &first = subjects.constFirst();

    if (id == "browse") {
        outcome.enter = true;
    } else if (id == "open") {
        for (const Item &subject : subjects) {
            if (subject.kind == Item::App) {
                // An app that is already open is switched to rather than
                // started a second time; Open New Window is there for that.
                const Item window = m_catalogs->windowOf(subject);
                if (window.isValid())
                    Desktop::focusWindow(platform, window.value);
                else if (!Desktop::launch(platform, subject.value))
                    missing("uwsm-app");
            } else if (!Desktop::open(platform, subject.value)) {
                missing("xdg-open");
            }
        }
    } else if (id == "open-new") {
        for (const Item &subject : subjects)
            if (!Desktop::launch(platform, subject.value))
                missing("uwsm-app");
    } else if (id == "open-file") {
        for (const Item &subject : subjects)
            if (!Desktop::launch(platform, subject.value, {target.value}))
                missing("uwsm-app");
    } else if (id == "open-with") {
        if (!Desktop::launch(platform, target.value, values(subjects)))
            missing("uwsm-app");
    } else if (id == "reveal") {
        // The file manager shows the folder with the files selected.
        QStringList uris;
        for (const Item &subject : subjects)
            uris << "'" + QString::fromLatin1(QUrl::fromLocalFile(subject.value).toEncoded()).replace("'", "%27") + "'";
        if (!platform.start("gdbus", {"call", "--session", "--dest", "org.freedesktop.FileManager1", "--object-path",
                                      "/org/freedesktop/FileManager1", "--method", "org.freedesktop.FileManager1.ShowItems",
                                      "[" + uris.join(',') + "]", ""}))
            missing("gdbus");
    } else if (id == "copy-path") {
        Desktop::copy(platform, joined(subjects));
    } else if (id == "copy" || id == "paste") {
        if (isPicture(first)) {
            QFile picture(first.value);
            if (!picture.open(QIODevice::ReadOnly)) {
                outcome.error = picture.errorString();
            } else {
                platform.run("wl-copy", {"--type", first.extra.value("mime").toString()}, picture.readAll(),
                             [](int, const QByteArray &, const QByteArray &) {});
                if (id == "paste")
                    platform.later(150, [&platform] { platform.start("wtype", {"-M", "shift", "-k", "Insert", "-m", "shift"}); });
            }
        } else if (first.isPath()) {
            // Files go to the clipboard the way a file manager puts them
            // there, so they paste as files.
            QStringList uris;
            for (const Item &subject : subjects)
                uris << QString::fromLatin1(QUrl::fromLocalFile(subject.value).toEncoded());
            Desktop::copy(platform, uris.join("\r\n"), "text/uri-list");
        } else if (id == "copy") {
            Desktop::copy(platform, joined(subjects));
        } else {
            Desktop::paste(platform, joined(subjects));
        }
    } else if (id == "move-to" || id == "copy-to") {
        // Nothing is ever written over: a name already taken in the folder
        // stops the whole command before anything has moved.
        for (const Item &subject : subjects) {
            if (QFileInfo::exists(target.value + "/" + QFileInfo(subject.value).fileName())) {
                outcome.error = QObject::tr("%1 already exists in %2").arg(QFileInfo(subject.value).fileName(), Sources::shortened(target.value));
                return done(outcome);
            }
        }
        // The tools are told the same, in case a file of that name turns up
        // between the check and the move.
        const QStringList arguments = (id == "move-to" ? QStringList{"-n", "--"} : QStringList{"-a", "--update=none", "--"})
                                      + values(subjects) + QStringList{target.value + "/"};
        return platform.run(id == "move-to" ? "mv" : "cp", arguments, QByteArray(),
                            [done](int exitCode, const QByteArray &, const QByteArray &errors) {
                                Outcome result;
                                if (exitCode != 0)
                                    result.error = lastLine(errors);
                                done(result);
                            });
    } else if (id == "trash") {
        return platform.run("gio", QStringList{"trash", "--"} + values(subjects), QByteArray(),
                            [done](int exitCode, const QByteArray &, const QByteArray &errors) {
                                Outcome result;
                                if (exitCode != 0)
                                    result.error = exitCode < 0 ? QObject::tr("%1 could not be started").arg("gio") : lastLine(errors);
                                done(result);
                            });
    } else if (id == "terminal") {
        if (!platform.start("omarchy-launch-terminal", {"--dir=" + first.value}))
            missing("omarchy-launch-terminal");
    } else if (id == "send-to-link") {
        if (!Desktop::open(platform, filled(target.value, joined(subjects))))
            missing("xdg-open");
    } else if (id == "open-link") {
        if (first.value.contains("{{clipboard}}")) {
            // The clipboard is read only when the link asks for it.
            return platform.run("wl-paste", {"--no-newline"}, QByteArray(),
                                [this, first, target, done](int, const QByteArray &output, const QByteArray &) {
                                    Outcome result;
                                    if (!Desktop::open(*m_platform, filled(first.value, target.value, QString::fromUtf8(output))))
                                        result.error = QObject::tr("%1 could not be started").arg("xdg-open");
                                    done(result);
                                });
        }
        if (!Desktop::open(platform, filled(first.value, target.value)))
            missing("xdg-open");
    } else if (id == "append") {
        QFile existing(target.value);
        QByteArray contents;
        if (existing.open(QIODevice::ReadOnly))
            contents = existing.readAll();
        if (!contents.isEmpty() && !contents.endsWith('\n'))
            contents += '\n';
        contents += joined(subjects).toUtf8() + '\n';
        // Replaced whole or left as it was: a full disk can't cut the file short.
        QSaveFile file(target.value);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size() || !file.commit())
            outcome.error = QObject::tr("%1 could not be written: %2").arg(target.title, file.errorString());
    } else if (id == "send-to-script") {
        return runScript(target, values(subjects), done);
    } else if (id == "run-with-input") {
        return runScript(first, {target.value}, done);
    } else if (id == "run") {
        if (first.kind == Item::Script)
            return runScript(first, {}, done);
        // A layout picked by name places the window the launcher is over.
        static const QString own = "omago:", layout = own + "layout:";
        if (first.value.startsWith(layout))
            return placeWindow(QString(), first.value.mid(layout.size()), done);
        for (const Item &subject : subjects) {
            if (subject.value == own + "config")
                openConfiguration(&outcome);
            else if (subject.value.startsWith(own))
                outcome.internal = subject.value.mid(own.size());
            else if (!Desktop::shell(platform, subject.value))
                missing("bash");
        }
    } else if (id == "resolve") {
        if (first.value == "download") {
            const Item download = m_catalogs->lastDownload();
            if (download.isValid())
                outcome.subjects = {download};
            else
                outcome.error = QObject::tr("Downloads is empty");
        } else {
            const bool selection = first.value == "selection";
            return platform.run("wl-paste", selection ? QStringList{"--primary", "--no-newline"} : QStringList{"--no-newline"},
                                QByteArray(), [done, selection](int exitCode, const QByteArray &output, const QByteArray &) {
                                    Outcome result;
                                    const QString text = QString::fromUtf8(output);
                                    if (exitCode < 0) {
                                        result.error = QObject::tr("%1 could not be started").arg("wl-paste");
                                    } else if (exitCode != 0 || text.trimmed().isEmpty()) {
                                        result.error = selection ? QObject::tr("Nothing is selected") : QObject::tr("The clipboard holds no text");
                                    } else {
                                        // A selected path is the file it names. A line picked
                                        // with a triple click brings its line end along.
                                        const QString line = text.trimmed();
                                        const Item file = line.contains('\n') || !line.startsWith('/') ? Item() : Sources::path(line);
                                        result.subjects = {file.isValid() ? file : Item::text(text)};
                                    }
                                    done(result);
                                });
        }
    } else if (id == "focus") {
        Desktop::focusWindow(platform, first.value);
    } else if (id.startsWith("layout:")) {
        return placeWindow(first.value, id.mid(7), done);
    } else if (id == "to-workspace") {
        bool number = false;
        const int slot = target.value.trimmed().toInt(&number);
        if (number && slot >= 1 && slot <= 10)
            return placeWindow(first.value, WindowLayout::workspace(slot), done);
        outcome.error = QObject::tr("A workspace is a number from 1 to 10");
    } else if (id == "apply-theme") {
        // Omarchy's own command sets every app's colors and the background.
        if (!platform.start("omarchy", {"theme", "set", first.value}))
            missing("omarchy");
    } else if (id == "close") {
        for (const Item &subject : subjects)
            Desktop::closeWindow(platform, subject.value);
    } else if (id == "large-type") {
        outcome.largeType = joined(subjects);
    } else if (id == "keep-calculating") {
        // The result, ready for the next sum: "1.41" and then "* 12".
        outcome.text = first.value;
    } else if (transforms.contains(id)) {
        for (const Item &subject : subjects)
            outcome.subjects << Item::text(transformed(id, subject.value));
    } else if (id == "copy-id") {
        QStringList ids;
        for (const Item &subject : subjects)
            ids << (subject.isPath() ? "file:" + Sources::shortened(subject.value) : subject.id);
        Desktop::copy(platform, ids.join('\n'));
    }
    done(outcome);
}

void Actions::placeWindow(const QString &address, const QString &layout, Done done) {
    // What the arithmetic needs, in one answer: the window (one of the
    // clients, or the one Hyprland calls active, which is the one behind the
    // launcher), the monitors, and the options that put space around it. An
    // option Hyprland doesn't have, such as hyprbars' when the plugin isn't
    // loaded, is null.
    static const QString state =
        "if [[ -n $1 ]]; then w=$(hyprctl -j clients 2>/dev/null); else w=$(hyprctl -j activewindow 2>/dev/null); fi\n"
        "[[ $w == \\{* || $w == \\[* ]] || w=null\n"
        "m=$(hyprctl -j monitors 2>/dev/null); [[ $m == \\[* ]] || m=null\n"
        "o() { local v; v=$(hyprctl -j getoption \"$1\" 2>/dev/null); [[ $v == \\{* ]] && printf %s \"$v\" || printf null; }\n"
        "printf '{\"window\":%s,\"monitors\":%s,\"gapsOut\":%s,\"gapsIn\":%s,\"border\":%s,"
        "\"barsEnabled\":%s,\"barHeight\":%s,\"barTag\":%s}' \"$w\" \"$m\" "
        "\"$(o general:gaps_out)\" \"$(o general:gaps_in)\" \"$(o general:border_size)\" "
        "\"$(o plugin:hyprbars:enabled)\" \"$(o plugin:hyprbars:bar_height)\" \"$(o plugin:hyprbars:workspace_tag)\"\n";
    Platform *platform = m_platform;
    platform->run("bash", {"-c", state, "omago-window", address}, QByteArray(),
                  [this, platform, address, layout, done](int exitCode, const QByteArray &output, const QByteArray &) {
        Outcome outcome;
        if (exitCode < 0) {
            outcome.error = QObject::tr("%1 could not be started").arg("bash");
            return done(outcome);
        }
        const QJsonObject answer = QJsonDocument::fromJson(output).object();
        QJsonObject window = answer.value("window").toObject();
        for (const QJsonValue &client : answer.value("window").toArray())
            if (client.toObject().value("address").toString() == address)
                window = client.toObject();
        WindowLayout::Options options = WindowLayout::options(
            answer.value("gapsOut").toObject(), answer.value("gapsIn").toObject(), answer.value("border").toObject(),
            answer.value("barsEnabled").toObject(), answer.value("barHeight").toObject(), answer.value("barTag").toObject(),
            window.value("tags").toArray());
        QFile blocks(m_catalogs->paths().workspaces);
        if (!blocks.fileName().isEmpty() && blocks.open(QIODevice::ReadOnly))
            options.blocks = WindowLayout::blocks(blocks.readAll());
        const QString placed = window.value("address").toString();
        const WindowLayout::Plan plan = WindowLayout::plan(layout, window, answer.value("monitors").toArray(),
                                                           m_placed.contains(placed) ? std::optional(m_placed.value(placed)) : std::nullopt,
                                                           options);
        if (!plan.error.isEmpty()) {
            outcome.error = plan.error;
            return done(outcome);
        }
        // Remembered for Restore, in memory only. Closed windows never say
        // so, so the oldest are let go instead.
        m_placedOrder.removeAll(plan.address);
        if (plan.memory) {
            m_placed[plan.address] = *plan.memory;
            m_placedOrder << plan.address;
            while (m_placedOrder.size() > 200)
                m_placed.remove(m_placedOrder.takeFirst());
        } else {
            m_placed.remove(plan.address);
        }
        // Each dispatch is tried in Lua first, then in the classic form. Only
        // numbers and a checked address reach the command line.
        QStringList arguments{"-c",
                              "while (( $# >= 3 )); do r=$(hyprctl dispatch \"$1\" 2>&1); [[ $r == ok* ]] || "
                              "hyprctl dispatch \"$2\" \"$3\" >/dev/null 2>&1; shift 3; done",
                              "omago-window"};
        for (const WindowLayout::Dispatch &dispatch : plan.dispatches)
            arguments << dispatch.lua << dispatch.classic << dispatch.argument;
        if (!plan.dispatches.isEmpty() && !platform->start("bash", arguments))
            outcome.error = QObject::tr("%1 could not be started").arg("bash");
        // A window picked from the list is the one to work in next.
        else if (!address.isEmpty())
            Desktop::focusWindow(*platform, address);
        done(outcome);
    });
}

void Actions::pickColor(Done done) {
    Platform *platform = m_platform;
    platform->later(250, [platform, done] {
        platform->run("hyprpicker", {"--format=hex", "--no-fancy", "--quiet"}, QByteArray(),
                      [done](int exitCode, const QByteArray &output, const QByteArray &) {
            Outcome outcome;
            if (exitCode < 0) {
                outcome.error = QObject::tr("%1 could not be started").arg("hyprpicker");
                return done(outcome);
            }
            // Escape in hyprpicker picks nothing, and nothing comes back.
            static const QRegularExpression hex("#[0-9A-Fa-f]{6}");
            const QRegularExpressionMatch found = hex.match(QString::fromUtf8(output));
            if (found.hasMatch()) {
                Item color = Item::text(found.captured(0).toLower());
                color.subtitle = QObject::tr("Color");
                color.icon = "color:" + color.value;
                outcome.subjects = {color};
            }
            done(outcome);
        });
    });
}

void Actions::runScript(const Item &script, const QStringList &input, Done done) {
    // A script marked executable runs as itself; one that only names its
    // interpreter runs through it.
    QString program = script.value;
    QStringList arguments;
    if (!QFileInfo(script.value).isExecutable()) {
        QFile file(script.value);
        const QString first = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readLine()).trimmed() : QString();
        const QStringList interpreter = first.mid(2).split(' ', Qt::SkipEmptyParts);
        if (!first.startsWith("#!") || interpreter.isEmpty()) {
            Outcome outcome;
            outcome.error = QObject::tr("%1 can't be run").arg(script.title);
            return done(outcome);
        }
        program = interpreter.constFirst();
        arguments = interpreter.mid(1) + QStringList{script.value};
    }
    const QString mode = script.extra.value("input").toString();
    QByteArray standardInput;
    if (mode == "stdin")
        standardInput = input.join('\n').toUtf8();
    else if (mode != "none")
        arguments += input;

    const QString title = script.title;
    const QString output = script.extra.value("output").toString();
    Platform *platform = m_platform;
    if (script.extra.value("background").toBool()) {
        // The launcher goes at once, and the script reports when it is done.
        platform->run(program, arguments, standardInput, [platform, title, output](int exitCode, const QByteArray &printed, const QByteArray &errors) {
            if (exitCode != 0)
                Desktop::notify(*platform, QObject::tr("%1 failed").arg(title), lastLine(errors.isEmpty() ? printed : errors));
            else if (output == "text" && !printed.trimmed().isEmpty())
                Desktop::notify(*platform, title, QString::fromUtf8(printed).trimmed());
        });
        return done(Outcome());
    }
    platform->run(program, arguments, standardInput, [done, title, output](int exitCode, const QByteArray &printed, const QByteArray &errors) {
        Outcome outcome;
        if (exitCode != 0) {
            const QString reason = lastLine(errors.isEmpty() ? printed : errors);
            outcome.error = reason.isEmpty() ? QObject::tr("%1 failed").arg(title) : QObject::tr("%1 failed: %2").arg(title, reason);
        } else if (output == "text") {
            const QString text = QString::fromUtf8(printed).trimmed();
            if (!text.isEmpty())
                outcome.subjects = {Item::text(text)};
        } else if (output == "files") {
            // Every line is a file or a folder, and every one has to exist.
            for (const QString &line : QString::fromUtf8(printed).split('\n', Qt::SkipEmptyParts)) {
                const Item file = Sources::path(line.trimmed());
                if (!file.isValid()) {
                    outcome.subjects.clear();
                    outcome.error = QObject::tr("%1 returned a path that isn't there: %2").arg(title, line.trimmed());
                    break;
                }
                outcome.subjects << file;
            }
        }
        done(outcome);
    });
}

void Actions::openConfiguration(Outcome *outcome) {
    // The file is the user's to write; the first time, it starts as a list
    // of commented examples.
    if (!QFile::exists(m_configPath)) {
        QDir().mkpath(QFileInfo(m_configPath).absolutePath());
        QSaveFile file(m_configPath);
        if (!file.open(QIODevice::WriteOnly) || file.write(starterConfiguration) < 0 || !file.commit()) {
            outcome->error = QObject::tr("%1 could not be written: %2").arg(QFileInfo(m_configPath).fileName(), file.errorString());
            return;
        }
    }
    if (!m_platform->start("omarchy-launch-editor", {m_configPath}) && !Desktop::open(*m_platform, m_configPath))
        outcome->error = QObject::tr("%1 could not be started").arg("xdg-open");
}
