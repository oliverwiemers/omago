#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>

#include <toml++/toml.hpp>

namespace {

QString text(std::string_view view) { return QString::fromUtf8(view.data(), qsizetype(view.size())); }

// One table of the file, read key by key. It remembers which keys were asked
// for, so a key nobody asked for (a typo, usually) is reported rather than
// quietly ignored.
class Section {
public:
    Section(const toml::table &table, const QString &name, QStringList *errors)
        : m_table(table), m_name(name), m_errors(errors) {}

    void string(const char *key, QString *out, const QStringList &allowed = {}) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const auto value = node->value<std::string>();
        if (!value)
            return fail(*node, key, "should be a string");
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
            return fail(*node, key, QString("should be between %1 and %2").arg(min).arg(max));
        *out = *value;
    }

    void whole(const char *key, int *out, int min, int max) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const auto value = node->value<int64_t>();
        if (!value || !node->is_number())
            return fail(*node, key, "should be a whole number");
        if (*value < min || *value > max)
            return fail(*node, key, QString("should be between %1 and %2").arg(min).arg(max));
        *out = int(*value);
    }

    void boolean(const char *key, bool *out) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const auto value = node->value<bool>();
        if (!value || !node->is_boolean())
            return fail(*node, key, "should be true or false");
        *out = *value;
    }

    void strings(const char *key, QStringList *out) {
        const toml::node *node = take(key);
        if (!node)
            return;
        const toml::array *array = node->as_array();
        if (!array)
            return fail(*node, key, "should be a list of strings");
        QStringList read;
        for (const toml::node &element : *array) {
            const auto value = element.value<std::string>();
            if (!value || !element.is_string())
                return fail(element, key, "should be a list of strings");
            read << text(*value);
        }
        *out = read;
    }

    const toml::table *table(const char *key) {
        const toml::node *node = take(key);
        if (!node)
            return nullptr;
        if (!node->is_table())
            fail(*node, key, "should be a table");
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
            fail(*node, key, "should be a list of tables");
            return found;
        }
        for (const toml::node &element : *array) {
            if (const toml::table *entry = element.as_table())
                found << entry;
            else
                fail(element, key, "should be a list of tables");
        }
        return found;
    }

    bool has(const char *key) const { return m_table.contains(key); }

    void fail(const toml::node &node, const QString &key, const QString &what) {
        *m_errors << QString("line %1: %2 %3").arg(node.source().begin.line).arg(path(key), what);
    }

    // Every key of the table as a string, for the tables whose keys are the
    // user's own (aliases, sources).
    QList<QPair<QString, const toml::node *>> entries() {
        QList<QPair<QString, const toml::node *>> all;
        for (auto &&[key, node] : m_table) {
            m_taken << text(key.str());
            all << qMakePair(text(key.str()), &node);
        }
        return all;
    }

    void done() {
        for (auto &&[key, node] : m_table)
            if (!m_taken.contains(text(key.str())))
                *m_errors << QString("line %1: %2 is not a setting").arg(node.source().begin.line).arg(path(text(key.str())));
    }

private:
    const toml::node *take(const char *key) {
        m_taken << QString::fromLatin1(key);
        return m_table.get(key);
    }
    QString path(const QString &key) const { return m_name.isEmpty() ? key : m_name + "." + key; }

    const toml::table &m_table;
    QString m_name;
    QStringList *m_errors;
    QSet<QString> m_taken;
};

QList<Config::Binding> readBindings(const QList<const toml::table *> &tables, const QString &name, QStringList *errors) {
    QList<Config::Binding> bindings;
    QSet<QString> keys;
    for (const toml::table *table : tables) {
        Section section(*table, name, errors);
        Config::Binding binding;
        section.string("key", &binding.key);
        section.string("label", &binding.label);
        section.string("item", &binding.item);
        section.string("action", &binding.action);
        section.string("url", &binding.url);
        section.string("command", &binding.command);
        section.string("text", &binding.text);
        section.string("search", &binding.search);
        binding.bindings = readBindings(section.tables("bindings"), name + ".bindings", errors);
        section.done();

        const int line = table->source().begin.line;
        // "?" stays free to ask what the keys are.
        if (binding.key.size() != 1 || binding.key == "?" || binding.key == " ")
            *errors << QString("line %1: %2.key should be one character other than ? or a space").arg(line).arg(name);
        else if (keys.contains(binding.key))
            *errors << QString("line %1: %2.key %3 is bound twice").arg(line).arg(name, binding.key);
        keys << binding.key;
        const int destinations = !binding.item.isEmpty() + !binding.url.isEmpty() + !binding.command.isEmpty()
                                 + !binding.text.isEmpty() + !binding.search.isEmpty() + binding.isGroup();
        if (destinations != 1)
            *errors << QString("line %1: %2 needs exactly one of item, url, command, text, search or bindings").arg(line).arg(name);
        if (!binding.action.isEmpty() && binding.item.isEmpty())
            *errors << QString("line %1: %2.action only goes with item").arg(line).arg(name);
        if (binding.label.isEmpty())
            binding.label = !binding.item.isEmpty() ? binding.item
                            : !binding.url.isEmpty() ? binding.url
                            : !binding.command.isEmpty() ? binding.command
                            : !binding.text.isEmpty() ? binding.text
                            : binding.search;
        bindings << binding;
    }
    return bindings;
}

Config::Binding leaf(const QString &key, const QString &label, const QString &command) {
    Config::Binding binding;
    binding.key = key;
    binding.label = label;
    binding.command = command;
    return binding;
}

Config::Binding place(const QString &key, const QString &label, const QString &item) {
    Config::Binding binding;
    binding.key = key;
    binding.label = label;
    binding.item = item;
    return binding;
}

} // namespace

QString Config::expand(const QString &path) {
    if (path == "~")
        return QDir::homePath();
    if (path.startsWith("~/"))
        return QDir::homePath() + path.mid(1);
    return path;
}

Config Config::defaults() {
    Config config;
    // A whole emoji set or a month of copies would drown the things looked
    // for by name, so these two are entered rather than searched.
    // Combo keys are mostly found by their keys; by name only on request.
    config.sources = {{"emoji", Browse}, {"clipboard", Browse}, {"combo", Browse}};
    config.folders = {{"~", 1},          {"~/Desktop", 2},  {"~/Documents", 3}, {"~/Downloads", 2},
                      {"~/Pictures", 2}, {"~/Music", 2},    {"~/Videos", 2}};
    config.ignore = {"node_modules", "vendor", "dist", "build", "target", "__pycache__"};
    config.links = {{"DuckDuckGo", "https://duckduckgo.com/?q={{input}}"},
                    {"Google", "https://www.google.com/search?q={{input}}"},
                    {"Wikipedia", "https://en.wikipedia.org/wiki/Special:Search?search={{input}}"},
                    {"YouTube", "https://www.youtube.com/results?search_query={{input}}"},
                    {"GitHub", "https://github.com/search?q={{input}}"},
                    {"Stack Overflow", "https://stackoverflow.com/search?q={{input}}"},
                    {"Arch Wiki", "https://wiki.archlinux.org/index.php?search={{input}}"},
                    // Asking an assistant is a search too: the question
                    // opens in a new chat, ready to send.
                    {"ChatGPT", "https://chatgpt.com/?q={{input}}"},
                    {"Claude", "https://claude.ai/new?q={{input}}"}};
    config.scriptDirectories = {"~/.config/bonito/scripts"};

    Binding omarchy;
    omarchy.key = "o";
    omarchy.label = "Omarchy";
    omarchy.bindings = {leaf("m", "Menu", "omarchy menu"), leaf("t", "Theme", "omarchy menu summon appearance.theme"),
                        leaf("s", "Screenshot", "omarchy screenshot"), leaf("l", "Lock", "omarchy-system-lock")};
    config.combo = {leaf("t", "Terminal", "omarchy-launch-terminal"), leaf("b", "Browser", "omarchy-launch-browser"),
                    leaf("f", "Files", "omarchy-launch-files"),       place("d", "Downloads", "file:~/Downloads"),
                    place("h", "Home", "file:~"),                     omarchy};
    return config;
}

Config Config::parse(const QByteArray &toml, QString *error) {
    Config config = defaults();
    QStringList errors;
    // An empty error is the only sign of a good file, whatever it held before.
    error->clear();
    toml::table root;
    try {
        root = toml::parse(std::string_view(toml.constData(), size_t(toml.size())));
    } catch (const toml::parse_error &problem) {
        *error = QString("line %1: %2").arg(problem.source().begin.line).arg(text(problem.description()));
        return config;
    }

    Section top(root, QString(), &errors);
    if (const toml::table *table = top.table("settings")) {
        Section settings(*table, "settings", &errors);
        settings.number("results_delay", &config.resultsDelay, 0, 10);
        settings.number("typing_timeout", &config.typingTimeout, 0, 10);
        settings.string("navigation", &config.navigation, {"arrows", "emacs", "vim"});
        settings.string("backspace", &config.backspace, {"clear", "delete"});
        settings.string("space", &config.space, {"normal", "text", "target"});
        settings.boolean("text_when_no_results", &config.textWhenNoResults);
        settings.boolean("exchange_rates", &config.exchangeRates);
        settings.whole("max_results", &config.maxResults, 5, 500);
        settings.done();
    }
    if (const toml::table *table = top.table("sources")) {
        Section sources(*table, "sources", &errors);
        static const QStringList known{"applications", "files", "omarchy",  "windows", "links",   "emoji",
                                       "clipboard",    "scripts", "items", "context", "commands", "themes", "layouts", "combo"};
        for (const auto &[name, node] : sources.entries()) {
            const auto value = node->value<std::string>();
            const QString reach = value ? text(*value) : QString();
            if (!known.contains(name))
                errors << QString("line %1: sources.%2 is not a source").arg(node->source().begin.line).arg(name);
            else if (reach == "search")
                config.sources[name] = Search;
            else if (reach == "browse")
                config.sources[name] = Browse;
            else if (reach == "off")
                config.sources[name] = Off;
            else
                sources.fail(*node, name, "should be one of search, browse, off");
        }
    }
    if (const toml::table *table = top.table("files")) {
        Section files(*table, "files", &errors);
        files.strings("ignore", &config.ignore);
        if (files.has("folders")) {
            // A list in the file is the whole list, not an addition to the defaults.
            config.folders.clear();
            for (const toml::table *entry : files.tables("folders")) {
                Section folder(*entry, "files.folders", &errors);
                Folder read;
                folder.string("path", &read.path);
                folder.whole("depth", &read.depth, 1, 8);
                folder.done();
                if (read.path.isEmpty())
                    errors << QString("line %1: files.folders needs a path").arg(entry->source().begin.line);
                config.folders << read;
            }
        }
        files.done();
    }
    if (top.has("links")) {
        config.links.clear();
        for (const toml::table *entry : top.tables("links")) {
            Section link(*entry, "links", &errors);
            Link read;
            link.string("name", &read.name);
            link.string("url", &read.url);
            link.done();
            if (read.name.isEmpty() || read.url.isEmpty())
                errors << QString("line %1: links needs a name and a url").arg(entry->source().begin.line);
            config.links << read;
        }
    }
    for (const toml::table *entry : top.tables("items")) {
        Section item(*entry, "items", &errors);
        Custom read;
        item.string("name", &read.name);
        item.string("value", &read.value);
        item.done();
        if (read.name.isEmpty() || read.value.isEmpty())
            errors << QString("line %1: items needs a name and a value").arg(entry->source().begin.line);
        config.items << read;
    }
    if (const toml::table *table = top.table("scripts")) {
        Section scripts(*table, "scripts", &errors);
        scripts.strings("directories", &config.scriptDirectories);
        scripts.done();
    }
    if (const toml::table *table = top.table("aliases")) {
        Section aliases(*table, "aliases", &errors);
        for (const auto &[name, node] : aliases.entries()) {
            const auto value = node->value<std::string>();
            if (value && node->is_string() && !value->empty())
                config.aliases[name.toLower()] = text(*value);
            else
                aliases.fail(*node, name, "should be the id of an item");
        }
    }
    if (top.has("combo"))
        config.combo = readBindings(top.tables("combo"), "combo", &errors);
    top.done();

    if (!errors.isEmpty())
        *error = errors.constFirst();
    return config;
}

ConfigStore::ConfigStore(const QString &path, QObject *parent)
    : QObject(parent),
      m_path(path.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/bonito/config.toml"
                            : path),
      m_config(Config::defaults()) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(100);
    connect(&m_debounce, &QTimer::timeout, this, &ConfigStore::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    reload();
}

void ConfigStore::reload() {
    QFile file(m_path);
    if (!file.exists()) {
        m_config = Config::defaults();
        m_error.clear();
    } else if (!file.open(QIODevice::ReadOnly)) {
        m_error = QString("%1: %2").arg(QFileInfo(m_path).fileName(), file.errorString());
    } else {
        QString error;
        const Config read = Config::parse(file.readAll(), &error);
        if (error.isEmpty()) {
            m_config = read;
            m_error.clear();
        } else {
            m_error = QString("%1: %2").arg(QFileInfo(m_path).fileName(), error);
        }
    }
    watch();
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
