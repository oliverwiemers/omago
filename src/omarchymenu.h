#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <optional>

class Platform;

// Omarchy's menu (default/omarchy/omarchy-menu.jsonc plus the user's
// ~/.config/omarchy/extensions/omarchy-menu.jsonc) as a tree, with its
// guards and providers. A port of omacast's core/OmarchyMenu.js (MIT, (c)
// 2026 typecraft and omacast contributors), with translations applied the
// way Omarchy's own MenuModel.js does.
namespace OmarchyMenu {

struct Item {
    QString id;
    QString parent;
    QString kind; // action, link or menu
    QString icon;
    QString iconFont;
    QString label;
    QString title;
    QString description;
    QString action;
    QString target;
    QString provider;
    QStringList aliases;
    // The English label of a translated item, so English still finds it.
    QStringList searchTerms;
    QString when;
    QString checked;
    QString disabled;
    int order = 0;
    // A provider's row for the value that is in use now.
    bool isCurrent = false;
};

struct Parsed {
    QList<Item> items;
    QString error;
};

// Comment lines and trailing commas out, as both omacast and Omarchy do.
QString stripJsonc(const QString &raw);
QString parentOf(const QString &id);
Item normalizeItem(const QString &id, const QJsonObject &raw);
// The items in the order the file lists them.
Parsed parse(const QByteArray &raw);

struct Tree {
    QHash<QString, Item> items;
    QStringList order;
    QHash<QString, QStringList> children; // by parent id; the top level is "root"
};

// The user's items override the fields they set on built-in ones and append
// new ids.
Tree buildTree(const QList<Item> &defaults, const QList<Item> &user);
QStringList breadcrumb(const Tree &tree, const QString &id);

struct Guards {
    QHash<QString, bool> when;
    QHash<QString, bool> checked;
    QHash<QString, bool> disabled;
};

bool isVisible(const Tree &tree, const Guards &guards, const QString &id);
// One bash script for every guard, in 8 groups run side by side, printing
// "<id>:<w|c|d>:<0|1>" per guard.
QString guardScript(const Tree &tree);
// What a complete run of the guards prints a line for: "<id>:<w|c|d>".
QStringList guardKeys(const Tree &tree);
Guards parseGuardOutput(const QString &text);
// Whether `text` answers every one of `expected`.
bool guardsComplete(const QString &text, const QStringList &expected);

QString shellQuote(const QString &value);

// The submenus Omago fills itself; any other provider opens in Omarchy's menu.
struct Provider {
    QString script;
    QString icon;
    QString (*actionFor)(const QString &value);
};
const Provider *provider(const QString &name);
QStringList providerNames();
QString slugify(const QString &value);
// A provider's output ("label\tvalue\tcurrent" per line) as action rows.
QList<Item> providerItems(const QString &menuId, const QString &providerName, const QString &output);

struct Summon {
    QString id;
    QString payload;
};
// An action that only summons an Omarchy shell plugin.
std::optional<Summon> summonAction(const QString &action);

// Labels, titles and descriptions from Omarchy's default/i18n/<lang>/menu.json.
QList<Item> applyTranslations(const QList<Item> &items, const QJsonObject &catalog);

// Omarchy's own guard compiler (shell/plugins/menu/MenuModel.js), whose
// script answers package and command checks from one cached snapshot and is
// several times faster than one process per guard. Empty when the file is
// missing or its guardScript fails, and then the port above stands in.
QString omarchyGuardScript(const QString &menuModelFile, const Tree &tree);

} // namespace OmarchyMenu

// The menu, live: both files and the translations are read again when they
// change, and the guards and providers run again on every refresh (when the
// window shows). A result is published only when it is complete, so a guard
// run that fails half way keeps the previous answers.
class MenuSource : public QObject {
    Q_OBJECT

public:
    struct Files {
        QString defaults;  // default/omarchy/omarchy-menu.jsonc
        QString user;      // ~/.config/omarchy/extensions/omarchy-menu.jsonc
        QString catalogs;  // default/i18n, with <lang>/menu.json in it
        QString menuModel; // shell/plugins/menu/MenuModel.js
    };

    MenuSource(const Files &files, Platform *platform, QObject *parent = nullptr);

    // Where Omarchy keeps them: $OMARCHY_PATH (/usr/share/omarchy) and the
    // user's config folder.
    static Files standardFiles();

    const OmarchyMenu::Tree &tree() const { return m_tree; }
    const OmarchyMenu::Guards &guards() const { return m_guards; }
    const QHash<QString, QList<OmarchyMenu::Item>> &providerRows() const { return m_providerRows; }
    // Why the menu can't be read, or empty.
    QString problem() const { return m_problem; }
    bool refreshing() const { return m_guardsRunning || m_providersRunning > 0; }

    void setLanguage(const QString &language);
    void reload();
    // Runs the guards and providers again.
    void refresh();

signals:
    void changed();

private:
    void rebuild();
    void watch();
    void finishGuards(int askedRevision, const QStringList &expected, int exitCode, const QByteArray &output);

    Files m_files;
    Platform *m_platform;
    QString m_language = QStringLiteral("en");
    QList<OmarchyMenu::Item> m_defaults;
    QList<OmarchyMenu::Item> m_user;
    QJsonObject m_catalog;
    OmarchyMenu::Tree m_tree;
    int m_treeRevision = 0;
    // The guard script for the tree of that revision, compiled once.
    QString m_script;
    QStringList m_expected;
    int m_scriptRevision = -1;
    OmarchyMenu::Guards m_guards;
    QHash<QString, QList<OmarchyMenu::Item>> m_providerRows;
    QHash<QString, QList<OmarchyMenu::Item>> m_pendingRows;
    bool m_guardsRunning = false;
    int m_providersRunning = 0;
    QString m_problem;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
};
