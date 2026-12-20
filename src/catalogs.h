#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QThread>

#include "config.h"
#include "item.h"
#include "platform.h"

// Everything there is to find, source by source, kept ready so a keystroke
// only has to rank it. Slow sources are read off the GUI thread and announce
// themselves when they are in.
class Catalogs : public QObject {
    Q_OBJECT

public:
    // Where the sources read from. The tests point these at temp directories.
    struct Paths {
        QStringList dataDirectories; // each holds an applications/ folder
        QString hides;               // desktop ids Omarchy's own launcher leaves out
        QString menu;                // Omarchy's menu definition
        QString userMenu;            // the user's additions to it
        QString menuTranslations;    // holds <language>/menu.json
        QString emoji;
        QString clipboard;
        QString downloads;
        QStringList themes; // folders holding Omarchy's themes, the user's first
        QString themeName;  // names the theme in use
        QString workspaces; // Omarchy's workspace blocks, one per monitor
        QString rates;      // the exchange rates last fetched

        static Paths system();
    };

    explicit Catalogs(Platform *platform, const Paths &paths = Paths::system(), QObject *parent = nullptr);
    ~Catalogs() override;

    const Paths &paths() const { return m_paths; }
    void setConfig(const Config &config);
    void setLanguage(const QString &language);
    // Reads every source again.
    void rescan();
    // Reads again what changes between two openings of the launcher: the
    // open windows, the clipboard history, the scripts.
    void refresh();

    // What a search from the root looks through.
    const QList<Item> &searchable() const;
    QList<Item> items(const QString &source) const;
    // The sources that can be entered.
    QList<Item> catalogs() const;
    // What is inside a folder or a source.
    QList<Item> children(const Item &parent) const;
    // An item by its id; a "file:" id is answered from the disk, and text
    // and addresses need no source at all.
    Item find(const QString &id) const;
    // The most recently used window of an app, if it has one open.
    Item windowOf(const Item &app) const;
    Item lastDownload() const;

    // Asks the European Central Bank for its exchange rates when none are
    // kept from the last half day, for a currency conversion just typed.
    // `ratesChanged` says when the calculator has them.
    void wantRates();

signals:
    void changed();
    void ratesChanged();

private:
    void scanApplications();
    void scanFiles();
    void scanMenu();
    void scanWindows();
    void scanThemes();
    void markCurrentTheme();
    bool m_fetchingRates = false;
    qint64 m_ratesAsked = 0;
    void set(const QString &source, const QList<Item> &items);

    Platform *m_platform;
    Paths m_paths;
    Config m_config = Config::defaults();
    QString m_language = "en";
    QHash<QString, QList<Item>> m_items;
    mutable QList<Item> m_searchable;
    mutable bool m_stale = true;
    int m_fileScan = 0;
    int m_menuScan = 0;
    QStringList m_themeFolders;
    QList<QPointer<QThread>> m_threads;
};
