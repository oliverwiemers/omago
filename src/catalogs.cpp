#include "catalogs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>

#include "calc.h"
#include "sources.h"

namespace {

QByteArray read(const QString &path) {
    QFile file(path);
    return !path.isEmpty() && file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The order results of equal standing appear in, and the order the sources
// are listed in when browsing.
const QStringList sourceOrder{"applications", "omarchy", "commands", "context", "links",     "items", "scripts",
                              "combo",        "windows", "layouts",  "themes",  "files",     "clipboard", "emoji"};
const QStringList enterable{"applications", "omarchy", "windows",   "layouts", "themes", "links",
                            "scripts",      "combo",   "clipboard", "emoji"};

} // namespace

Catalogs::Paths Catalogs::Paths::system() {
    Paths paths;
    paths.dataDirectories = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    const QString omarchy = qEnvironmentVariable("OMARCHY_PATH", "/usr/share/omarchy");
    const QString home = QDir::homePath();
    paths.hides = omarchy + "/default/omarchy/launcher.hides";
    paths.menu = omarchy + "/default/omarchy/omarchy-menu.jsonc";
    paths.userMenu = home + "/.config/omarchy/extensions/omarchy-menu.jsonc";
    paths.menuTranslations = omarchy + "/default/i18n";
    paths.emoji = omarchy + "/shell/plugins/emojis/emojis.json";
    paths.clipboard = home + "/.local/state/omarchy/clipboard-history.json";
    paths.downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    paths.themes = {home + "/.config/omarchy/themes", omarchy + "/themes"};
    paths.themeName = home + "/.local/state/omarchy/current/theme.name";
    paths.workspaces = home + "/.local/state/omarchy/monitors/workspaces";
    paths.rates = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/bonito/rates.xml";
    return paths;
}

Catalogs::Catalogs(Platform *platform, const Paths &paths, QObject *parent)
    : QObject(parent), m_platform(platform), m_paths(paths) {}

Catalogs::~Catalogs() {
    // A file scan still under way reports back to this object, so it has to
    // finish before the object goes.
    for (const QPointer<QThread> &thread : m_threads)
        if (thread)
            thread->wait();
}

void Catalogs::setConfig(const Config &config) {
    m_config = config;
    rescan();
}

void Catalogs::wantRates() {
    if (!m_config.exchangeRates || m_fetchingRates || m_paths.rates.isEmpty())
        return;
    const QFileInfo kept(m_paths.rates);
    if (!Calc::hasRates() && kept.exists()) {
        QDate day;
        const QHash<QString, double> rates = Calc::readRates(read(m_paths.rates), &day);
        if (!rates.isEmpty()) {
            Calc::setRates(rates, day);
            emit ratesChanged();
        }
    }
    // The bank publishes once a working day, so half a day old is new
    // enough; and a failed try isn't repeated at every key.
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (Calc::hasRates() && kept.exists() && kept.lastModified().secsTo(QDateTime::currentDateTime()) < 12 * 3600)
        return;
    if (m_ratesAsked && now - m_ratesAsked < 10 * 60)
        return;
    m_ratesAsked = now;
    m_fetchingRates = true;
    m_platform->run("curl", {"-fsSL", "--max-time", "10", "https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"},
                    QByteArray(), [this](int exitCode, const QByteArray &output, const QByteArray &) {
        m_fetchingRates = false;
        QDate day;
        const QHash<QString, double> rates = Calc::readRates(output, &day);
        if (exitCode != 0 || rates.isEmpty())
            return;
        Calc::setRates(rates, day);
        QDir().mkpath(QFileInfo(m_paths.rates).absolutePath());
        QSaveFile file(m_paths.rates);
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly) && file.write(output) == output.size())
            file.commit();
        emit ratesChanged();
    });
}

void Catalogs::setLanguage(const QString &language) {
    if (language == m_language)
        return;
    m_language = language;
    rescan();
}

void Catalogs::set(const QString &source, const QList<Item> &items) {
    m_items[source] = items;
    m_stale = true;
}

void Catalogs::rescan() {
    scanApplications();
    set("links", Sources::links(m_config.links));
    set("items", Sources::custom(m_config.items));
    set("emoji", Sources::emoji(read(m_paths.emoji)));
    set("context", Sources::context());
    set("commands", Sources::commands());
    set("layouts", Sources::layouts());
    set("combo", Sources::combo(m_config.combo));
    scanMenu();
    scanFiles();
    scanThemes();
    refresh();
}

void Catalogs::refresh() {
    set("clipboard", Sources::clipboard(read(m_paths.clipboard)));
    set("scripts", Sources::scripts(m_config.scriptDirectories));
    // The theme may have changed since; the list of them rarely does.
    markCurrentTheme();
    scanWindows();
    emit changed();
}

void Catalogs::scanApplications() {
    // Bonito leaves itself out: picked from its own list it would only put
    // itself away and come straight back.
    QStringList hidden = Sources::hides(read(m_paths.hides));
    hidden << "bonito";
    set("applications", Sources::applications(m_paths.dataDirectories, hidden, m_language));
}

void Catalogs::scanFiles() {
    // Walking the folders can take a while on a slow disk, so it happens on
    // a thread of its own; only the newest walk's answer is kept.
    const int scan = ++m_fileScan;
    const QList<Config::Folder> folders = m_config.folders;
    const QStringList ignore = m_config.ignore;
    QThread *thread = QThread::create([this, scan, folders, ignore] {
        const QList<Item> found = Sources::files(folders, ignore);
        QMetaObject::invokeMethod(
            this,
            [this, scan, found] {
                if (scan != m_fileScan)
                    return;
                set("files", found);
                emit changed();
            },
            Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    m_threads.removeAll(QPointer<QThread>());
    m_threads << thread;
    thread->start();
}

void Catalogs::scanMenu() {
    QByteArray definition = read(m_paths.menu);
    const QJsonObject translations =
        QJsonDocument::fromJson(read(m_paths.menuTranslations + "/" + m_language + "/menu.json")).object();
    QList<Item> menu = Sources::omarchyMenu(definition, translations);
    // An entry of the user's with the id of one of Omarchy's takes its place,
    // as it does in Omarchy's own menu, so no id is ever there twice.
    for (const Item &own : Sources::omarchyMenu(read(m_paths.userMenu))) {
        const auto same = std::find_if(menu.begin(), menu.end(), [&](const Item &item) { return item.id == own.id; });
        if (same == menu.end())
            menu << own;
        else
            *same = own;
    }

    // Many entries only apply to some machines or states (Suspend where
    // suspend works, the toggle that would turn something on while it is
    // off). Those stay out until their conditions have been asked, all at
    // once, in one shell.
    QList<Item> unconditional;
    bool conditional = false;
    for (const Item &item : menu) {
        if (item.extra.value("when").toString().isEmpty())
            unconditional << item;
        else
            conditional = true;
    }
    set("omarchy", unconditional);
    if (!conditional)
        return;
    const int scan = ++m_menuScan;
    m_platform->run("bash", {}, Sources::menuConditions(menu),
                    [this, scan, menu](int, const QByteArray &output, const QByteArray &) {
                        if (scan != m_menuScan)
                            return;
                        QSet<QString> holding;
                        for (const QByteArray &line : output.split('\n'))
                            holding << QString::fromUtf8(line).trimmed();
                        QList<Item> applicable;
                        for (const Item &item : menu)
                            if (item.extra.value("when").toString().isEmpty() || holding.contains(item.id))
                                applicable << item;
                        set("omarchy", applicable);
                        emit changed();
                    });
}

void Catalogs::scanThemes() {
    // Omarchy's own list leaves out the themes made for other hardware.
    m_platform->run("omarchy", {"theme", "list", "--folders"}, QByteArray(),
                    [this](int exitCode, const QByteArray &output, const QByteArray &) {
                        m_themeFolders = exitCode == 0 ? QString::fromUtf8(output).split('\n', Qt::SkipEmptyParts) : QStringList();
                        markCurrentTheme();
                        emit changed();
                    });
}

void Catalogs::markCurrentTheme() {
    const QString current = QString::fromUtf8(read(m_paths.themeName)).trimmed();
    set("themes", Sources::themes(m_themeFolders, m_paths.themes, current));
}

void Catalogs::scanWindows() {
    m_platform->run("hyprctl", {"clients", "-j"}, QByteArray(), [this](int exitCode, const QByteArray &output, const QByteArray &) {
        QList<Item> windows = exitCode == 0 ? Sources::windows(output) : QList<Item>();
        // A window shows the icon of the app it belongs to.
        for (Item &window : windows) {
            const QString name = window.extra.value("class").toString();
            // A window that names no class belongs to no app here: most apps
            // name no window class either, and one blank would match the other.
            if (name.isEmpty())
                continue;
            for (const Item &app : m_items.value("applications")) {
                if (name.compare(app.extra.value("class").toString(), Qt::CaseInsensitive) == 0
                    || name.compare(app.value, Qt::CaseInsensitive) == 0
                    || name.compare(app.extra.value("program").toString(), Qt::CaseInsensitive) == 0) {
                    if (!app.icon.isEmpty())
                        window.icon = app.icon;
                    break;
                }
            }
        }
        set("windows", windows);
        emit changed();
    });
}

const QList<Item> &Catalogs::searchable() const {
    if (m_stale) {
        m_searchable.clear();
        for (const QString &source : sourceOrder)
            if (m_config.reach(source) == Config::Search)
                m_searchable += m_items.value(source);
        m_searchable += catalogs();
        m_stale = false;
    }
    return m_searchable;
}

QList<Item> Catalogs::items(const QString &source) const { return m_items.value(source); }

QList<Item> Catalogs::catalogs() const {
    QList<Item> entries;
    for (const QString &source : enterable) {
        // Without Omarchy's theme command there are no themes to step into,
        // nor keys without Combo keys, and an empty source is a dead end.
        if ((source == "themes" || source == "combo") && m_items.value(source).isEmpty())
            continue;
        if (m_config.reach(source) != Config::Off)
            entries << Sources::catalog(source);
    }
    return entries;
}

QList<Item> Catalogs::children(const Item &parent) const {
    if (parent.kind == Item::Folder)
        return Sources::folder(parent.value);
    if (parent.kind == Item::Catalog)
        return m_items.value(parent.value);
    return {};
}

Item Catalogs::find(const QString &id) const {
    if (id.startsWith("file:"))
        return Sources::path(id.mid(5));
    if (id.startsWith("text:"))
        return Item::text(id.mid(5));
    if (id.startsWith("url:")) {
        Item item;
        item.kind = Item::Url;
        item.id = id;
        item.value = id.mid(4);
        item.title = item.value;
        item.icon = "glyph:link";
        return item;
    }
    if (id.startsWith("catalog:"))
        return m_config.reach(id.mid(8)) == Config::Off ? Item() : Sources::catalog(id.mid(8));
    for (auto source = m_items.begin(); source != m_items.end(); ++source) {
        if (m_config.reach(source.key()) == Config::Off)
            continue;
        for (const Item &item : source.value())
            if (item.id == id)
                return item;
    }
    return {};
}

Item Catalogs::windowOf(const Item &app) const {
    const QStringList names{app.extra.value("class").toString(), app.value, app.value.section('.', -1),
                            app.extra.value("program").toString()};
    for (const Item &window : m_items.value("windows")) {
        for (const QString &name : names) {
            if (name.isEmpty())
                continue;
            if (name.compare(window.extra.value("class").toString(), Qt::CaseInsensitive) == 0
                || name.compare(window.extra.value("initialClass").toString(), Qt::CaseInsensitive) == 0)
                return window;
        }
    }
    return {};
}

Item Catalogs::lastDownload() const {
    // To QDir no path at all is the folder Bonito was started in.
    if (m_paths.downloads.isEmpty())
        return {};
    const QFileInfoList newest = QDir(m_paths.downloads).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    return newest.isEmpty() ? Item() : Sources::path(newest.constFirst().absoluteFilePath());
}
