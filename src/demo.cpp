// Adapted from the Tuna-style Omago's demo.cpp.
#include "demo.h"

#include <QBuffer>
#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPdfWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <unistd.h>

#include "calculator.h"
#include "clipboardstore.h"
#include "emojistore.h"
#include "omarchymenu.h"
#include "stores.h"

namespace {

// Made-up euro rates in the ECB's format, dated today, so conversions work
// in the demo without the network.
// Google Translate's answer for a few made-up texts, in its own shape;
// anything else comes back as it went.
// A made-up model's answer, a few words at a time, as Anthropic or an
// OpenAI-compatible service streams it: a follow-up gets a short one.
QByteArray aiAnswer(const QByteArray &input) {
    const bool anthropic = input.contains("api.anthropic.com");
    const bool followUp = input.contains("\\\"role\\\":\\\"assistant\\\"");
    // An AI command on the made-up selection.
    const bool command = input.contains("<text>");
    const QString answer =
        command && input.contains("Summarize") ? QStringLiteral("- The new release ships on **Friday**.")
        : command && input.contains("Explain")  ? QStringLiteral("It says the new release is planned to go out on Friday.")
        : command && input.contains("Fix the spelling") ? QStringLiteral("Ship the new release on Friday.")
        : command ? QStringLiteral("Let's ship the new release on Friday.")
        : followUp ? QStringLiteral("For whole gigabytes, give `fd` the size as `+1G`:\n\n```bash\nfd --size +1G . ~\n```")
                 : QStringLiteral("Use `fd` with a size filter for single files, or `du` for whole folders:\n\n"
                                  "```bash\nfd --size +500M . ~\ndu -h ~ | sort -rh | head -20\n```\n\n"
                                  "- `fd --size +500M` lists the files over 500 MB.\n"
                                  "- `du -h … | sort -rh` puts the largest folders first.\n\n"
                                  "Add `--hidden` to `fd` to look in hidden folders too.");
    // Words with what follows them, so the pieces join to the answer.
    QStringList pieces;
    static const QRegularExpression word(QStringLiteral("\\S+\\s*"));
    for (auto it = word.globalMatch(answer); it.hasNext();)
        pieces << it.next().captured();
    QByteArray out;
    auto event = [&out](const QJsonObject &data) {
        out += "data: " + QJsonDocument(data).toJson(QJsonDocument::Compact) + "\n\n";
    };
    if (anthropic) {
        out += "event: message_start\n";
        event({{"type", "message_start"},
               {"message", QJsonObject{{"model", "claude-opus-5-6"}, {"role", "assistant"}, {"content", QJsonArray()}}}});
        event({{"type", "content_block_start"}, {"index", 0}, {"content_block", QJsonObject{{"type", "text"}, {"text", ""}}}});
        for (const QString &piece : std::as_const(pieces))
            event({{"type", "content_block_delta"},
                   {"index", 0},
                   {"delta", QJsonObject{{"type", "text_delta"}, {"text", piece}}}});
        event({{"type", "content_block_stop"}, {"index", 0}});
        event({{"type", "message_delta"}, {"delta", QJsonObject{{"stop_reason", "end_turn"}}}});
        event({{"type", "message_stop"}});
        return out;
    }
    for (const QString &piece : std::as_const(pieces))
        event({{"model", "inkling-2-mini-llamacpp"},
               {"choices", QJsonArray{QJsonObject{{"index", 0}, {"delta", QJsonObject{{"content", piece}}}}}}});
    event({{"choices", QJsonArray{QJsonObject{{"index", 0}, {"delta", QJsonObject()}, {"finish_reason", "stop"}}}}});
    out += "data: [DONE]\n\n";
    return out;
}

QByteArray translated(const QStringList &arguments, const QByteArray &input) {
    const QString target = QUrlQuery(QUrl(arguments.value(arguments.size() - 1))).queryItemValue("tl");
    const QString text = QUrl::fromPercentEncoding(input.mid(2));
    static const QHash<QString, QHash<QString, QString>> known{
        {"Ship the new release on Friday",
         {{"de", "Das neue Release am Freitag ausliefern"},
          {"da", "Send den nye udgivelse ud på fredag"},
          {"fr", "Livrer la nouvelle version vendredi"},
          {"es", "Publicar la nueva versión el viernes"}}},
        {"hello", {{"de", "Hallo"}, {"da", "Hej"}, {"fr", "Bonjour"}, {"es", "Hola"}, {"it", "Ciao"}, {"ja", "こんにちは"}}},
        {"good morning", {{"de", "Guten Morgen"}, {"da", "Godmorgen"}, {"fr", "Bonjour"}, {"es", "Buenos días"}}},
        {"where is the harbour",
         {{"de", "Wo ist der Hafen"}, {"da", "Hvor er havnen"}, {"fr", "Où est le port"}, {"es", "¿Dónde está el puerto?"}}},
    };
    const QString answer = known.value(text).value(target, text);
    const QJsonArray piece{answer, text};
    const QJsonArray root{QJsonArray{piece}, QJsonValue(), QStringLiteral("en")};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

// Made-up speakers, headphones and microphones, as pactl lists them.
QByteArray audioDevices(bool sources) {
    auto device = [](int index, const char *name, const char *description, int volume, bool mute, const char *availability,
                     const char *monitorOf = "n/a") {
        QJsonObject channel{{"value", volume * 65536 / 100}, {"value_percent", QStringLiteral("%1%").arg(volume)}};
        return QJsonObject{{"index", index},
                           {"name", name},
                           {"description", description},
                           {"mute", mute},
                           {"monitor_of_sink", monitorOf},
                           {"volume", QJsonObject{{"front-left", channel}, {"front-right", channel}}},
                           {"ports", QJsonArray{QJsonObject{{"name", "port"}, {"availability", availability}}}}};
    };
    QJsonArray all;
    if (sources) {
        all << device(61, "alsa_input.pci-0000_00_1f.3.analog-stereo", "Built-in Microphone", 60, false, "available");
        all << device(72, "bluez_input.tide-buds", "Tide Buds", 80, false, "unknown");
        all << device(62, "alsa_output.pci-0000_00_1f.3.analog-stereo.monitor", "Monitor of Built-in Speakers", 100, false,
                      "unknown", "alsa_output.pci-0000_00_1f.3.analog-stereo");
    } else {
        all << device(48, "alsa_output.pci-0000_00_1f.3.analog-stereo", "Built-in Speakers", 40, false, "available");
        all << device(71, "bluez_output.tide-buds", "Tide Buds", 65, false, "unknown");
        all << device(53, "alsa_output.usb-harbour-dac.analog-stereo", "Harbour USB DAC", 0, true, "available");
        all << device(54, "alsa_output.pci-0000_01_00.1.hdmi-stereo", "HDMI Output", 100, false, "not available");
    }
    return QJsonDocument(all).toJson(QJsonDocument::Compact);
}

QByteArray rates() {
    QByteArray xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gesmes:Envelope "
                     "xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
                     "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\">\n<Cube><Cube time=\"";
    xml += QDate::currentDate().toString(Qt::ISODate).toLatin1() + "\">\n";
    const struct {
        const char *code;
        const char *rate;
    } table[] = {{"USD", "1.0825"}, {"JPY", "162.40"}, {"GBP", "0.8412"}, {"DKK", "7.4610"}, {"SEK", "11.215"},
                 {"NOK", "11.640"}, {"CHF", "0.9405"}, {"PLN", "4.3125"}, {"CAD", "1.4730"}, {"AUD", "1.6420"}};
    for (const auto &row : table)
        xml += QByteArray("<Cube currency=\"") + row.code + "\" rate=\"" + row.rate + "\"/>\n";
    return xml + "</Cube></Cube>\n</gesmes:Envelope>\n";
}

struct App {
    const char *id;
    const char *name;
    const char *generic;
    const char *genericDe;
    const char *genericDa;
    const char *icon;
    const char *exec;
    const char *extra;
};

// Omarchy's own apps and a few everyone has, all made-up entries.
const App apps[] = {
    {"chromium", "Chromium", "Web Browser", "Webbrowser", "Webbrowser", "chromium", "chromium %U",
     "StartupWMClass=chromium\nActions=new-window;new-private-window;\n\n"
     "[Desktop Action new-window]\nName=New Window\nName[de]=Neues Fenster\nName[da]=Nyt vindue\nExec=chromium\n\n"
     "[Desktop Action new-private-window]\nName=New Incognito Window\nName[de]=Neues Inkognito-Fenster\n"
     "Name[da]=Nyt inkognitovindue\nExec=chromium --incognito\n"},
    {"folio", "Folio", "File Manager", "Dateimanager", "Filhåndtering", "folio", "folio %U", "MimeType=inode/directory;\n"},
    {"foot", "Foot", "Terminal", "Terminal", "Terminal", "foot", "foot", ""},
    {"omawrite", "Omawrite", "Writing", "Schreiben", "Skrivning", "omawrite", "omawrite %F",
     "MimeType=text/plain;text/markdown;\n"},
    {"omacalc", "Omacalc", "Calculator", "Rechner", "Lommeregner", "omacalc", "omacalc", ""},
    {"omacut", "Omacut", "Video Trimmer", "Videoschnitt", "Videoklipper", "omacut", "omacut %F", ""},
    {"omasnap", "Omasnap", "Screenshots", "Bildschirmfotos", "Skærmbilleder", "omasnap", "omasnap", ""},
    {"hype", "Hype", "Presentations", "Präsentationen", "Præsentationer", "hype", "hype open %F", ""},
    {"signed", "Signed", "PDF Signing", "PDF signieren", "PDF-signering", "signed", "signed %F", "MimeType=application/pdf;\n"},
    {"monologue", "Monologue", "Webcam Recorder", "Webcam-Rekorder", "Webcam-optager", "monologue", "monologue", ""},
    {"mpv", "mpv", "Media Player", "Medienwiedergabe", "Medieafspiller", "mpv", "mpv --player-operation-mode=pseudo-gui -- %U",
     "MimeType=video/mp4;audio/flac;audio/mpeg;\n"},
    {"btop", "btop", "System Monitor", "Systemmonitor", "Systemovervågning", "btop", "btop", "Terminal=true\n"},
};

// A small Omarchy menu with the ids of the real one, so Omarchy's own
// catalogs translate it where they are installed. Guards are either `true`
// or `false`, which the demo's stage answers without running anything.
const char *menu = R"jsonc({
  "appearance": {"icon":"󰏘","label":"Appearance","aliases":["style"]},
  "trigger": {"icon":"󱓞","label":"Trigger"},
  "setup": {"icon":"","label":"Setup","aliases":["settings"]},
  "install": {"icon":"󰉉","label":"Install"},
  "update": {"icon":"","label":"Update","aliases":["restart","refresh"]},
  "system": {"icon":"","label":"System","aliases":["power-menu"]},
  "system.lock": {"icon":"","label":"Lock","action":"omarchy-system-lock"},
  "system.suspend": {"icon":"󰒲","label":"Suspend","when":"true","action":"systemctl suspend"},
  "system.logout": {"icon":"󰍃","label":"Logout","action":"omarchy-system logout"},
  "system.reboot": {"icon":"󰜉","label":"Reboot","action":"omarchy-system reboot"},
  "system.shutdown": {"icon":"󰐥","label":"Shutdown","action":"omarchy-system shutdown"},
  "appearance.theme": {"icon":"󰸌","label":"Theme","aliases":["theme","themes"],"action":"omarchy-shell shell summon omarchy.image-picker '{}'"},
  "appearance.background": {"icon":"","label":"Background","aliases":["background","wallpaper"],"action":"omarchy-shell shell summon omarchy.image-picker '{}'"},
  "appearance.font": {"icon":"","label":"Font","provider":"fonts"},
  "trigger.toggle": {"icon":"󰔎","label":"Toggle","aliases":["toggle","toggles"]},
  "trigger.toggle.nightlight": {"icon":"󰔎","label":"Nightlight","checked":"true","action":"omarchy-toggle-nightlight"},
  "trigger.toggle.idle": {"icon":"󱫖","label":"Idle Lock","checked":"false","action":"omarchy-toggle-idle"},
  "trigger.toggle.top-bar": {"icon":"󰍜","label":"Top Bar","checked":"true","action":"omarchy-toggle-top-bar"},
  "setup.wifi": {"icon":"󰖩","label":"Wi-Fi","action":"omarchy-launch-wifi"},
  "setup.bluetooth": {"icon":"󰂯","label":"Bluetooth","action":"omarchy-launch-bluetooth"},
  "install.package": {"icon":"󰣇","label":"Package","action":"omarchy-pkg-install"},
  "update.omarchy": {"icon":"","iconFont":"omarchy","label":"Omarchy","action":"omarchy-update"}
}
)jsonc";

// Made-up themes, each drawn as a small desktop in its colours: the rows
// `omarchy-theme-switcher --print-rows` prints, once populate() has drawn
// them.
struct DemoTheme {
    const char *slug;
    const char *background;
    const char *foreground;
    const char *accent;
};

const DemoTheme themes[] = {
    {"tokyo-night", "#1a1b26", "#a9b1d6", "#7aa2f7"},  {"catppuccin", "#1e1e2e", "#cdd6f4", "#89b4fa"},
    {"catppuccin-latte", "#eff1f5", "#4c4f69", "#1e66f5"}, {"gruvbox", "#282828", "#ebdbb2", "#d79921"},
    {"nord", "#2e3440", "#d8dee9", "#88c0d0"},         {"everforest", "#2d353b", "#d3c6aa", "#a7c080"},
    {"kanagawa", "#1f1f28", "#dcd7ba", "#7e9cd8"},     {"rose-pine", "#faf4ed", "#575279", "#d7827e"},
    {"matte-black", "#121212", "#bebebe", "#e68e0d"},  {"osaka-jade", "#111c18", "#c1c497", "#509475"},
};

QByteArray themeRows;

QImage preview(const DemoTheme &theme) {
    const QColor background(theme.background), foreground(theme.foreground), accent(theme.accent);
    const bool light = background.lightnessF() > 0.5;
    QImage image(640, 360, QImage::Format_RGB32);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    // A wallpaper: the background, lit by the accent from one corner.
    QLinearGradient wallpaper(0, 0, 640, 360);
    wallpaper.setColorAt(0, light ? background.darker(108) : background.lighter(140));
    wallpaper.setColorAt(0.6, background);
    wallpaper.setColorAt(1, QColor::fromHsvF(accent.hsvHueF(), accent.hsvSaturationF() * 0.6, light ? 0.85 : 0.35));
    painter.fillRect(image.rect(), wallpaper);
    // The bar.
    painter.fillRect(QRect(0, 0, 640, 18), background);
    painter.setPen(Qt::NoPen);
    for (int i = 0; i < 5; ++i) {
        painter.setBrush(i == 0 ? accent : QColor(foreground.red(), foreground.green(), foreground.blue(), 90));
        painter.drawEllipse(QPointF(14 + i * 14, 9), 3.5, 3.5);
    }
    // Two windows, the focused one with the accent border, and lines of text.
    auto window = [&](const QRect &rect, bool focused) {
        painter.setPen(QPen(focused ? accent : QColor(foreground.red(), foreground.green(), foreground.blue(), 60), 2));
        painter.setBrush(light ? background.lighter(104) : background);
        painter.drawRect(rect);
        painter.setPen(Qt::NoPen);
        for (int line = 0; line < (rect.height() - 30) / 18; ++line) {
            const int width = (rect.width() - 40) * (line % 3 == 2 ? 55 : line % 2 ? 80 : 95) / 100;
            painter.setBrush(line % 4 == 0 ? accent : QColor(foreground.red(), foreground.green(), foreground.blue(), 150));
            painter.drawRoundedRect(QRect(rect.x() + 20, rect.y() + 20 + line * 18, width, 7), 3, 3);
        }
    };
    window(QRect(14, 32, 360, 314), true);
    window(QRect(388, 32, 238, 150), false);
    window(QRect(388, 196, 238, 150), false);
    return image;
}

// Script Commands, as a user might write them: one with a choice and an
// optional text, one that shows its output, one in its row, one that reads
// text on its input and gives text back, and one that asks first.
const struct {
    const char *file;
    const char *script;
} scripts[] = {
    {"disk-usage.sh", "#!/bin/bash\n"
                      "# @raycast.schemaVersion 1\n"
                      "# @raycast.title Disk Usage\n"
                      "# @raycast.mode fullOutput\n"
                      "# @raycast.packageName System\n"
                      "# @raycast.icon \xf0\x9f\x92\xbe\n"
                      "df -h --output=source,size,used,avail,pcent,target\n"},
    {"open-project.sh",
     "#!/bin/bash\n"
     "# @raycast.schemaVersion 1\n"
     "# @raycast.title Open Project\n"
     "# @raycast.mode silent\n"
     "# @raycast.packageName Developer\n"
     "# @raycast.icon \xf0\x9f\x93\x81\n"
     "# @raycast.argument1 {\"type\": \"dropdown\", \"placeholder\": \"Project\", \"data\": ["
     "{\"title\": \"Tide Tables\", \"value\": \"tide-tables\"}, {\"title\": \"Harbour Map\", \"value\": \"harbour-map\"}, "
     "{\"title\": \"Lisbon Trip\", \"value\": \"lisbon-trip\"}]}\n"
     "# @raycast.argument2 {\"type\": \"text\", \"placeholder\": \"Branch\", \"optional\": true}\n"
     "cd ~/Projects/\"$1\" && git switch \"${2:-main}\" >/dev/null && echo \"Opened $1\"\n"},
    {"find-issue.sh", "#!/bin/bash\n"
                      "# @omago.title Find Issue\n"
                      "# @omago.packageName Made-up Tracker\n"
                      "# @omago.output items\n"
                      "# @omago.placeholder Search issues…\n"
                      "# @omago.icon \xf0\x9f\x90\x9b\n"
                      "q=$(cat); tracker search --json \"$q\"\n"},
    {"ssh-hosts.sh", "#!/bin/bash\n"
                     "# @omago.title SSH Hosts\n"
                     "# @omago.packageName Developer\n"
                     "# @omago.output items\n"
                     "# @omago.icon \xf0\x9f\x96\xa5\n"
                     "if [ -n \"$1\" ]; then omarchy-launch-terminal ssh \"$1\"; echo \"Connecting to $1\"; exit; fi\n"
                     "awk '/^Host / && $2 !~ /[*?]/ {print $2}' ~/.ssh/config\n"},
    {"shout.sh", "#!/bin/bash\n"
                 "# @omago.title Shout\n"
                 "# @omago.packageName Text\n"
                 "# @omago.input stdin-required\n"
                 "# @omago.output text\n"
                 "# @omago.placeholder Text\n"
                 "# @omago.icon \xf0\x9f\x93\xa3\n"
                 "tr '[:lower:]' '[:upper:]'\n"},
    {"update-mirrors.sh", "#!/bin/bash\n"
                          "# @raycast.schemaVersion 1\n"
                          "# @raycast.title Update Mirrors\n"
                          "# @raycast.mode fullOutput\n"
                          "# @raycast.needsConfirmation true\n"
                          "# @raycast.packageName System\n"
                          "# @raycast.icon \xf0\x9f\x94\x84\n"
                          "sudo reflector --latest 10 --sort rate --save /etc/pacman.d/mirrorlist\n"},
    {"weather.sh", "#!/bin/bash\n"
                   "# @raycast.schemaVersion 1\n"
                   "# @raycast.title Weather\n"
                   "# @raycast.mode inline\n"
                   "# @raycast.refreshTime 30m\n"
                   "# @raycast.packageName Made-up Weather\n"
                   "# @raycast.icon \xe2\x9b\x85\n"
                   "curl -s 'wttr.in/Lisbon?format=%t+%C'\n"},
};

// What the made-up scripts print, colours and all.
QByteArray scriptOutput(const QString &file, const QStringList &arguments, const QByteArray &input) {
    if (file == "disk-usage.sh")
        return "\x1b[1mFilesystem      Size  Used Avail Use% Mounted on\x1b[0m\n"
               "/dev/nvme0n1p2  930G  412G  518G  \x1b[32m45%\x1b[0m /\n"
               "/dev/nvme0n1p1  1.0G  210M  814M  \x1b[32m21%\x1b[0m /boot\n"
               "/dev/sda1       1.8T  1.6T  201G  \x1b[31m89%\x1b[0m /mnt/photos\n"
               "tmpfs            16G  1.2G   15G   \x1b[32m8%\x1b[0m /tmp\n";
    if (file == "open-project.sh")
        return "Opened " + arguments.value(0).toUtf8() + "\n";
    if (file == "find-issue.sh") {
        // Made-up issues, the ones that match what was typed.
        const struct {
            const char *key;
            const char *title;
            const char *state;
        } issues[] = {
            {"TIDE-12", "Tide table shows yesterday after midnight", "Open"},
            {"TIDE-15", "Add the spring tides to the calendar export", "In progress"},
            {"MAP-3", "Harbour map tiles load slowly on 4G", "Open"},
            {"MAP-7", "Buoy markers overlap at low zoom", "Done"},
        };
        const QString query = QString::fromUtf8(input).trimmed();
        QJsonArray items;
        for (const auto &issue : issues) {
            const QString title = QString::fromUtf8(issue.title), key = QString::fromUtf8(issue.key);
            if (!query.isEmpty() && !title.contains(query, Qt::CaseInsensitive) && !key.contains(query, Qt::CaseInsensitive))
                continue;
            items << QJsonObject{{"title", title},
                                 {"subtitle", key + " \u00b7 " + QString::fromUtf8(issue.state)},
                                 {"arg", key},
                                 {"url", "https://tracker.example.org/" + key}};
        }
        return QJsonDocument(QJsonObject{{"items", items}}).toJson(QJsonDocument::Compact);
    }
    if (file == "ssh-hosts.sh")
        return arguments.isEmpty() ? "harbour.example.org\nlighthouse.local\npi@tide-gauge\nbuoy-42.example.net\n"
                                   : "Connecting to " + arguments.value(0).toUtf8() + "\n";
    if (file == "shout.sh")
        return QString::fromUtf8(input).toUpper().toUtf8();
    if (file == "update-mirrors.sh")
        return "\x1b[1;34m::\x1b[0m\x1b[1m Rating 10 mirrors\x1b[0m\n"
               "  mirror.example.org          \x1b[32m41.2 MiB/s\x1b[0m\n"
               "  ftp.made-up.net             \x1b[32m35.8 MiB/s\x1b[0m\n"
               "  archive.nowhere.test        \x1b[33m12.1 MiB/s\x1b[0m\n"
               "  slow.mirror.invalid         \x1b[31m 0.4 MiB/s\x1b[0m\n"
               "\x1b[1;32m==>\x1b[0m\x1b[1m Saved /etc/pacman.d/mirrorlist\x1b[0m\n";
    if (file == "weather.sh")
        return "+18\xc2\xb0" "C Sunny\n";
    return QByteArray();
}

// A script's run line is `bash -lc <line> script <folder> <path> <args…>`.
QString scriptFile(const QString &program, const QStringList &arguments) {
    return program == "bash" && arguments.value(2) == "script" ? QFileInfo(arguments.value(4)).fileName() : QString();
}

bool write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}

// Runs statements against a new SQLite file, each with its values bound in
// order.
class Sqlite {
public:
    explicit Sqlite(const QString &path) : m_name("omago-demo-" + QString::number(++s_count)) {
        QFile::remove(path);
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        db.setDatabaseName(path);
        if (!db.open())
            qWarning("omago: demo database %s: %s", qPrintable(path), qPrintable(db.lastError().text()));
    }
    ~Sqlite() {
        QSqlDatabase::database(m_name, false).close();
        QSqlDatabase::removeDatabase(m_name);
    }
    Sqlite(const Sqlite &) = delete;
    Sqlite &operator=(const Sqlite &) = delete;

    qint64 run(const QString &sql, const QVariantList &values = {}) {
        QSqlQuery query(QSqlDatabase::database(m_name, false));
        query.prepare(sql);
        for (int i = 0; i < values.size(); ++i)
            query.bindValue(i, values[i]);
        if (!query.exec())
            qWarning("omago: demo database: %s", qPrintable(query.lastError().text()));
        return query.lastInsertId().toLongLong();
    }

private:
    static inline int s_count = 0;
    QString m_name;
};

QString origin(const QString &url) {
    const QUrl parsed(url);
    return parsed.scheme() + "://" + parsed.host();
}

// A made-up file, last changed `daysAgo` days ago.
void writeAged(const QString &path, const QByteArray &data, double daysAgo) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(data);
    // Written out first, or closing would make it new again.
    file.flush();
    file.setFileTime(QDateTime::currentDateTimeUtc().addSecs(qint64(-daysAgo * 86400)), QFileDevice::FileModificationTime);
}

// A one-page PDF with a title and a few lines, as pdftoppm can draw it.
QByteArray demoPdf(const QString &title, const QStringList &lines) {
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter pdf(&buffer);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setResolution(72);
        pdf.setTitle(title);
        QPainter painter(&pdf);
        painter.setPen(QColor("#1f2328"));
        QFont heading = painter.font();
        heading.setPixelSize(28);
        heading.setBold(true);
        painter.setFont(heading);
        painter.drawText(QPointF(48, 80), title);
        painter.fillRect(QRectF(48, 100, 420, 4), QColor("#5b8def"));
        QFont body = heading;
        body.setPixelSize(14);
        body.setBold(false);
        painter.setFont(body);
        for (int i = 0; i < lines.size(); ++i)
            painter.drawText(QPointF(48, 150 + i * 26), lines[i]);
        for (int i = 0; i < 5; ++i)
            painter.fillRect(QRectF(48, 320 + i * 40, 120 + i * 60, 24), QColor::fromHsv(210 + i * 12, 120, 230));
    }
    return data;
}

// A made-up picture: a gradient between two colours, with a hill.
QByteArray demoPicture(const QColor &from, const QColor &to, const char *format) {
    QImage image(960, 640, QImage::Format_RGB32);
    QPainter painter(&image);
    QLinearGradient sky(0, 0, 0, image.height());
    sky.setColorAt(0, from);
    sky.setColorAt(1, to);
    painter.fillRect(image.rect(), sky);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(to.darker(160));
    painter.drawEllipse(QPointF(300, 760), 520, 300);
    painter.setBrush(from.lighter(130));
    painter.drawEllipse(QPointF(760, 150), 60, 60);
    painter.end();
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, format);
    return data;
}

// A made-up home folder for Search Files: documents, pictures, downloads
// and two git projects, and what GTK apps opened lately.
QString writeHome(const QString &home) {
    const struct {
        const char *path;
        const char *text;
        double daysAgo;
    } texts[] = {
        {"Documents/notes.md", "# Notes\n\n- Call the bakery about Friday\n- Renew the passport\n- Try the new Omarchy theme\n", 1},
        {"Documents/Recipes/sourdough.md", "# Sourdough\n\n500 g flour, 350 g water, 100 g starter, 10 g salt.\n", 12},
        {"Documents/budget-2026.csv", "Month,Rent,Food,Travel\nJanuary,950,320,80\nFebruary,950,290,140\n", 6},
        {"Downloads/setup-guide.txt", "Setup guide\n\n1. Unpack the archive.\n2. Run the installer.\n", 0.2},
        {"Music/Demo Band - First Light.flac", "", 40},
        {"Work/omago/README.md", "# Omago\n\nA launcher and command palette for Omarchy.\n", 0.05},
        {"Work/omago/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(omago)\n", 3},
        {"Work/omago/src/launcher.cpp", "#include \"launcher.h\"\n\n// The window's state and keys.\n", 0.1},
        {"Work/omago/.git/HEAD", "ref: refs/heads/main\n", 0.05},
        {"Work/website/index.html", "<!doctype html>\n<title>Ada Example</title>\n<h1>Hello</h1>\n", 9},
        {"Work/website/.git/HEAD", "ref: refs/heads/main\n", 9},
        {"Work/website/node_modules/left-pad/index.js", "module.exports = () => {};\n", 30},
    };
    for (const auto &text : texts)
        writeAged(home + "/" + text.path, QByteArray(text.text), text.daysAgo);
    writeAged(home + "/Documents/Reports/quarterly-report.pdf",
              demoPdf("Quarterly Report", {"Q4 2026, made up for the demo", "Revenue up 12 %", "Three new customers"}), 0.1);
    writeAged(home + "/Documents/Taxes/receipt-2026-03.pdf", demoPdf("Receipt", {"Sample Store", "Total 42.00"}), 60);
    writeAged(home + "/Downloads/invoice-1042.pdf", demoPdf("Invoice 1042", {"Made-up Company", "Due in 14 days"}), 0.5);
    writeAged(home + "/Pictures/Holiday/beach.jpg", demoPicture(QColor("#7ec8e3"), QColor("#f2d16b"), "JPG"), 3);
    writeAged(home + "/Pictures/Holiday/mountains.jpg", demoPicture(QColor("#9bb7d4"), QColor("#4f6d5a"), "JPG"), 3);
    writeAged(home + "/Downloads/wallpaper.png", demoPicture(QColor("#1a1b26"), QColor("#7aa2f7"), "PNG"), 2);

    // Opened lately, newest first: the report, the notes, a picture.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const struct {
        const char *path;
        const char *mime;
        qint64 secondsAgo;
    } recent[] = {
        {"Documents/Reports/quarterly-report.pdf", "application/pdf", 2 * 3600},
        {"Documents/notes.md", "text/markdown", 26 * 3600},
        {"Pictures/Holiday/beach.jpg", "image/jpeg", 3 * 86400},
        {"Documents/budget-2026.csv", "text/csv", 6 * 86400},
    };
    QByteArray xbel = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      "<xbel version=\"1.0\" xmlns:bookmark=\"http://www.freedesktop.org/standards/desktop-bookmarks\" "
                      "xmlns:mime=\"http://www.freedesktop.org/standards/shared-mime-info\">\n";
    for (const auto &entry : recent) {
        const QByteArray when = now.addSecs(-entry.secondsAgo).toString(Qt::ISODateWithMs).toUtf8();
        xbel += "  <bookmark href=\"" + QUrl::fromLocalFile(home + "/" + entry.path).toEncoded() + "\" added=\"" + when
                + "\" modified=\"" + when + "\" visited=\"" + when + "\">\n"
                + "    <info><metadata owner=\"http://freedesktop.org\"><mime:mime-type type=\"" + entry.mime
                + "\"/></metadata></info>\n  </bookmark>\n";
    }
    xbel += "</xbel>\n";
    const QString recentFile = home + "/.local/share/recently-used.xbel";
    writeAged(recentFile, xbel, 0);
    return recentFile;
}

} // namespace

QByteArray Demo::siteIcon(const QColor &color, int size) {
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(0, 0, size, size), size / 5.0, size / 5.0);
        painter.setBrush(QColor(255, 255, 255, 220));
        painter.drawEllipse(QRectF(size * 0.3, size * 0.3, size * 0.4, size * 0.4));
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return png;
}

void Demo::writeChromium(const QString &profile, const QList<Site> &sites) {
    QDir().mkpath(profile);
    // Folders as Chromium nests them, under the bookmarks bar.
    int id = 10;
    QJsonObject bar{{"children", QJsonArray()}, {"name", "Bookmarks bar"}, {"type", "folder"}, {"id", "1"},
                    {"guid", "0bc5d13f-2cba-5d74-951f-3f233fe6c908"}};
    std::function<void(QJsonObject &, const QStringList &, const QJsonObject &)> place =
        [&](QJsonObject &folder, const QStringList &path, const QJsonObject &node) {
            QJsonArray children = folder.value("children").toArray();
            if (path.isEmpty()) {
                children << node;
            } else {
                qsizetype at = -1;
                for (qsizetype i = 0; i < children.size(); ++i)
                    if (children[i].toObject().value("type") == "folder" && children[i].toObject().value("name") == path.first())
                        at = i;
                QJsonObject sub = at >= 0 ? children[at].toObject()
                                          : QJsonObject{{"children", QJsonArray()}, {"name", path.first()}, {"type", "folder"},
                                                        {"id", QString::number(++id)}};
                place(sub, path.mid(1), node);
                if (at >= 0)
                    children[at] = sub;
                else
                    children << sub;
            }
            folder.insert("children", children);
        };
    for (const Site &site : sites) {
        if (!site.bookmarked)
            continue;
        ++id;
        place(bar, site.folders,
              QJsonObject{{"type", "url"}, {"name", site.title}, {"url", site.url}, {"id", QString::number(id)},
                          {"guid", QStringLiteral("00000000-0000-4000-8000-%1").arg(id, 12, 10, QChar('0'))}});
    }
    const QJsonObject roots{{"bookmark_bar", bar},
                            {"other", QJsonObject{{"children", QJsonArray()}, {"name", "Other bookmarks"}, {"type", "folder"}}},
                            {"synced", QJsonObject{{"children", QJsonArray()}, {"name", "Mobile bookmarks"}, {"type", "folder"}}}};
    write(profile + "/Bookmarks", QJsonDocument(QJsonObject{{"roots", roots}, {"version", 1}}).toJson());

    Sqlite db(profile + "/Favicons");
    db.run("CREATE TABLE favicons(id INTEGER PRIMARY KEY, url LONGVARCHAR NOT NULL, icon_type INTEGER DEFAULT 1)");
    db.run("CREATE TABLE icon_mapping(id INTEGER PRIMARY KEY, page_url LONGVARCHAR NOT NULL, icon_id INTEGER, "
           "page_url_type INTEGER DEFAULT 0)");
    db.run("CREATE TABLE favicon_bitmaps(id INTEGER PRIMARY KEY, icon_id INTEGER NOT NULL, last_updated INTEGER DEFAULT 0, "
           "image_data BLOB, width INTEGER DEFAULT 0, height INTEGER DEFAULT 0, last_requested INTEGER DEFAULT 0)");
    for (const Site &site : sites) {
        if (site.icon.isEmpty())
            continue;
        const qint64 icon = db.run("INSERT INTO favicons(url) VALUES (?)", {origin(site.url) + "/favicon.ico"});
        db.run("INSERT INTO icon_mapping(page_url, icon_id) VALUES (?, ?)", {site.url, icon});
        db.run("INSERT INTO favicon_bitmaps(icon_id, image_data, width, height) VALUES (?, ?, ?, ?)",
               {icon, site.icon, site.iconWidth, site.iconWidth});
    }
}

void Demo::writeFirefox(const QString &profile, const QList<Site> &sites) {
    QDir().mkpath(profile);
    {
        Sqlite db(profile + "/places.sqlite");
        db.run("CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url LONGVARCHAR, title LONGVARCHAR, rev_host LONGVARCHAR, "
               "visit_count INTEGER DEFAULT 0, guid TEXT)");
        db.run("CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER DEFAULT NULL, parent INTEGER, "
               "position INTEGER, title LONGVARCHAR, keyword_id INTEGER, folder_type TEXT, dateAdded INTEGER, "
               "lastModified INTEGER, guid TEXT)");
        // Firefox's own folders, as every profile has them.
        const struct {
            int id;
            int parent;
            const char *title;
            const char *guid;
        } roots[] = {{1, 0, "", "root________"},      {2, 1, "menu", "menu________"},   {3, 1, "toolbar", "toolbar_____"},
                     {4, 1, "tags", "tags________"},  {5, 1, "unfiled", "unfiled_____"}, {6, 1, "mobile", "mobile______"}};
        for (const auto &root : roots)
            db.run("INSERT INTO moz_bookmarks(id, type, parent, position, title, guid) VALUES (?, 2, ?, 0, ?, ?)",
                   {root.id, root.parent, QString::fromLatin1(root.title), QString::fromLatin1(root.guid)});
        QHash<QString, qint64> folders;
        int position = 0;
        int guid = 0;
        auto folderFor = [&](const QStringList &path) {
            qint64 parent = 3;
            QString key;
            for (const QString &name : path) {
                key += "/" + name;
                if (!folders.contains(key))
                    folders.insert(key, db.run("INSERT INTO moz_bookmarks(type, parent, position, title, guid) "
                                               "VALUES (2, ?, ?, ?, ?)",
                                               {parent, position++, name, QStringLiteral("folder%1____").arg(++guid, 2, 10, QChar('0'))}));
                parent = folders.value(key);
            }
            return parent;
        };
        qint64 lastPlace = 0;
        for (const Site &site : sites) {
            if (!site.bookmarked)
                continue;
            lastPlace = db.run("INSERT INTO moz_places(url, title) VALUES (?, ?)", {site.url, site.title});
            db.run("INSERT INTO moz_bookmarks(type, fk, parent, position, title, guid) VALUES (1, ?, ?, ?, ?, ?)",
                   {lastPlace, folderFor(site.folders), position++, site.title,
                    QStringLiteral("bookmark%1__").arg(++guid, 2, 10, QChar('0'))});
        }
        // A tag on the last one: an entry under the tags folder, which is
        // no bookmark of its own.
        if (lastPlace) {
            const qint64 tag = db.run("INSERT INTO moz_bookmarks(type, parent, position, title, guid) VALUES (2, 4, 0, ?, ?)",
                                      {QStringLiteral("reading"), QStringLiteral("tagfolder___")});
            db.run("INSERT INTO moz_bookmarks(type, fk, parent, position, title, guid) VALUES (1, ?, ?, 0, NULL, ?)",
                   {lastPlace, tag, QStringLiteral("tagentry____")});
        }
    }
    Sqlite icons(profile + "/favicons.sqlite");
    icons.run("CREATE TABLE moz_icons(id INTEGER PRIMARY KEY, icon_url TEXT NOT NULL, fixed_icon_url_hash INTEGER NOT NULL, "
              "width INTEGER NOT NULL DEFAULT 0, root INTEGER NOT NULL DEFAULT 0, color INTEGER, "
              "expire_ms INTEGER NOT NULL DEFAULT 0, flags INTEGER NOT NULL DEFAULT 0, data BLOB)");
    icons.run("CREATE TABLE moz_pages_w_icons(id INTEGER PRIMARY KEY, page_url TEXT NOT NULL, page_url_hash INTEGER NOT NULL)");
    icons.run("CREATE TABLE moz_icons_to_pages(page_id INTEGER NOT NULL, icon_id INTEGER NOT NULL, "
              "expire_ms INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (page_id, icon_id))");
    for (const Site &site : sites) {
        if (site.icon.isEmpty())
            continue;
        const qint64 icon = icons.run("INSERT INTO moz_icons(icon_url, fixed_icon_url_hash, width, data) VALUES (?, 0, ?, ?)",
                                      {origin(site.url) + "/favicon.ico", site.iconWidth, site.icon});
        const qint64 page = icons.run("INSERT INTO moz_pages_w_icons(page_url, page_url_hash) VALUES (?, 0)", {site.url});
        icons.run("INSERT INTO moz_icons_to_pages(page_id, icon_id) VALUES (?, ?)", {page, icon});
    }
}

namespace {

// The user's processes on the made-up desktop, and two that are the
// session's own, a root one and a zombie, which are never listed.
QString writeProcesses(const QString &root) {
    struct Process {
        int pid;
        const char *name;
        const char *command; // its arguments, split at spaces
        qint64 kilobytes;
        uint uid;
        char state;
    };
    const uint me = ::getuid();
    const Process processes[] = {
        {1001, "systemd", "/usr/lib/systemd/systemd --user", 12800, me, 'S'},
        {1210, "Hyprland", "Hyprland", 268000, me, 'S'},
        {2, "kthreadd", "", 0, 0, 'S'},
        {2412, "chromium", "/usr/lib/chromium/chromium --ozone-platform=wayland", 831488, me, 'S'},
        {2468, "chromium", "/usr/lib/chromium/chromium --type=renderer", 411648, me, 'S'},
        {3120, "omawrite", "omawrite /home/ada/notes.md", 151552, me, 'S'},
        {3301, "foot", "foot", 38912, me, 'S'},
        {3305, "bash", "bash", 6144, me, 'S'},
        {3390, "node", "node /home/ada/Projects/tide-tables/server.js", 270336, me, 'S'},
        {3502, "mpv", "mpv --player-operation-mode=pseudo-gui -- harbour.mp4", 98304, me, 'S'},
        {3600, "tide-sync", "tide-sync", 0, me, 'Z'},
        {512, "sshd", "sshd: /usr/bin/sshd -D", 8192, 0, 'S'},
    };
    for (const Process &p : processes) {
        const QString folder = root + "/" + QString::number(p.pid);
        write(folder + "/status", QStringLiteral("Name:\t%1\nState:\t%2 (sleeping)\nUid:\t%3\t%3\t%3\t%3\nVmRSS:\t%4 kB\n")
                                      .arg(p.name, QChar(p.state))
                                      .arg(p.uid)
                                      .arg(p.kilobytes)
                                      .toUtf8());
        // The 22nd field is when it started.
        write(folder + "/stat", QStringLiteral("%1 (%2) %3 1 %1 %1 0 -1 4194560 0 0 0 0 0 0 0 0 20 0 1 0 %4 0 0\n")
                                    .arg(p.pid)
                                    .arg(p.name, QChar(p.state))
                                    .arg(100000 + p.pid)
                                    .toUtf8());
        QByteArray command = QByteArray(p.command).replace(' ', '\0');
        if (!command.isEmpty())
            command += '\0';
        write(folder + "/cmdline", command);
    }
    return root;
}

} // namespace

Demo::Files Demo::populate(const QString &root, const Paths &paths) {
    Files files;
    files.applications = {root + "/applications"};
    files.hides = root + "/omarchy/launcher.hides";
    files.menu = {root + "/omarchy/omarchy-menu.jsonc", root + "/omarchy/extensions/omarchy-menu.jsonc",
                  qEnvironmentVariable("OMARCHY_PATH", "/usr/share/omarchy") + "/default/i18n", QString()};

    for (const App &app : apps) {
        const QString entry = QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nGenericName=%2\n"
                                             "GenericName[de]=%3\nGenericName[da]=%4\nIcon=%5\nExec=%6\n%7")
                                  .arg(QString::fromUtf8(app.name), QString::fromUtf8(app.generic),
                                       QString::fromUtf8(app.genericDe), QString::fromUtf8(app.genericDa),
                                       QString::fromUtf8(app.icon), QString::fromUtf8(app.exec),
                                       QString::fromUtf8(app.extra));
        write(files.applications.constFirst() + "/" + app.id + ".desktop", entry.toUtf8());
    }
    write(files.hides, QByteArray());
    write(files.menu.defaults, QByteArray(menu));
    // Programs `>` completes, as empty files: none of them is run.
    files.programs = root + "/bin";
    // rbw too, so Search Passwords has a made-up vault to read.
    for (const char *program : {"bat", "btop", "bash", "git", "grep", "htop", "journalctl", "ls", "lsblk", "lsof",
                                "nvim", "rbw", "systemctl", "uptime"}) {
        const QString path = files.programs + "/" + program;
        write(path, QByteArray());
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
    for (const auto &script : scripts) {
        const QString path = paths.scripts() + "/" + script.file;
        write(path, QByteArray(script.script));
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }

    // Made-up snippets, with a header, placeholders and arguments.
    const struct {
        const char *file;
        const char *text;
    } snippets[] = {
        {"home-address.md", "---\nname: Home Address\nkeyword: ;addr\n---\nAda Example\n12 Sample Street\n1234 Demotown\n"},
        {"signature.md", "---\nname: Signature\nkeyword: ;sig\n---\nBest regards,\nAda\n"},
        {"meeting-reply.md",
         "---\nname: Meeting Reply\n---\nHi {argument name=\"Name\"},\n\nthanks for the invitation. "
         "{argument name=\"Answer\" options=\"I'll be there, I can't make it\"}.\n\n{snippet name=\"Signature\"}\n"},
        {"todays-date.md", "---\nname: Today's Date\nkeyword: ;date\n---\n{date format=\"yyyy-MM-dd\"}\n"},
        {"bug-report.md", "---\nname: Bug Report\n---\n## Steps\n{cursor}\n\n## Expected\n\n## Actual\n"},
    };
    for (const auto &snippet : snippets)
        write(paths.snippets() + "/" + snippet.file, QByteArray(snippet.text));

    // Two made-up browsers' bookmarks and the icons they keep, Hyprland's
    // wiki in both; and icons for a few quicklinks' sites, visited but not
    // bookmarked.
    files.home = root + "/home";
    files.configHome = files.home + "/.config";
    writeChromium(files.configHome + "/chromium/Default",
                  {{"Omarchy Manual", "https://learn.omacom.io/2/the-omarchy-manual", {}, siteIcon(QColor("#1f1f28"))},
                   {"Hyprland Wiki", "https://wiki.hypr.land/", {}, siteIcon(QColor("#29a4bd"))},
                   {"Project Board", "https://board.example.com/omago", {"Work"}, siteIcon(QColor("#e0a33a"))},
                   {"Team Calendar", "https://calendar.example.org/team", {"Work"}, siteIcon(QColor("#5b8def"))},
                   {"Sourdough Bread", "https://recipes.example.net/sourdough", {"Recipes"}, siteIcon(QColor("#b5654a"))},
                   {"Qt on GitHub", "https://github.com/qt", {"Work", "Code"}, siteIcon(QColor("#24292f"))},
                   {"Wikipedia", "https://en.wikipedia.org/", {}, siteIcon(QColor("#636466")), 32, false},
                   {"DuckDuckGo", "https://duckduckgo.com/", {}, siteIcon(QColor("#de5833")), 32, false}});
    writeFirefox(files.home + "/.mozilla/firefox/demo1234.default-release",
                 {{"Arch Linux News", "https://archlinux.org/news/", {}, siteIcon(QColor("#1793d1"))},
                  {"Hyprland Wiki", "https://wiki.hypr.land/", {}, siteIcon(QColor("#29a4bd"))},
                  {"Qt 6 Documentation", "https://doc.qt.io/qt-6/", {"Reading"}, siteIcon(QColor("#41cd52"))},
                  {"The Rust Book", "https://doc.rust-lang.org/book/", {"Reading"}}});
    files.recentFile = writeHome(files.home);
    // Made-up hosts, one of them from an included file, and a pattern
    // that is no host of its own.
    write(files.home + "/.ssh/config", "Host harbour\n  HostName harbour.example.org\n  User ada\n\n"
                                        "Host lighthouse\n  HostName 10.0.0.12\n  User keeper\n  Port 2222\n\n"
                                        "Host *.internal\n  User ops\n\nInclude config.d/*\n");
    write(files.home + "/.ssh/config.d/work", "Host build-box\n  HostName build.example.com\n  User ci\n");
    files.processes = writeProcesses(root + "/proc");
    write(root + "/runtime/omarchy-reminders/" + ReminderUnit + ".message", "Take the bread out of the oven");
    files.mimeapps = root + "/mimeapps.list";
    write(files.mimeapps, "[Default Applications]\napplication/pdf=signed.desktop\ntext/markdown=omawrite.desktop\n");

    // Omarchy's state: a block of workspaces for each monitor, and the
    // theme in use.
    files.workspaces = root + "/omarchy/state/monitors/workspaces";
    write(files.workspaces, "0\tDP-1\tMade-up Display 1\n1\tHDMI-A-1\tMade-up Display 2\n");
    files.themeName = root + "/omarchy/state/current/theme.name";
    write(files.themeName, "tokyo-night\n");
    const QString previews = root + "/theme-previews";
    QDir().mkpath(previews);
    themeRows.clear();
    for (const DemoTheme &theme : themes) {
        const QString path = previews + "/" + theme.slug + ".png";
        preview(theme).save(path);
        themeRows += (path + '\t' + path + '\n').toUtf8();
    }

    // What a few weeks of use would have taught it: two favourites, an
    // alias, and the commands opened most.
    CommandStore commands(paths.config);
    commands.update("omarchy:system.lock", [](RootSearch::Settings &s) { s.favoriteOrder = 0; });
    commands.update("app:omawrite", [](RootSearch::Settings &s) { s.favoriteOrder = 1; });
    commands.update("builtin:switch-theme", [](RootSearch::Settings &s) { s.alias = "th"; });
    commands.flush();
    FrecencyStore frecency(paths.data);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const struct {
        const char *id;
        const char *query;
        int times;
    } visits[] = {
        {"app:chromium", "ch", 9}, {"app:foot", "te", 6}, {"app:folio", "fo", 4},
        {"builtin:switch-theme", "theme", 3}, {"app:omacalc", "calc", 2},
    };
    for (const auto &visit : visits)
        for (int i = 0; i < visit.times; ++i)
            frecency.recordVisit(visit.id, visit.query, now - qint64(i + 1) * 3 * 3600 * 1000);
    frecency.flush();

    // Rates fetched a moment ago, and a few calculations copied before.
    if (Private::makeDirectory(paths.cache, paths.cache) && Private::makeFile(paths.cache + "/rates.xml")) {
        QSaveFile file(paths.cache + "/rates.xml");
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly) && file.write(rates()) >= 0)
            file.commit();
    }
    Calculator::Env env;
    env.nowMs = now;
    env.rates = Calculator::readEcbRates(rates());
    CalculatorStore calculator(paths.data);
    const struct {
        const char *query;
        qint64 ago; // minutes
    } calculations[] = {
        {"2560 / 1440 * 1080", 9 * 24 * 60}, {"72 f to c", 3 * 24 * 60}, {"€249 in dkk", 26 * 60},
        {"5 ft 11 in to cm", 4 * 60},        {"#7aa2f7", 95},           {"45 min * 3", 12},
    };
    for (const auto &c : calculations)
        if (const auto r = Calculator::evaluate(QString::fromUtf8(c.query), env))
            calculator.save({{}, r->input, r->result, r->copy, r->kind, 0}, now - c.ago * 60 * 1000);
    calculator.flush();

    // A clipboard of made-up copies: notes, a link, a colour, a command
    // copied a few times, a screenshot, a picture file and a pinned line.
    ClipboardStore clipboard(paths.data);
    auto md5 = [](const QByteArray &data) {
        return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
    };
    auto copied = [&](const QString &text, const char *appId, const char *app, qint64 minutesAgo, int times = 1) {
        ClipboardHistory::Observation o;
        o.type = "text";
        o.text = text;
        o.mime = text.startsWith("file://") ? "text/uri-list" : "text/plain";
        o.hash = md5(text.toUtf8());
        o.bytes = text.toUtf8().size();
        o.source = ClipboardHistory::Source{appId, app};
        for (int i = times - 1; i >= 0; --i)
            clipboard.record(o, now - minutesAgo * 60 * 1000 - i * 3600 * 1000);
    };
    auto picture = [&](const QString &path, const DemoTheme &theme) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        preview(theme).save(&buffer, "PNG");
        write(path, png);
        return png;
    };
    copied("ssh harbour.example.org", "foot", "Foot", 6 * 24 * 60);
    copied("Sunrise over the harbour, then the tide turns at 7:40. Bring the tide tables and a warm coat; the wind "
           "picks up after noon.\n\nThe ferry leaves from pier 3.",
           "omawrite", "Omawrite", 3 * 24 * 60);
    copied("mailto:crew@example.org", "chromium", "Chromium", 26 * 60);
    const QString harbour = root + "/Pictures/harbour-at-dawn.png";
    picture(harbour, themes[5]);
    copied("file://" + harbour, "folio", "Folio", 22 * 60);
    {
        const QByteArray png = picture(clipboard.directory() + "/screenshot.png", themes[0]);
        const QString path = clipboard.directory() + "/" + md5(png) + ".png";
        QFile::rename(clipboard.directory() + "/screenshot.png", path);
        ClipboardHistory::Observation o;
        o.type = "image";
        o.path = path;
        o.mime = "image/png";
        o.hash = md5(png);
        o.bytes = png.size();
        o.source = ClipboardHistory::Source{"chromium", "Chromium"};
        clipboard.record(o, now - 3 * 3600 * 1000);
    }
    copied("git commit -m \"Fix the tide calculation\"", "foot", "Foot", 2 * 60, 3);
    copied("#7aa2f7", "chromium", "Chromium", 64);
    copied("https://learn.omacom.io/2/the-omarchy-manual", "chromium", "Chromium", 20);
    copied("Meet at the harbour at 7, bring the tide tables.", "omawrite", "Omawrite", 5);
    for (const ClipboardHistory::Entry &e : clipboard.entries())
        if (e.text.startsWith("ssh "))
            clipboard.setPinned(e.id, true, now);
    clipboard.flush();

    // Emoji used now and then, two of them pinned.
    EmojiStore emoji(paths.data);
    const struct {
        const char16_t *symbol;
        int visits;
        qint64 minutesAgo;
    } used[] = {
        {u"\U0001F44D", 6, 30}, {u"\U0001F389", 3, 90}, {u"\U0001F602", 4, 300}, {u"\u2764\uFE0F", 2, 26 * 60},
        {u"\U0001F64F", 1, 50 * 60}, {u"\u2705", 5, 20}, {u"\U0001F680", 1, 4 * 24 * 60},
    };
    for (const auto &u : used)
        for (int i = 0; i < u.visits; ++i)
            emoji.recordVisit(QString::fromUtf16(u.symbol), QString(), now - u.minutesAgo * 60 * 1000);
    emoji.setPinned(QStringLiteral(u"\U0001F30A"), true);
    emoji.setPinned(QStringLiteral(u"\u2693"), true);
    emoji.flush();
    return files;
}

std::unique_ptr<FakeHyprland> Demo::hyprland(const QString &directory) {
    auto hyprland = std::make_unique<FakeHyprland>(directory);
    hyprland->answers["monitors"] = QJsonDocument(QJsonArray{
        QJsonObject{{"id", 0}, {"name", "DP-1"}, {"width", 2560}, {"height", 1440}, {"x", 0}, {"y", 0},
                    {"scale", 1.25}, {"transform", 0}, {"focused", true}, {"reserved", QJsonArray{0, 26, 0, 0}},
                    {"activeWorkspace", QJsonObject{{"id", 1}, {"name", "1"}}}},
        QJsonObject{{"id", 1}, {"name", "HDMI-A-1"}, {"width", 1920}, {"height", 1080}, {"x", 2048}, {"y", 0},
                    {"scale", 1.0}, {"transform", 0}, {"focused", false}, {"reserved", QJsonArray{0, 26, 0, 0}},
                    {"activeWorkspace", QJsonObject{{"id", 13}, {"name", "13"}}}},
    }).toJson(QJsonDocument::Compact);
    auto client = [](const char *address, const char *windowClass, const char *title, int workspace, const char *name,
                     int monitor, QJsonArray at, QJsonArray size, bool floating, int focus) {
        return QJsonObject{{"address", address},   {"class", windowClass}, {"title", title},
                           {"workspace", QJsonObject{{"id", workspace}, {"name", name}}},
                           {"monitor", monitor},   {"mapped", true},       {"hidden", false},
                           {"at", at},             {"size", size},         {"floating", floating},
                           {"fullscreen", 0},      {"pinned", false},      {"tags", QJsonArray()},
                           {"focusHistoryID", focus}};
    };
    const QJsonArray clients{
        client("0xdeadbeef01", "chromium", "Tide tables — Chromium", 1, "1", 0, {10, 36}, {2028, 1106}, false, 0),
        client("0xdeadbeef02", "omawrite", "Trip to Lisbon", 2, "2", 0, {10, 36}, {1009, 1106}, false, 1),
        client("0xdeadbeef03", "foot", "~/Projects/tide-tables", 13, "13", 1, {2058, 36}, {1900, 1034}, false, 2),
        client("0xdeadbeef04", "folio", "Pictures", 2, "2", 0, {1029, 36}, {1009, 1106}, false, 3),
        client("0xdeadbeef05", "omacut", "harbour-timelapse.mp4", -99, "special:minimized", 0, {424, 240}, {1200, 700},
               true, 4),
    };
    hyprland->answers["clients"] = QJsonDocument(clients).toJson(QJsonDocument::Compact);
    hyprland->answers["activewindow"] = QJsonDocument(clients.first().toObject()).toJson(QJsonDocument::Compact);
    // Over the terminal on the second monitor.
    hyprland->answers["cursorpos"] = R"({"x":2500,"y":500})";
    // A keyboard with an English and a German layout, the English in use.
    hyprland->answers["devices"] = QJsonDocument(QJsonObject{
        {"mice", QJsonArray{}},
        {"keyboards", QJsonArray{QJsonObject{{"address", "0xdeadbeef10"},
                                             {"name", "harbour-keyboard"},
                                             {"layout", "us,de,dk"},
                                             {"variant", ",nodeadkeys,"},
                                             {"active_keymap", "English (US)"},
                                             {"main", true}}}}}).toJson(QJsonDocument::Compact);
    hyprland->answers["switchxkblayout"] = "ok";
    return hyprland;
}

bool Demo::Stage::start(const QString &, const QStringList &, const QString &) { return true; }

QByteArray Demo::pickInput(bool files) {
    if (files)
        return "omago/README.md\nomago/docs/SPEC.md\nomago/docs/ROADMAP.md\nomago/src/\nomago/src/launcher.cpp\n"
               "omago/src/Main.qml\nomago/share/omago.svg\nnotes/groceries.txt\nnotes/trip-to-aarhus.md\n"
               "talks/launcher-ideas.pdf\n";
    return "main\nfeature/argument-pills\nfeature/script-filters\nfeature/shell-runner\nfix/focus-on-other-monitor\n"
           "fix/emoji-skin-tones\ndocs/readme-shortcuts\nrelease/0.2\nexperiment/quicklinks\n";
}

QList<MediaPlayers::Player> Demo::players() {
    MediaPlayers::Player radio;
    radio.service = QStringLiteral("org.mpris.MediaPlayer2.tideradio");
    radio.identity = QStringLiteral("Tide Radio");
    radio.status = QStringLiteral("Playing");
    radio.title = QStringLiteral("Harbour Lights");
    radio.artist = QStringLiteral("The Low Tides");
    radio.changed = 2;
    MediaPlayers::Player podcast;
    podcast.service = QStringLiteral("org.mpris.MediaPlayer2.chromium.instance4242");
    podcast.identity = QStringLiteral("Chromium");
    podcast.status = QStringLiteral("Paused");
    podcast.title = QStringLiteral("Knots for Beginners");
    podcast.changed = 1;
    return {radio, podcast};
}

namespace {

// Search Passwords' made-up vault: ids, names, users and folders, and a
// made-up password and one-time code for each.
const struct {
    const char *id;
    const char *name;
    const char *user;
    const char *folder;
    const char *url;
    const char *totp;
} vault[] = {
    {"0d5e3c1a-7f2b-4e8d-9a61-3b2c4d5e6f70", "Harbour Bank", "ada@example.org", "Finance", "https://bank.example", "JBSWY3DPEHPK3PXP"},
    {"1a2b3c4d-5e6f-4a7b-8c9d-0e1f2a3b4c5d", "Mastodon", "@ada@tide.example", "Social", "https://tide.example", ""},
    {"2b3c4d5e-6f7a-4b8c-9d0e-1f2a3b4c5d6e", "Lighthouse Router", "admin", "Home", "http://192.168.1.1", ""},
    {"3c4d5e6f-7a8b-4c9d-0e1f-2a3b4c5d6e7f", "Tide Tables Cloud", "ada", "Work", "https://tides.example", "GEZDGNBVGY3TQOJQ"},
    {"4d5e6f7a-8b9c-4d0e-1f2a-3b4c5d6e7f8a", "Ferry Tickets", "ada.l", "", "https://ferry.example", ""},
};

QByteArray vaultList() {
    QByteArray out;
    for (const auto &entry : vault)
        out += QByteArray(entry.id) + '\t' + entry.name + '\t' + entry.user + '\t' + entry.folder + '\n';
    return out;
}

QByteArray vaultEntry(const QString &id) {
    for (const auto &entry : vault) {
        if (id != QLatin1String(entry.id))
            continue;
        const QJsonObject data{{"username", entry.user},
                               {"password", QStringLiteral("made-up-%1").arg(QString::fromLatin1(entry.id).left(8))},
                               {"totp", *entry.totp ? QJsonValue(entry.totp) : QJsonValue()},
                               {"uris", QJsonArray{QJsonObject{{"uri", entry.url}}}}};
        return QJsonDocument(QJsonObject{{"id", entry.id}, {"name", entry.name}, {"data", data}}).toJson(QJsonDocument::Compact);
    }
    return QByteArray();
}

} // namespace

QByteArray Demo::output(const QString &program, const QStringList &arguments, const QByteArray &input) {
    if (const QString file = scriptFile(program, arguments); !file.isEmpty())
        return scriptOutput(file, arguments.mid(5), input);
    // A `>` command run in the background: bash would read it from its
    // file, and remove that; here it is only read.
    if (program == "bash" && arguments.value(0) == "-l") {
        QFile file(arguments.value(1));
        const QString command = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed().section('\n', -1)
                                                                : QString();
        file.remove();
        if (command.startsWith("uptime"))
            return " 11:02:13 up 3 days,  2:41,  1 user,  load average: 0.42, 0.38, 0.35\n";
        if (command.startsWith("ls"))
            return "\x1b[1;34mDesktop\x1b[0m  \x1b[1;34mDocuments\x1b[0m  \x1b[1;34mDownloads\x1b[0m  "
                   "\x1b[1;34mPictures\x1b[0m  \x1b[1;34mProjects\x1b[0m  notes.md  tide-tables.csv\n";
        return (command + ": made-up output\n").toUtf8();
    }
    // Made-up AUR packages, whatever was asked.
    if (program == "curl" && arguments.join(' ').contains("aur.archlinux.org")) {
        auto package = [](const char *name, const char *version, const char *description, int votes) {
            return QJsonObject{{"Name", name}, {"Version", version}, {"Description", description}, {"NumVotes", votes}};
        };
        return QJsonDocument(QJsonObject{{"resultcount", 3},
                                         {"results", QJsonArray{package("tide-tables-git", "r212.4f1c0de-1",
                                                                        "Tide tables for the terminal (git)", 41),
                                                                package("harbour-cli", "0.9.2-1", "Book a berth from the shell", 7),
                                                                package("lighthouse-bin", "2.3.0-1",
                                                                        "A beacon for your local network", 128)}},
                                         {"type", "search"}, {"version", 5}})
            .toJson(QJsonDocument::Compact);
    }
    if (program == "curl" && arguments.join(' ').contains("translate.googleapis.com"))
        return translated(arguments, input);
    // The question goes in curl's config, on its input.
    if (program == "curl" && arguments.contains("--config") &&
        (input.contains("api.anthropic.com") || input.contains("/chat/completions")))
        return aiAnswer(input);
    if (program == "curl")
        return rates();
    // A made-up vault in rbw, unlocked.
    if (program == "rbw" && arguments.value(0) == "list")
        return vaultList();
    if (program == "rbw" && arguments.value(0) == "get")
        return vaultEntry(arguments.value(arguments.size() - 1));
    // A made-up key for Claude, so the demo can ask.
    if (program == "secret-tool" && arguments.value(0) == "lookup")
        return arguments.contains("anthropic") ? "sk-ant-demo-made-up\n" : QByteArray();
    if (program == "pactl") {
        if (arguments.contains("get-default-sink"))
            return "alsa_output.pci-0000_00_1f.3.analog-stereo\n";
        if (arguments.contains("get-default-source"))
            return "alsa_input.pci-0000_00_1f.3.analog-stereo\n";
        if (arguments.contains("get-sink-volume"))
            return "Volume: front-left: 26214 /  40% / -23.88 dB,   front-right: 26214 /  40% / -23.88 dB\n";
        if (arguments.contains("list"))
            return audioDevices(arguments.contains("sources"));
    }
    if (program == "omarchy-audio-output-sink")
        return "alsa_output.pci-0000_00_1f.3.analog-stereo\n";
    // Made-up headphones and a keyboard; a phone turns up in a scan.
    if (program == "omarchy-bluetooth") {
        if (arguments.contains("toggle"))
            return R"({"available":true,"powered":true,"power":"on"})";
        if (!arguments.contains("list") && !arguments.contains("scan"))
            return "{}";
        QJsonArray devices{
            QJsonObject{{"address", "AA:BB:CC:00:11:22"}, {"name", "Tide Buds"}, {"label", "Tide Buds"}, {"icon", "audio-headset"},
                        {"paired", true}, {"trusted", true}, {"connected", true}, {"battery", 80}},
            QJsonObject{{"address", "AA:BB:CC:00:11:33"}, {"name", "Harbour Keyboard"}, {"label", "Harbour Keyboard"},
                        {"icon", "input-keyboard"}, {"paired", true}, {"trusted", true}, {"connected", false}, {"battery", QJsonValue()}},
        };
        if (arguments.contains("scan"))
            devices << QJsonObject{{"address", "AA:BB:CC:00:11:44"}, {"name", "Ada's Phone"}, {"label", "Ada's Phone"},
                                   {"icon", "phone"}, {"paired", false}, {"trusted", false}, {"connected", false}, {"battery", QJsonValue()}};
        return QJsonDocument(devices).toJson(QJsonDocument::Compact);
    }
    // A few of the repositories' packages, some installed.
    if (program == "pacman" && arguments == QStringList{"-Ss"})
        return "core/bash 5.3.3-2 [installed]\n    The GNU Bourne Again shell\n"
               "extra/btop 1.4.5-1 [installed]\n    A monitor of system resources\n"
               "extra/fd 10.3.0-1\n    Simple, fast and user-friendly alternative to find\n"
               "extra/gimp 3.0.6-2\n    GNU Image Manipulation Program\n"
               "extra/htop 3.4.1-1\n    Interactive process viewer\n"
               "extra/inkscape 1.4.2-6\n    Professional vector graphics editor\n"
               "extra/obs-studio 32.0.2-1\n    Free, open source software for live streaming and recording\n"
               "extra/ripgrep 14.1.1-2 [installed]\n    A search tool that combines the usability of ag with the raw speed of grep\n"
               "extra/tealdeer 1.7.2-1\n    A fast tldr client in Rust\n"
               "extra/vlc 3.0.21-21\n    Multi-platform MPEG, VCD/DVD, and DivX player\n"
               "omarchy/omacalc 1.2.0-1 [installed]\n    A calculator for Omarchy\n";
    if (program == "pacman" && arguments.value(0) == "-Qqo")
        return "chromium\n";
    // Two reminders waiting, one with a message.
    if (program == "systemctl" && arguments.contains("list-timers")) {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        auto timer = [](const QString &unit, qint64 next) {
            return QJsonObject{{"unit", unit + ".timer"}, {"activates", unit + ".service"}, {"next", double(next) * 1000000}};
        };
        return QJsonDocument(QJsonArray{timer(ReminderUnit, now + 15 * 60), timer(TimerUnit, now + 40 * 60)})
            .toJson(QJsonDocument::Compact);
    }
    // Made-up networks: the one in use, a saved one, an open one and a locked one.
    if (program == "omarchy-network-wifi") {
        if (arguments.contains("toggle"))
            return R"({"radio":"on"})";
        if (!arguments.contains("list"))
            return "{}";
        auto network = [](const char *ssid, int signal, const char *security, QJsonArray bands, bool connected, bool known) {
            return QJsonObject{{"ssid", ssid}, {"signal", signal}, {"security", security}, {"bands", bands},
                               {"connected", connected}, {"known", known}};
        };
        return QJsonDocument(QJsonArray{network("Harbour", 82, "WPA2", {"2.4", "5"}, true, true),
                                        network("Lighthouse", 64, "WPA2 WPA3", {"5"}, false, true),
                                        network("Ferry Free Wi-Fi", 51, "open", {"2.4"}, false, false),
                                        network("Tidewater 5G", 38, "WPA2", {"5"}, false, false)})
            .toJson(QJsonDocument::Compact);
    }
    // What is selected and copied on the made-up desktop: a line of text,
    // and some JSON on the clipboard.
    if (program == "wl-paste") {
        if (arguments.contains("--list-types"))
            return "text/plain;charset=utf-8\nUTF8_STRING\n";
        return arguments.contains("--primary") ? QByteArray("Ship the new release on Friday")
                                               : QByteArray("{\"name\": \"Ada\", \"languages\": [\"en\", \"da\"], \"tide\": 1.4}");
    }
    if (program == "omarchy-theme-switcher")
        return themeRows;
    QByteArray output;
    const QString script = program == "bash" ? arguments.value(1) : QString();
    // The menu's guards, each `true` or `false`, answered as the shell would.
    static const QRegularExpression guard("if \\{ (true|false)\\n\\} >/dev/null 2>&1; then echo '([^']+):1'");
    for (auto it = guard.globalMatch(script); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        output += (m.captured(2) + (m.captured(1) == "true" ? ":1\n" : ":0\n")).toUtf8();
    }
    // Made-up fonts for the font menu.
    if (const OmarchyMenu::Provider *fonts = OmarchyMenu::provider("fonts"); fonts && script == fonts->script) {
        for (const char *font : {"Cascadia Mono", "Fira Code", "JetBrainsMono Nerd Font", "Iosevka"})
            output += QByteArray(font) + '\t' + font + "\tJetBrainsMono Nerd Font\n";
    }
    return output;
}

void Demo::Stage::run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) {
    // Answered on the event loop, as a real program would be.
    QTimer::singleShot(0, [done, output = output(program, arguments, input)] { done(0, output, QByteArray()); });
}

void Demo::Stage::later(int milliseconds, std::function<void()> then) { QTimer::singleShot(milliseconds, then); }

int Demo::Stage::stream(const QString &program, const QStringList &arguments, const QByteArray &input, Output out,
                        Finished done) {
    // A line every so often, as a slow program would print them.
    const QList<QByteArray> lines = output(program, arguments, input).split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QByteArray line = i + 1 < lines.size() ? lines[i] + '\n' : lines[i];
        QTimer::singleShot(StreamLineMs * i, [out, line] {
            if (!line.isEmpty())
                out(line);
        });
    }
    QTimer::singleShot(StreamLineMs * int(lines.size()), [done] { done(0); });
    return 1;
}

void Demo::Stage::stop(int) {}

bool Demo::Stage::shell(const QStringList &) { return true; }

bool Demo::Stage::notify(const QString &, const QString &, const QString &) { return true; }
