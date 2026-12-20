#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

// What ~/.config/bonito/config.toml can say. The file is sparse: it holds only
// what differs from these defaults, and Bonito never writes to it.
struct Config {
    struct Folder {
        QString path;
        int depth = 1;
    };
    struct Link {
        QString name;
        QString url; // with {{input}} where the text goes
    };
    struct Custom {
        QString name;
        QString value; // a URL, a path, or text
    };
    // One key in Combo Mode: a command to run, or a group of further keys.
    struct Binding {
        QString key;
        QString label;
        QString item;    // an item id, run with its usual action or `action`
        QString action;
        QString url;
        QString command; // a shell command
        QString text;    // opens Text Mode holding this
        QString search;  // opens Fuzzy Mode searching for this
        QList<Binding> bindings;
        bool isGroup() const { return !bindings.isEmpty(); }
    };
    enum Reach { Off, Browse, Search };

    // [settings]
    double resultsDelay = 0;     // seconds before the list shows; Down shows it at once
    double typingTimeout = 2.5;  // seconds of pause after which typing starts over; 0 is never
    QString navigation = "arrows"; // "arrows", "emacs" or "vim"
    QString backspace = "clear";   // "clear" or "delete", in the global search
    QString space = "normal";      // "normal", "text" or "target"
    bool textWhenNoResults = false;
    bool exchangeRates = true; // fetch the ECB's rates for a currency conversion
    int maxResults = 60;

    // [sources]: "search" takes part in the global search, "browse" is only
    // reached by entering the source, "off" is gone.
    QHash<QString, Reach> sources;

    // [files]
    QList<Folder> folders;
    QStringList ignore;

    QList<Link> links;
    QList<Custom> items;
    QStringList scriptDirectories;
    QHash<QString, QString> aliases; // abbreviation -> item id
    QList<Binding> combo;

    Reach reach(const QString &source) const { return sources.value(source, Search); }

    static Config defaults();
    // The whole file or nothing: on any mistake `error` says what and where,
    // and the result is not to be used.
    static Config parse(const QByteArray &toml, QString *error);
    // "~" and "~/…" as the home directory.
    static QString expand(const QString &path);
};

// Follows config.toml live. A file that doesn't parse leaves the last good
// configuration in place and is reported through `error`, so a typo never
// silently resets everything.
class ConfigStore : public QObject {
    Q_OBJECT

public:
    explicit ConfigStore(const QString &path = QString(), QObject *parent = nullptr);

    const Config &config() const { return m_config; }
    QString error() const { return m_error; }
    QString path() const { return m_path; }
    void reload();

signals:
    void changed();

private:
    void watch();

    QString m_path;
    Config m_config;
    QString m_error;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
