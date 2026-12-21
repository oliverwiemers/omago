#include "omarchymenu.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>

#include "platform.h"

namespace {

const QRegularExpression &guardId() {
    static const QRegularExpression pattern("^[A-Za-z0-9._-]+$");
    return pattern;
}

// JSON keeps an object's keys in the order they are written, and so does
// JavaScript, which omacast and Omarchy rely on for the order of the menu.
// QJsonObject sorts them, so the order is read off the text: the keys of
// the outer object, or of its "items" object when it has one.
class KeyScanner {
public:
    explicit KeyScanner(const QString &text) : m_text(text) {}

    // The keys of the object at the top, and of the object under `key` in it.
    bool scan(const QString &key, QStringList *outer, QStringList *inner) {
        skipSpace();
        return object(0, key, outer, inner);
    }

private:
    bool object(int depth, const QString &key, QStringList *outer, QStringList *inner) {
        if (!take('{'))
            return false;
        skipSpace();
        if (take('}'))
            return true;
        while (true) {
            skipSpace();
            QString name;
            if (!string(&name))
                return false;
            skipSpace();
            if (!take(':'))
                return false;
            skipSpace();
            if (outer)
                outer->append(name);
            if (depth == 0 && name == key && peek() == '{') {
                if (!object(1, key, inner, nullptr))
                    return false;
            } else if (!value()) {
                return false;
            }
            skipSpace();
            if (take('}'))
                return true;
            if (!take(','))
                return false;
        }
    }

    bool value() {
        const QChar c = peek();
        if (c == '"')
            return string(nullptr);
        if (c == '{' || c == '[') {
            // Skipped as a whole, strings and all.
            int depth = 0;
            while (m_at < m_text.size()) {
                const QChar d = peek();
                if (d == '"') {
                    if (!string(nullptr))
                        return false;
                    continue;
                }
                ++m_at;
                if (d == '{' || d == '[')
                    ++depth;
                else if ((d == '}' || d == ']') && --depth == 0)
                    return true;
            }
            return false;
        }
        while (m_at < m_text.size() && !QStringLiteral(",}] \t\r\n").contains(m_text[m_at]))
            ++m_at;
        return true;
    }

    bool string(QString *out) {
        if (!take('"'))
            return false;
        QString text;
        while (m_at < m_text.size()) {
            const QChar c = m_text[m_at++];
            if (c == '"') {
                if (out)
                    *out = QJsonDocument::fromJson(("[\"" + text + "\"]").toUtf8()).array().at(0).toString();
                return true;
            }
            text += c;
            if (c == '\\' && m_at < m_text.size())
                text += m_text[m_at++];
        }
        return false;
    }

    void skipSpace() {
        while (m_at < m_text.size() && m_text[m_at].isSpace())
            ++m_at;
    }
    QChar peek() const { return m_at < m_text.size() ? m_text[m_at] : QChar(); }
    bool take(QChar c) {
        if (peek() != c)
            return false;
        ++m_at;
        return true;
    }

    const QString &m_text;
    qsizetype m_at = 0;
};

QString kindOf(const OmarchyMenu::Item &item) {
    return !item.action.isEmpty() ? QStringLiteral("action")
           : !item.target.isEmpty() ? QStringLiteral("link")
                                    : QStringLiteral("menu");
}

QString guardLine(const QString &id, const QString &tag, const QString &expression) {
    return "if { " + expression + "\n} >/dev/null 2>&1; then echo '" + id + ":" + tag + ":1'; else echo '" + id + ":"
           + tag + ":0'; fi\n";
}

constexpr int GuardGroups = 8;

QString kernelAction(const QString &value) { return "omarchy-kernel set " + OmarchyMenu::shellQuote(value); }
QString fontAction(const QString &value) { return "omarchy-font-set " + OmarchyMenu::shellQuote(value); }
QString powerAction(const QString &value) {
    return "omarchy-powerprofiles-set autodetect " + OmarchyMenu::shellQuote(value);
}

const QHash<QString, OmarchyMenu::Provider> &providers() {
    static const QHash<QString, OmarchyMenu::Provider> all{
        {"kernels",
         {"current=$(omarchy-kernel get 2>/dev/null); omarchy-kernel list 2>/dev/null | while read -r k; do [[ -z $k ]] "
          "&& continue; printf '%s\\t%s\\t%s\\n' \"$k\" \"$k\" \"$current\"; done",
          QStringLiteral(u"\uf17c"), kernelAction}},
        {"fonts",
         {"current=$(omarchy-font-current 2>/dev/null); omarchy-font-list 2>/dev/null | while read -r f; do [[ -z $f ]] "
          "&& continue; printf '%s\\t%s\\t%s\\n' \"$f\" \"$f\" \"$current\"; done",
          QStringLiteral(u"\uf031"), fontAction}},
        {"power-profiles",
         {"current=$(powerprofilesctl get 2>/dev/null); omarchy-powerprofiles-list 2>/dev/null | while read -r p; do "
          "[[ -z $p ]] && continue; printf '%s\\t%s\\t%s\\n' \"$p\" \"$p\" \"$current\"; done",
          QString::fromUcs4(U"\U000f040b"), powerAction}},
    };
    return all;
}

} // namespace

QString OmarchyMenu::stripJsonc(const QString &raw) {
    static const QRegularExpression comments("^\\s*//[^\\n]*(\\n|$)", QRegularExpression::MultilineOption);
    static const QRegularExpression trailing(",(\\s*[}\\]])");
    return QString(raw).remove(comments).replace(trailing, "\\1");
}

QString OmarchyMenu::parentOf(const QString &id) {
    const qsizetype dot = id.lastIndexOf('.');
    return dot < 0 ? QStringLiteral("root") : id.left(dot);
}

OmarchyMenu::Item OmarchyMenu::normalizeItem(const QString &id, const QJsonObject &raw) {
    auto text = [&](const char *key) {
        const QJsonValue value = raw.value(QLatin1String(key));
        if (value.isString())
            return value.toString();
        if (value.isDouble())
            return QString::number(value.toDouble());
        if (value.isBool())
            return value.toBool() ? QStringLiteral("true") : QString();
        return QString();
    };
    Item item;
    item.id = id;
    item.parent = raw.value("parent").isString() ? raw.value("parent").toString() : parentOf(id);
    item.icon = text("icon");
    item.iconFont = text("iconFont");
    item.label = text("label").isEmpty() ? id : text("label");
    item.title = text("title");
    item.description = text("description");
    item.action = text("action");
    item.target = text("target");
    item.provider = text("provider");
    const QJsonValue aliases = raw.value("aliases");
    if (aliases.isArray()) {
        for (const QJsonValue &alias : aliases.toArray())
            if (alias.isString() && !alias.toString().isEmpty())
                item.aliases << alias.toString();
    } else if (aliases.isString() && !aliases.toString().isEmpty()) {
        item.aliases << aliases.toString();
    }
    const QJsonValue terms = raw.value("searchTerms");
    for (const QJsonValue &term : terms.toArray())
        if (term.isString() && !term.toString().isEmpty())
            item.searchTerms << term.toString();
    item.when = text("when");
    item.checked = text("checked");
    item.disabled = text("disabled");
    item.kind = kindOf(item);
    return item;
}

OmarchyMenu::Parsed OmarchyMenu::parse(const QByteArray &raw) {
    const QString stripped = stripJsonc(QString::fromUtf8(raw));
    if (stripped.trimmed().isEmpty())
        return {};
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(stripped.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError)
        return {{}, error.errorString() + QStringLiteral(" at offset %1").arg(error.offset)};
    if (!document.isObject())
        return {{}, QStringLiteral("menu is not an object")};
    QStringList outer, inner;
    KeyScanner(stripped).scan(QStringLiteral("items"), &outer, &inner);
    const QJsonObject top = document.object();
    const bool nested = top.value("items").isObject();
    const QJsonObject source = nested ? top.value("items").toObject() : top;
    QStringList order = nested ? inner : outer;
    // Whatever the scan missed keeps the sorted order at the end.
    for (const QString &key : source.keys())
        if (!order.contains(key))
            order << key;
    order.removeDuplicates();
    Parsed parsed;
    for (const QString &id : order) {
        const QJsonValue entry = source.value(id);
        if (!entry.isObject() || id == "root")
            continue;
        parsed.items << normalizeItem(id, entry.toObject());
    }
    return parsed;
}

OmarchyMenu::Tree OmarchyMenu::buildTree(const QList<Item> &defaults, const QList<Item> &user) {
    Tree tree;
    for (const QList<Item> *source : {&defaults, &user}) {
        for (const Item &entry : *source) {
            auto prior = tree.items.find(entry.id);
            if (prior == tree.items.end()) {
                tree.order << entry.id;
                tree.items.insert(entry.id, entry);
                continue;
            }
            // Only what the user's entry sets replaces the built-in field.
            Item &merged = *prior;
            const Item blank = normalizeItem(entry.id, {});
            auto take = [](QString &field, const QString &value, const QString &none) {
                if (value != none)
                    field = value;
            };
            take(merged.parent, entry.parent, blank.parent);
            take(merged.icon, entry.icon, blank.icon);
            take(merged.iconFont, entry.iconFont, blank.iconFont);
            take(merged.label, entry.label, blank.label);
            take(merged.title, entry.title, blank.title);
            take(merged.description, entry.description, blank.description);
            take(merged.action, entry.action, blank.action);
            take(merged.target, entry.target, blank.target);
            take(merged.provider, entry.provider, blank.provider);
            take(merged.when, entry.when, blank.when);
            take(merged.checked, entry.checked, blank.checked);
            take(merged.disabled, entry.disabled, blank.disabled);
            if (!entry.aliases.isEmpty())
                merged.aliases = entry.aliases;
            if (!entry.searchTerms.isEmpty())
                merged.searchTerms = entry.searchTerms;
            merged.kind = kindOf(merged);
        }
    }
    tree.children.insert(QStringLiteral("root"), {});
    for (int i = 0; i < tree.order.size(); ++i) {
        Item &item = tree.items[tree.order[i]];
        item.order = i;
        const QString parent = tree.items.contains(item.parent) || item.parent == "root" ? item.parent
                                                                                         : QStringLiteral("root");
        tree.children[parent] << item.id;
    }
    return tree;
}

QStringList OmarchyMenu::breadcrumb(const Tree &tree, const QString &id) {
    QStringList labels;
    QSet<QString> seen;
    QString parent = tree.items.contains(id) ? tree.items.value(id).parent : QStringLiteral("root");
    while (!parent.isEmpty() && parent != "root" && tree.items.contains(parent) && !seen.contains(parent)) {
        seen << parent;
        const Item &item = tree.items[parent];
        labels.prepend(item.label);
        parent = item.parent;
    }
    return labels;
}

bool OmarchyMenu::isVisible(const Tree &tree, const Guards &guards, const QString &id) {
    QSet<QString> seen;
    QString current = id;
    while (!current.isEmpty() && current != "root" && tree.items.contains(current) && !seen.contains(current)) {
        seen << current;
        if (guards.when.value(current, true) == false)
            return false;
        current = tree.items[current].parent;
    }
    return true;
}

QString OmarchyMenu::guardScript(const Tree &tree) {
    QStringList lines;
    for (const QString &id : tree.order) {
        const Item &item = tree.items[id];
        if (!guardId().match(item.id).hasMatch())
            continue;
        if (!item.when.isEmpty())
            lines << guardLine(item.id, "w", item.when);
        if (!item.checked.isEmpty())
            lines << guardLine(item.id, "c", item.checked);
        if (!item.disabled.isEmpty())
            lines << guardLine(item.id, "d", item.disabled);
    }
    if (lines.isEmpty())
        return {};
    QStringList groups;
    for (int j = 0; j < lines.size(); ++j) {
        if (j < GuardGroups)
            groups << QString();
        groups[j % GuardGroups] += lines[j];
    }
    QString script;
    for (const QString &group : groups)
        script += "{\n" + group + "} &\n";
    return script + "wait\n";
}

QStringList OmarchyMenu::guardKeys(const Tree &tree) {
    QStringList keys;
    for (const QString &id : tree.order) {
        const Item &item = tree.items[id];
        if (!guardId().match(item.id).hasMatch())
            continue;
        if (!item.when.isEmpty())
            keys << id + ":w";
        if (!item.checked.isEmpty())
            keys << id + ":c";
        if (!item.disabled.isEmpty())
            keys << id + ":d";
    }
    return keys;
}

OmarchyMenu::Guards OmarchyMenu::parseGuardOutput(const QString &text) {
    static const QRegularExpression line("^([A-Za-z0-9._-]+):([wcd]):([01])$");
    Guards out;
    for (const QString &raw : text.split('\n')) {
        const QRegularExpressionMatch m = line.match(raw.trimmed());
        if (!m.hasMatch())
            continue;
        const QString tag = m.captured(2);
        QHash<QString, bool> &bucket = tag == "w" ? out.when : tag == "c" ? out.checked : out.disabled;
        bucket.insert(m.captured(1), m.captured(3) == "1");
    }
    return out;
}

bool OmarchyMenu::guardsComplete(const QString &text, const QStringList &expected) {
    static const QRegularExpression line("^([A-Za-z0-9._-]+:[wcd]):[01]$");
    QSet<QString> received;
    for (const QString &raw : text.split('\n')) {
        const QRegularExpressionMatch m = line.match(raw.trimmed());
        if (m.hasMatch())
            received << m.captured(1);
    }
    for (const QString &key : expected)
        if (!received.contains(key))
            return false;
    return true;
}

QString OmarchyMenu::shellQuote(const QString &value) { return "'" + QString(value).replace("'", "'\\''") + "'"; }

const OmarchyMenu::Provider *OmarchyMenu::provider(const QString &name) {
    const auto &all = providers();
    const auto found = all.constFind(name);
    return found == all.constEnd() ? nullptr : &*found;
}

QStringList OmarchyMenu::providerNames() {
    QStringList names = providers().keys();
    names.sort();
    return names;
}

QString OmarchyMenu::slugify(const QString &value) {
    static const QRegularExpression other("[^a-z0-9]+");
    static const QRegularExpression ends("^-+|-+$");
    const QString slug = value.toLower().replace(other, "-").remove(ends);
    return slug.isEmpty() ? QStringLiteral("item") : slug;
}

QList<OmarchyMenu::Item> OmarchyMenu::providerItems(const QString &menuId, const QString &providerName,
                                                    const QString &output) {
    const Provider *spec = provider(providerName);
    if (!spec)
        return {};
    QList<Item> rows;
    QSet<QString> taken;
    for (QString line : output.split('\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        if (line.trimmed().isEmpty())
            continue;
        const QStringList parts = line.split('\t');
        const QString label = parts.value(0);
        const QString value = parts.value(1).isEmpty() ? label : parts.value(1);
        const QString current = parts.value(2);
        if (label.isEmpty())
            continue;
        QString id = menuId + "." + slugify(value);
        while (taken.contains(id))
            id += "-";
        taken << id;
        Item item = normalizeItem(id, QJsonObject{{"icon", spec->icon}, {"label", label}, {"action", spec->actionFor(value)}});
        item.parent = menuId;
        item.isCurrent = value == current;
        rows << item;
    }
    return rows;
}

std::optional<OmarchyMenu::Summon> OmarchyMenu::summonAction(const QString &action) {
    static const QRegularExpression pattern("^omarchy-shell shell summon ([A-Za-z0-9._-]+)(?: '([^']*)')?$");
    const QRegularExpressionMatch m = pattern.match(action.trimmed());
    if (!m.hasMatch())
        return std::nullopt;
    return Summon{m.captured(1), m.captured(2).isEmpty() ? QStringLiteral("{}") : m.captured(2)};
}

QList<OmarchyMenu::Item> OmarchyMenu::applyTranslations(const QList<Item> &items, const QJsonObject &catalog) {
    QList<Item> out;
    out.reserve(items.size());
    for (const Item &entry : items) {
        const QJsonObject translated = catalog.value(entry.id).toObject();
        if (translated.isEmpty()) {
            out << entry;
            continue;
        }
        Item next = entry;
        const QString label = translated.value("label").toString();
        if (!label.isEmpty()) {
            if (label != entry.label && !entry.label.isEmpty() && !next.searchTerms.contains(entry.label))
                next.searchTerms << entry.label;
            next.label = label;
        }
        if (const QString title = translated.value("title").toString(); !title.isEmpty())
            next.title = title;
        if (const QString description = translated.value("description").toString(); !description.isEmpty())
            next.description = description;
        out << next;
    }
    return out;
}

QString OmarchyMenu::omarchyGuardScript(const QString &menuModelFile, const Tree &tree) {
    QFile file(menuModelFile);
    if (menuModelFile.isEmpty() || !file.open(QIODevice::ReadOnly))
        return {};
    QJSEngine engine;
    if (engine.evaluate(QString::fromUtf8(file.readAll()), menuModelFile).isError())
        return {};
    QJSValue compile = engine.globalObject().property("guardScript");
    if (!compile.isCallable())
        return {};
    QJSValue items = engine.newObject();
    for (const QString &id : tree.order) {
        const Item &item = tree.items[id];
        if (!guardId().match(id).hasMatch())
            continue;
        QJSValue entry = engine.newObject();
        entry.setProperty("id", id);
        entry.setProperty("when", item.when);
        entry.setProperty("checked", item.checked);
        entry.setProperty("disabled", item.disabled);
        items.setProperty(id, entry);
    }
    const QJSValue script = compile.call({items});
    if (script.isError() || !script.isString())
        return {};
    return script.toString();
}

MenuSource::MenuSource(const Files &files, Platform *platform, QObject *parent)
    : QObject(parent), m_files(files), m_platform(platform) {
    // An update or an editor's save replaces the file in more than one step.
    m_settle.setSingleShot(true);
    m_settle.setInterval(250);
    connect(&m_settle, &QTimer::timeout, this, &MenuSource::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle, qOverload<>(&QTimer::start));
    reload();
}

MenuSource::Files MenuSource::standardFiles() {
    const QString omarchy = qEnvironmentVariable("OMARCHY_PATH", "/usr/share/omarchy");
    const QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    const QString config = QDir::isAbsolutePath(configHome) ? configHome : QDir::homePath() + "/.config";
    return {omarchy + "/default/omarchy/omarchy-menu.jsonc", config + "/omarchy/extensions/omarchy-menu.jsonc",
            omarchy + "/default/i18n", omarchy + "/shell/plugins/menu/MenuModel.js"};
}

void MenuSource::setLanguage(const QString &language) {
    const QString code = language.isEmpty() ? QStringLiteral("en") : language;
    if (code == m_language)
        return;
    m_language = code;
    reload();
}

void MenuSource::reload() {
    QString problem;
    // A file read in the middle of a write doesn't parse, or the shipped
    // menu reads as empty, and then the rows read before stay (Omarchy's
    // keepMenuRows).
    QFile defaults(m_files.defaults);
    if (!defaults.open(QIODevice::ReadOnly)) {
        problem = tr("Omarchy's menu isn't at %1").arg(m_files.defaults);
        m_defaults.clear();
    } else {
        const OmarchyMenu::Parsed parsed = OmarchyMenu::parse(defaults.readAll());
        if (!parsed.error.isEmpty())
            problem = tr("Omarchy's menu can't be read: %1").arg(parsed.error);
        if (parsed.error.isEmpty() && !parsed.items.isEmpty())
            m_defaults = parsed.items;
    }
    QFile user(m_files.user);
    if (!user.open(QIODevice::ReadOnly)) {
        m_user.clear();
    } else {
        const OmarchyMenu::Parsed parsed = OmarchyMenu::parse(user.readAll());
        if (parsed.error.isEmpty())
            m_user = parsed.items;
        else
            problem = tr("%1 can't be read: %2").arg(QFileInfo(m_files.user).fileName(), parsed.error);
    }
    QFile catalog(m_files.catalogs + "/" + m_language + "/menu.json");
    m_catalog = catalog.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(catalog.readAll()).object() : QJsonObject();
    if (problem != m_problem) {
        m_problem = problem;
        if (!problem.isEmpty())
            qWarning("omago: %s", qPrintable(problem));
    }
    watch();
    rebuild();
}

void MenuSource::rebuild() {
    m_tree = OmarchyMenu::buildTree(OmarchyMenu::applyTranslations(m_defaults, m_catalog), m_user);
    ++m_treeRevision;
    emit changed();
    refresh();
}

void MenuSource::refresh() {
    if (!m_platform)
        return;
    QPointer<MenuSource> self(this);
    if (!m_guardsRunning) {
        if (m_scriptRevision != m_treeRevision) {
            m_script = OmarchyMenu::omarchyGuardScript(m_files.menuModel, m_tree);
            if (m_script.isEmpty())
                m_script = OmarchyMenu::guardScript(m_tree);
            m_expected = OmarchyMenu::guardKeys(m_tree);
            m_scriptRevision = m_treeRevision;
        }
        if (!m_script.isEmpty()) {
            m_guardsRunning = true;
            const int asked = m_treeRevision;
            const QStringList expected = m_expected;
            m_platform->run("bash", {"-lc", m_script}, {}, [self, asked, expected](int code, const QByteArray &out, const QByteArray &) {
                if (self)
                    self->finishGuards(asked, expected, code, out);
            });
        }
    }
    if (m_providersRunning == 0) {
        QStringList menus;
        for (const QString &id : m_tree.order)
            if (OmarchyMenu::provider(m_tree.items[id].provider))
                menus << id;
        m_pendingRows.clear();
        m_providersRunning = int(menus.size());
        for (const QString &menuId : menus) {
            const QString name = m_tree.items[menuId].provider;
            m_platform->run("bash", {"-lc", OmarchyMenu::provider(name)->script}, {},
                            [self, menuId, name](int, const QByteArray &out, const QByteArray &) {
                                if (!self)
                                    return;
                                self->m_pendingRows.insert(menuId, OmarchyMenu::providerItems(menuId, name, QString::fromUtf8(out)));
                                if (--self->m_providersRunning == 0) {
                                    self->m_providerRows = self->m_pendingRows;
                                    emit self->changed();
                                }
                            });
        }
    }
}

void MenuSource::finishGuards(int askedRevision, const QStringList &expected, int exitCode, const QByteArray &output) {
    m_guardsRunning = false;
    if (askedRevision != m_treeRevision) {
        refresh();
        return;
    }
    const QString text = QString::fromUtf8(output);
    if (exitCode != 0) {
        qWarning("omago: the Omarchy menu's guards failed (exit %d); keeping the previous answers", exitCode);
        return;
    }
    if (!OmarchyMenu::guardsComplete(text, expected)) {
        qWarning("omago: the Omarchy menu's guards answered only in part; keeping the previous answers");
        return;
    }
    m_guards = OmarchyMenu::parseGuardOutput(text);
    emit changed();
}

void MenuSource::watch() {
    QStringList paths;
    const QString catalog = m_files.catalogs + "/" + m_language + "/menu.json";
    for (const QString &file : {m_files.defaults, m_files.user, catalog}) {
        if (QFileInfo::exists(file))
            paths << file;
        // A file replaced by a rename is seen through its folder.
        QString folder = QFileInfo(file).absolutePath();
        while (!QFileInfo(folder).isDir() && folder != "/")
            folder = QFileInfo(folder).absolutePath();
        if (folder != "/")
            paths << folder;
    }
    paths.removeDuplicates();
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    for (const QString &path : watched)
        if (!paths.contains(path))
            m_watcher.removePath(path);
    for (const QString &path : paths)
        if (!watched.contains(path))
            m_watcher.addPath(path);
}
