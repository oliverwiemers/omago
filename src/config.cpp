// Adapted from the Tuna-style Omago's config.cpp.
#include "config.h"

#include "ai.h"
#include "paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <cmath>

#include <toml++/toml.hpp>

namespace {

QString text(std::string_view view) { return QString::fromUtf8(view.data(), qsizetype(view.size())); }

int lineOf(const toml::node &node) { return int(node.source().begin.line); }

// One table of the file, read key by key. It remembers which keys were asked
// for, so a key nobody asked for (a typo, usually) is reported rather than
// quietly ignored. A wrong value leaves the setting as it was.
class Section {
public:
    Section(const toml::table &table, const QString &name, QStringList *problems, QStringList *known)
        : m_table(table), m_name(name), m_problems(problems), m_known(known) {}

    void string(const char *key, QString *out, const QStringList &allowed = {}) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const auto value = node->value<std::string>();
        if (!value || !node->is_string())
            return fail(*node, key, "should be text in quotes");
        const QString read = text(*value);
        if (!allowed.isEmpty() && !allowed.contains(read))
            return fail(*node, key, "should be one of " + allowed.join(", "));
        *out = read;
    }

    void number(const char *key, double *out, double min, double max) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const auto value = node->value<double>();
        if (!value || !node->is_number())
            return fail(*node, key, "should be a number");
        // Asked this way round because nan, which TOML can say, is neither
        // below nor above anything.
        if (!(*value >= min && *value <= max))
            return fail(*node, key, QStringLiteral("should be between %1 and %2").arg(min).arg(max));
        *out = *value;
    }

    void whole(const char *key, int *out, int min, int max) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const auto value = node->value<int64_t>();
        if (!value || !node->is_integer())
            return fail(*node, key, "should be a whole number");
        if (*value < min || *value > max)
            return fail(*node, key, QStringLiteral("should be between %1 and %2").arg(min).arg(max));
        *out = int(*value);
    }

    void boolean(const char *key, bool *out) {
        const toml::node *node = take(key);
        if (!node)
            return;
        if (!node->is_boolean())
            return fail(*node, key, "should be true or false");
        *out = *node->value<bool>();
    }

    void strings(const char *key, QStringList *out) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const toml::array *array = node->as_array();
        if (!array)
            return fail(*node, key, "should be a list of texts in quotes");
        QStringList read;
        for (const toml::node &element : *array) {
            if (!element.is_string())
                return fail(element, key, "should be a list of texts in quotes");
            read << text(*element.value<std::string>());
        }
        *out = read;
    }

    const toml::table *table(const char *key) {
        const toml::node *node = take(key);
        if (!node)
            return nullptr;
        if (!node->is_table())
            fail(*node, key, "should be a section, as [" + QString::fromLatin1(key) + "]");
        return node->as_table();
    }

    // A list of tables, as [[name]] writes them.
    QList<const toml::table *> tables(const char *key) {
        QList<const toml::table *> found;
        const toml::node *node = take(key);
        if (!node)
            return found;
        const toml::array *array = node->as_array();
        if (!array) {
            fail(*node, key, "should be a list of sections, as [[" + QString::fromLatin1(key) + "]]");
            return found;
        }
        for (const toml::node &element : *array) {
            if (const toml::table *entry = element.as_table())
                found << entry;
            else
                fail(element, key, "should be a list of sections, as [[" + QString::fromLatin1(key) + "]]");
        }
        return found;
    }

    // Marks a key as read without reading it: one that is no setting.
    const toml::node *skip(const char *key) {
        m_taken << QString::fromLatin1(key);
        return m_table.get(key);
    }

    // Every key of the table, for the tables whose keys are the user's own.
    QList<QPair<QString, const toml::node *>> entries() {
        QList<QPair<QString, const toml::node *>> all;
        for (auto &&[key, node] : m_table) {
            m_taken << text(key.str());
            all << qMakePair(text(key.str()), &node);
        }
        return all;
    }

    void fail(const toml::node &node, const QString &key, const QString &what) {
        *m_problems << QStringLiteral("line %1: %2 %3").arg(lineOf(node)).arg(path(key), what);
    }

    void done() {
        for (auto &&[key, node] : m_table)
            if (!m_taken.contains(text(key.str())))
                *m_problems << QStringLiteral("line %1: %2 is not a setting").arg(lineOf(node)).arg(path(text(key.str())));
    }

private:
    const toml::node *take(const char *key) {
        m_taken << QString::fromLatin1(key);
        if (m_known)
            *m_known << path(QString::fromLatin1(key));
        return m_table.get(key);
    }
    QString path(const QString &key) const { return m_name.isEmpty() ? key : m_name + "." + key; }

    const toml::table &m_table;
    QString m_name;
    QStringList *m_problems;
    QStringList *m_known;
    QSet<QString> m_taken;
};

} // namespace

namespace {
Config readConfig(const QByteArray &toml, QStringList *problems, bool *readable, QStringList *known);
}

Config Config::parse(const QByteArray &toml, QStringList *problems, bool *readable) {
    return readConfig(toml, problems, readable, nullptr);
}

QStringList Config::settingNames() {
    // Every section there, once, so each asks for all of its keys.
    const QByteArray all = "[window]\n[search]\n[calculator]\n[clipboard]\n[files]\n[selection]\n[translate]\n"
                           "[ai]\n[[ai.commands]]\n[notes]\n[passwords]\n[windows]\n[aliases]\n[[links]]\n";
    QStringList problems;
    QStringList known;
    readConfig(all, &problems, nullptr, &known);
    // Sections (window) and lists of sections (ai.commands) are no settings.
    QStringList settings;
    for (const QString &name : known) {
        const bool section = std::any_of(known.cbegin(), known.cend(),
                                         [&name](const QString &other) { return other.startsWith(name + '.'); });
        if (!section && name.contains('.') && !settings.contains(name))
            settings << name;
    }
    return settings;
}

QByteArray Config::example() {
    QFile file(QStringLiteral(":/config-example.toml"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool Config::writeExample(const QString &path, QString *error) {
    const QString folder = QFileInfo(path).absolutePath();
    if (!Private::makeDirectory(folder, folder, error))
        return false;
    const QByteArray text = example();
    if (text.isEmpty()) {
        *error = QStringLiteral("the example is missing from Omago");
        return false;
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(text);
    if (!file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

namespace {
Config readConfig(const QByteArray &toml, QStringList *problems, bool *readable, QStringList *known) {
    Config config;
    problems->clear();
    if (readable)
        *readable = false;
    toml::table root;
    try {
        root = toml::parse(std::string_view(toml.constData(), size_t(toml.size())));
    } catch (const toml::parse_error &error) {
        *problems << QStringLiteral("line %1: %2").arg(error.source().begin.line).arg(text(error.description()));
        return config;
    }
    if (readable)
        *readable = true;

    Section top(root, QString(), problems, known);
    if (const toml::table *table = top.table("window")) {
        Section window(*table, "window", problems, known);
        window.number("zoom", &config.zoom, 0.8, 1.5);
        window.string("mode", &config.mode, {"expanded", "compact"});
        window.boolean("keep_visible_on_focus_loss", &config.keepVisibleOnFocusLoss);
        window.whole("pop_to_root_timeout", &config.popToRootTimeout, 0, 86400);
        window.string("escape", &config.escape, {"pop-back-or-close", "close-and-pop-to-root"});
        window.done();
    }
    if (const toml::table *table = top.table("search")) {
        Section search(*table, "search", problems, known);
        search.string("sensitivity", &config.sensitivity, {"low", "medium", "high"});
        search.boolean("root_filter", &config.rootFilter);
        search.string("navigation", &config.navigation, {"emacs", "vim"});
        search.boolean("bookmarks", &config.bookmarks);
        search.done();
    }
    if (const toml::table *table = top.table("calculator")) {
        Section calculator(*table, "calculator", problems, known);
        calculator.boolean("exchange_rates", &config.exchangeRates);
        calculator.number("rem_to_px", &config.remToPx, 1, 1000);
        calculator.number("work_hours_per_day", &config.workHoursPerDay, 1, 24);
        calculator.string("clock", &config.clock, {"auto", "12h", "24h"});
        calculator.done();
    }
    if (const toml::table *table = top.table("clipboard")) {
        Section clipboard(*table, "clipboard", problems, known);
        clipboard.boolean("history", &config.clipboardHistory);
        clipboard.string("keep", &config.clipboardKeep, {"P1D", "P1W", "P1M", "P3M", "P6M", "P1Y", "unlimited"});
        clipboard.strings("ignore_applications", &config.clipboardIgnore);
        clipboard.done();
    }
    if (const toml::table *table = top.table("files")) {
        Section files(*table, "files", problems, known);
        files.boolean("index", &config.filesIndex);
        files.boolean("hidden", &config.filesHidden);
        files.strings("ignore", &config.filesIgnore);
        files.boolean("root_search", &config.filesInRoot);
        // The Tuna-style Omago's searched folders; the index has all of home.
        if (const toml::node *node = files.skip("folders"))
            *problems << QStringLiteral("line %1: files.folders belongs to the earlier Omago and is ignored").arg(lineOf(*node));
        files.done();
    }
    if (const toml::table *table = top.table("selection")) {
        Section selection(*table, "selection", problems, known);
        selection.boolean("copy_fallback", &config.selectionCopyFallback);
        selection.done();
    }
    if (const toml::table *table = top.table("translate")) {
        Section translate(*table, "translate", problems, known);
        translate.boolean("enabled", &config.translate);
        translate.boolean("inline", &config.translateInline);
        translate.string("language", &config.translateLanguage);
        translate.string("second_language", &config.translateSecond);
        translate.done();
    }
    if (const toml::table *table = top.table("ai")) {
        Section ai(*table, "ai", problems, known);
        ai.boolean("enabled", &config.ai);
        ai.string("provider", &config.aiProvider, {"auto", "anthropic", "openai", "omarchy"});
        ai.string("model", &config.aiModel);
        ai.string("url", &config.aiUrl);
        ai.string("effort", &config.aiEffort, {"low", "medium", "high", "xhigh", "max"});
        ai.boolean("fallback", &config.aiFallback);
        for (const toml::table *entry : ai.tables("commands")) {
            Section command(*entry, "ai.commands", problems, known);
            Config::AiCommand read;
            command.string("name", &read.name);
            command.string("prompt", &read.prompt);
            command.string("output", &read.output, Ai::commandOutputs());
            command.done();
            if (read.name.trimmed().isEmpty() || read.prompt.trimmed().isEmpty())
                *problems << QStringLiteral("line %1: ai.commands needs a name and a prompt").arg(lineOf(*entry));
            else
                config.aiCommands << read;
        }
        ai.done();
    }
    if (const toml::table *table = top.table("notes")) {
        Section notes(*table, "notes", problems, known);
        notes.boolean("enabled", &config.notes);
        notes.string("folder", &config.notesFolder);
        notes.string("file", &config.notesFile);
        notes.done();
        if (config.notesFolder.trimmed().isEmpty())
            config.notesFolder = Config().notesFolder;
        if (config.notesFile.trimmed().isEmpty())
            config.notesFile = Config().notesFile;
    }
    if (const toml::table *table = top.table("passwords")) {
        Section passwords(*table, "passwords", problems, known);
        passwords.boolean("enabled", &config.passwords);
        passwords.string("manager", &config.passwordsManager, {"auto", "pass", "rbw", "bw", "op"});
        passwords.string("store", &config.passwordsStore);
        passwords.whole("clear_after", &config.passwordsClearAfter, 0, 600);
        passwords.whole("lock_after", &config.passwordsLockAfter, 0, 1440);
        passwords.done();
    }
    if (const toml::table *table = top.table("windows")) {
        Section windows(*table, "windows", problems, known);
        windows.whole("screen_gap", &config.screenGap, 0, 500);
        windows.whole("window_gap", &config.windowGap, 0, 500);
        windows.done();
    }
    if (const toml::table *table = top.table("aliases")) {
        Section aliases(*table, "aliases", problems, known);
        for (const auto &[name, node] : aliases.entries()) {
            const auto value = node->value<std::string>();
            if (!value || !node->is_string() || value->empty())
                aliases.fail(*node, name, "should be the id of a command in quotes, such as \"app:firefox\"");
            else if (name.isEmpty() || name.contains(' '))
                aliases.fail(*node, name, "should be one word");
            else
                config.aliases.insert(name.toLower(), text(*value));
        }
    }
    for (const toml::table *entry : top.tables("links")) {
        Section link(*entry, "links", problems, known);
        Config::Link read;
        link.string("name", &read.name);
        link.string("url", &read.url);
        link.done();
        if (read.name.isEmpty() || read.url.isEmpty())
            *problems << QStringLiteral("line %1: links needs a name and a url").arg(lineOf(*entry));
        else
            config.links << read;
    }
    // The Tuna-style Omago's sections, said once each rather than key by key.
    for (const char *earlier : {"settings", "sources", "scripts", "items", "combo"}) {
        if (const toml::node *node = top.skip(earlier))
            *problems << QStringLiteral("line %1: %2 belongs to the earlier Omago and is ignored")
                             .arg(lineOf(*node))
                             .arg(QString::fromLatin1(earlier));
    }
    top.done();
    return config;
}
} // namespace

ConfigStore::ConfigStore(const QString &path, QObject *parent) : QObject(parent), m_path(path) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(100);
    connect(&m_debounce, &QTimer::timeout, this, &ConfigStore::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    reload();
}

void ConfigStore::reload() {
    const QString name = QFileInfo(m_path).fileName();
    QFile file(m_path);
    QStringList problems;
    if (!file.exists()) {
        m_config = Config();
    } else if (!file.open(QIODevice::ReadOnly)) {
        problems << QStringLiteral("%1: %2").arg(name, file.errorString());
    } else {
        QStringList found;
        bool readable = false;
        const Config read = Config::parse(file.readAll(), &found, &readable);
        // Not TOML at all: keep what was in effect.
        if (readable)
            m_config = read;
        for (const QString &problem : found)
            problems << name + " " + problem;
    }
    watch();
    m_problems = problems;
    emit changed();
}

void ConfigStore::watch() {
    // An editor saves by replacing the file, which drops its watch, and the
    // file may not exist yet: watch it and its folder, or the nearest folder
    // that does exist, and re-arm after every change.
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    if (!watched.isEmpty())
        m_watcher.removePaths(watched);
    if (QFile::exists(m_path))
        m_watcher.addPath(m_path);
    QString folder = QFileInfo(m_path).absolutePath();
    while (!QDir(folder).exists() && folder != QDir::rootPath() && !folder.isEmpty())
        folder = QFileInfo(folder).absolutePath();
    if (!folder.isEmpty())
        m_watcher.addPath(folder);
}
