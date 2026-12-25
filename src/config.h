#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

// What ~/.config/omago/config.toml can say: omacast's config.json and general
// settings, in TOML. The file is sparse, holding only what differs from these
// defaults, and Omago never writes to it.
namespace Files {
QStringList defaultIgnore(); // files.h
}

struct Config {
    // A web search kept from the Tuna-style Omago; quicklinks take these
    // over. `url` has {{input}} where the text goes.
    struct Link {
        QString name;
        QString url;
    };
    // An AI command of the user's own, as [[ai.commands]] writes it.
    struct AiCommand {
        QString name;
        QString prompt;
        QString output = "preview"; // replace, preview, copy or answer
    };

    // [window]
    double zoom = 1.0;                   // 0.8–1.5, scales the card and its text
    QString mode = "expanded";           // "expanded" or "compact" (only the search field until you type)
    bool keepVisibleOnFocusLoss = false; // a click outside the card leaves it open
    int popToRootTimeout = 90;           // seconds the query survives a hide; 0 starts over at once
    QString escape = "pop-back-or-close"; // or "close-and-pop-to-root"

    // [search]
    QString sensitivity = "medium"; // "low", "medium" or "high"
    bool rootFilter = true;         // the All / Applications / Commands filter on Ctrl+P
    QString navigation = "emacs";   // "emacs" (Ctrl+N/P) or "vim" (Ctrl+J/K)
    bool bookmarks = true;          // the browsers' bookmarks in the search

    // [calculator]
    bool exchangeRates = true; // fetch the ECB's rates when a conversion is typed
    double remToPx = 16;
    double workHoursPerDay = 8;
    QString clock = "auto"; // "auto", "12h" or "24h"

    // [clipboard]
    bool clipboardHistory = true;
    QString clipboardKeep = "P1W"; // P1D, P1W, P1M, P3M, P6M, P1Y or unlimited
    QStringList clipboardIgnore{"org.keepassxc.KeePassXC", "Bitwarden", "1Password", "seahorse",
                                "org.gnome.seahorse.Application"};

    // [files]
    bool filesIndex = true;   // Omago keeps an index of the home folder, for Search Files
    bool filesHidden = false; // hidden files and folders are indexed too
    QStringList filesIgnore = Files::defaultIgnore(); // folder names left out wherever they are
    bool filesInRoot = true;  // up to five files and the projects in the root search

    // [selection]
    // `omago selection` sends a window without a primary selection its copy
    // shortcut (never a terminal's), and puts the clipboard back after.
    bool selectionCopyFallback = true;

    // [translate]
    // Text is translated by Google Translate, without a key: only what is
    // asked for (a query naming a language, Translate on a text) is sent.
    bool translate = true;
    bool translateInline = true;     // "hello in german" in the root search
    QString translateLanguage = {};  // where to: empty is Omago's language
    QString translateSecond = QStringLiteral("en"); // for a text already in it

    // [ai]
    // Quick AI and the AI commands. Nothing is sent until a question is
    // asked. "auto" asks Omarchy's local model when one runs, else Claude
    // when its key is in the keyring, else the OpenAI-compatible service.
    bool ai = true;
    QString aiProvider = QStringLiteral("auto"); // auto, anthropic, openai or omarchy
    QString aiModel = {};  // empty: claude-opus-5-6, or the local model that runs
    QString aiUrl = {};    // an OpenAI-compatible service's address
    QString aiEffort = QStringLiteral("low"); // Anthropic's effort, for quick answers
    bool aiFallback = true; // Ask AI among the root's fallbacks
    QList<AiCommand> aiCommands; // [[ai.commands]]

    // [notes]
    // The daily note: a Markdown file a day in `notesFolder`, named by the
    // `notesFile` date pattern, that "note …" adds a line to.
    bool notes = true;
    QString notesFolder = QStringLiteral("~/Notes");
    QString notesFile = QStringLiteral("yyyy-MM-dd");

    // [passwords]
    // Search Passwords lists the vault of pass, rbw, bw (Bitwarden) or op
    // (1Password); a secret is asked for only when it is copied or typed.
    bool passwords = true;
    QString passwordsManager = QStringLiteral("auto"); // auto, pass, rbw, bw or op
    QString passwordsStore = {};  // pass's store: empty is $PASSWORD_STORE_DIR or ~/.password-store
    int passwordsClearAfter = 30; // seconds a copied secret stays on the clipboard; 0 keeps it
    int passwordsLockAfter = 15;  // minutes Omago keeps Bitwarden's session after the last use

    // [windows]
    int screenGap = 0; // pixels between a placed window and the screen's edge
    int windowGap = 0; // pixels between two placed windows

    // [aliases]: what is typed -> a command's id
    QHash<QString, QString> aliases;
    // [[links]]
    QList<Link> links;

    // Reads a file. A mistake in one setting keeps that setting's default and
    // is listed in `problems` with its line; a file that isn't TOML at all
    // gives one problem and the defaults, and `readable` false.
    static Config parse(const QByteArray &toml, QStringList *problems, bool *readable = nullptr);
    // Every setting parse() reads, as "window.zoom" or "ai.commands.name".
    static QStringList settingNames();

    // The file Open Configuration File starts from: every setting with its
    // default, commented out, and what it does.
    static QByteArray example();
    // Writes the example where there is no config.toml yet, private, in a
    // private folder. False, with the reason, when it can't.
    static bool writeExample(const QString &path, QString *error);
};

// Follows config.toml live. A file that can't be read at all leaves the last
// good settings in place, so a half-saved edit never resets everything.
class ConfigStore : public QObject {
    Q_OBJECT

public:
    explicit ConfigStore(const QString &path, QObject *parent = nullptr);

    const Config &config() const { return m_config; }
    // What is wrong with the file, each as "config.toml line 3: …".
    QStringList problems() const { return m_problems; }
    QString path() const { return m_path; }
    void reload();

signals:
    void changed();

private:
    void watch();

    QString m_path;
    Config m_config;
    QStringList m_problems;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
