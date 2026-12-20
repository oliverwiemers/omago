#include <QSaveFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "config.h"
#include "support.h"

namespace {

// How long a change on disk may take to arrive. The store waits a moment
// before it reads, and a busy machine adds to that.
const int patience = 5000;

// Every source [sources] can name.
const QStringList sourceNames{"applications", "files",   "omarchy", "windows", "links",   "emoji",
                              "clipboard",    "scripts", "items",   "context", "commands"};

// Every section and key the file knows, each with a value other than its default.
const QByteArray fullFile = R"(
[settings]
results_delay = 0.25
typing_timeout = 4
navigation = "vim"
backspace = "delete"
space = "target"
text_when_no_results = true
max_results = 25

[sources]
applications = "browse"
files = "off"
omarchy = "search"
windows = "off"
links = "browse"
emoji = "search"
clipboard = "off"
scripts = "browse"
items = "search"
context = "off"
commands = "browse"

[files]
ignore = [".git", "tmp"]

[[files.folders]]
path = "~/Projects"
depth = 4

[[files.folders]]
path = "/srv/share"

[[links]]
name = "Kagi"
url = "https://kagi.com/search?q={{input}}"

[[links]]
name = "Crates"
url = "https://crates.io/search?q={{input}}"

[[items]]
name = "Router"
value = "http://192.168.1.1"

[[items]]
name = "Notes"
value = "~/Documents/notes.md"

[scripts]
directories = ["~/bin", "/opt/scripts"]

[aliases]
ff = "app:firefox"
Term = "app:Alacritty"

[[combo]]
key = "t"
label = "Terminal"
command = "omarchy-launch-terminal"

[[combo]]
key = "d"
label = "Downloads"
item = "file:~/Downloads"
action = "reveal"

[[combo]]
key = "w"
label = "Wiki"
url = "https://wiki.archlinux.org"

[[combo]]
key = "g"
label = "Greeting"
text = "Dear all,"

[[combo]]
key = "s"
label = "Settings"
search = "settings"

[[combo]]
key = "o"
label = "Omarchy"

[[combo.bindings]]
key = "m"
label = "Menu"
command = "omarchy menu"

[[combo.bindings]]
key = "t"
label = "Themes"

[[combo.bindings.bindings]]
key = "n"
label = "Next"
command = "omarchy theme next"
)";

QString named(Config::Reach reach) {
    return reach == Config::Off ? "off" : reach == Config::Browse ? "browse" : "search";
}

QStringList reaches(const Config &config) {
    QStringList lines;
    for (const QString &source : sourceNames)
        lines << source + " " + named(config.reach(source));
    return lines;
}

// The lists of a configuration a line per entry, so one QCOMPARE takes a
// whole list and shows the entry that differs.
QStringList described(const QList<Config::Folder> &folders) {
    QStringList lines;
    for (const Config::Folder &folder : folders)
        lines << QString("%1 %2").arg(folder.path).arg(folder.depth);
    return lines;
}

QStringList described(const QList<Config::Link> &links) {
    QStringList lines;
    for (const Config::Link &link : links)
        lines << link.name + " " + link.url;
    return lines;
}

QStringList described(const QList<Config::Custom> &items) {
    QStringList lines;
    for (const Config::Custom &item : items)
        lines << item.name + " " + item.value;
    return lines;
}

QStringList described(const QHash<QString, QString> &aliases) {
    QStringList lines;
    for (auto alias = aliases.cbegin(); alias != aliases.cend(); ++alias)
        lines << alias.key() + " = " + alias.value();
    lines.sort();
    return lines;
}

// A group is followed by its own keys, each with the keys leading to it in front.
QStringList described(const QList<Config::Binding> &bindings, const QString &trail = QString()) {
    QStringList lines;
    for (const Config::Binding &binding : bindings) {
        QString line = trail + binding.key + ": " + binding.label;
        const QList<QPair<QString, QString>> fields{{"item", binding.item}, {"action", binding.action},
                                                    {"url", binding.url},   {"command", binding.command},
                                                    {"text", binding.text}, {"search", binding.search}};
        for (const auto &[name, value] : fields)
            if (!value.isEmpty())
                line += " " + name + "=" + value;
        lines << line << described(binding.bindings, trail + binding.key + " > ");
    }
    return lines;
}

// Config has no == of its own, so two configurations are compared as what
// they hold, a line per value.
QStringList described(const Config &config) {
    QStringList lines{QString("results_delay %1").arg(config.resultsDelay),
                      QString("typing_timeout %1").arg(config.typingTimeout),
                      "navigation " + config.navigation,
                      "backspace " + config.backspace,
                      "space " + config.space,
                      QString("text_when_no_results %1").arg(config.textWhenNoResults),
                      QString("max_results %1").arg(config.maxResults)};
    lines << "sources" << reaches(config) << "folders" << described(config.folders) << "ignore" << config.ignore
          << "links" << described(config.links) << "items" << described(config.items) << "scripts"
          << config.scriptDirectories << "aliases" << described(config.aliases) << "combo" << described(config.combo);
    return lines;
}

// What the parser has to say about a file; nothing when the file is fine.
QString complaint(const QByteArray &toml) {
    QString error;
    Config::parse(toml, &error);
    return error;
}

// The cases about mistakes are tables of files, each with the line its
// mistake is on and the key at fault. Strings in them use TOML's single
// quotes, which spares the C++ ones their backslashes.
void mistakes() {
    QTest::addColumn<QByteArray>("toml");
    QTest::addColumn<int>("line");
    QTest::addColumn<QString>("key");
}

void mistake(const char *name, const QByteArray &toml, int line, const QString &key) {
    QTest::newRow(name) << toml << line << key;
}

// Every mistake is reported as "line N: key what is wrong with it".
void refused() {
    QFETCH(QByteArray, toml);
    QFETCH(int, line);
    QFETCH(QString, key);
    const QString error = complaint(toml);
    const QString start = QString("line %1: %2 ").arg(line).arg(key);
    QVERIFY2(error.startsWith(start), qPrintable(QString("expected \"%1...\", got \"%2\"").arg(start, error)));
}

// Saves the way editors do: a new file written beside the old one and moved
// into its place.
bool replace(const QString &path, const QByteArray &contents) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}

} // namespace

class ConfigTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        // Nothing here may touch the real home: "~" and the config folder lead
        // into a temporary one for the whole run.
        QVERIFY(m_home.isValid());
        qputenv("HOME", QFile::encodeName(m_home.path()));
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_home.filePath(".config")));
        QCOMPARE(QDir::homePath(), m_home.path());
        QCOMPARE(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation), m_home.filePath(".config"));
    }

    // Every case gets a folder of its own, and in it the place of a config.toml
    // that isn't there yet.
    void init() {
        m_directory = std::make_unique<QTemporaryDir>();
        QVERIFY(m_directory->isValid());
        m_path = m_directory->filePath("config.toml");
    }

    void cleanup() { m_directory.reset(); }

    void defaultSettingsAreTheDocumentedOnes() {
        const Config config = Config::defaults();
        QCOMPARE(config.resultsDelay, 0.0);
        QCOMPARE(config.typingTimeout, 2.5);
        QCOMPARE(config.navigation, QString("arrows"));
        QCOMPARE(config.backspace, QString("clear"));
        QCOMPARE(config.space, QString("normal"));
        QCOMPARE(config.textWhenNoResults, false);
        QCOMPARE(config.maxResults, 60);
    }

    void defaultSourcesAreSearchedButForEmojiAndClipboard() {
        const Config config = Config::defaults();
        for (const QString &source : sourceNames) {
            const Config::Reach expected = source == "emoji" || source == "clipboard" ? Config::Browse : Config::Search;
            QVERIFY2(config.reach(source) == expected, qPrintable(source));
        }
    }

    void defaultFoldersAreHomeAndTheUsualOnesInIt() {
        const Config config = Config::defaults();
        // Home itself goes one level deep, or everything in it would be indexed.
        QCOMPARE(described(config.folders), (QStringList{"~ 1", "~/Desktop 2", "~/Documents 3", "~/Downloads 2",
                                                         "~/Pictures 2", "~/Music 2", "~/Videos 2"}));
        QVERIFY(config.ignore.contains("node_modules"));
    }

    void defaultLinksAreSearchesTakingTheInput() {
        const Config config = Config::defaults();
        QStringList names;
        for (const Config::Link &link : config.links) {
            names << link.name;
            QVERIFY2(link.url.startsWith("https://") && link.url.contains("{{input}}"), qPrintable(link.name));
        }
        QCOMPARE(names, (QStringList{"DuckDuckGo", "Google", "Wikipedia", "YouTube", "GitHub", "Stack Overflow",
                                     "Arch Wiki", "ChatGPT", "Claude"}));
    }

    void defaultComboOpensTheUsualThingsAndAnOmarchyGroup() {
        const Config config = Config::defaults();
        QCOMPARE(described(config.combo), (QStringList{"t: Terminal command=omarchy-launch-terminal",
                                                       "b: Browser command=omarchy-launch-browser",
                                                       "f: Files command=omarchy-launch-files",
                                                       "d: Downloads item=file:~/Downloads",
                                                       "h: Home item=file:~",
                                                       "o: Omarchy",
                                                       "o > m: Menu command=omarchy menu",
                                                       "o > t: Theme command=omarchy menu summon appearance.theme",
                                                       "o > s: Screenshot command=omarchy screenshot",
                                                       "o > l: Lock command=omarchy-system-lock"}));
    }

    void defaultsHaveOneScriptFolderAndNothingOfTheUsersOwn() {
        const Config config = Config::defaults();
        QCOMPARE(config.scriptDirectories, QStringList{"~/.config/bonito/scripts"});
        QVERIFY(config.items.isEmpty());
        QVERIFY(config.aliases.isEmpty());
    }

    void aFullFileSetsEverySetting() {
        QString error;
        const Config config = Config::parse(fullFile, &error);
        QCOMPARE(error, QString());
        QCOMPARE(config.resultsDelay, 0.25);
        QCOMPARE(config.typingTimeout, 4.0);
        QCOMPARE(config.navigation, QString("vim"));
        QCOMPARE(config.backspace, QString("delete"));
        QCOMPARE(config.space, QString("target"));
        QCOMPARE(config.textWhenNoResults, true);
        QCOMPARE(config.maxResults, 25);
    }

    void aFullFileGivesEverySourceItsReach() {
        QString error;
        const Config config = Config::parse(fullFile, &error);
        QCOMPARE(error, QString());
        QCOMPARE(reaches(config), (QStringList{"applications browse", "files off", "omarchy search", "windows off",
                                               "links browse", "emoji search", "clipboard off", "scripts browse",
                                               "items search", "context off", "commands browse"}));
    }

    void aFullFileSetsTheFoldersAndWhatToIgnore() {
        QString error;
        const Config config = Config::parse(fullFile, &error);
        QCOMPARE(error, QString());
        // A folder without a depth is one level deep.
        QCOMPARE(described(config.folders), (QStringList{"~/Projects 4", "/srv/share 1"}));
        QCOMPARE(config.ignore, (QStringList{".git", "tmp"}));
    }

    void aFullFileSetsTheLinksAndItems() {
        QString error;
        const Config config = Config::parse(fullFile, &error);
        QCOMPARE(error, QString());
        QCOMPARE(described(config.links), (QStringList{"Kagi https://kagi.com/search?q={{input}}",
                                                       "Crates https://crates.io/search?q={{input}}"}));
        QCOMPARE(described(config.items), (QStringList{"Router http://192.168.1.1", "Notes ~/Documents/notes.md"}));
    }

    void aFullFileSetsTheScriptFoldersAndAliases() {
        QString error;
        const Config config = Config::parse(fullFile, &error);
        QCOMPARE(error, QString());
        QCOMPARE(config.scriptDirectories, (QStringList{"~/bin", "/opt/scripts"}));
        // An abbreviation is matched whatever its case, so it is kept in lower
        // case; the id it stands for is kept as written.
        QCOMPARE(described(config.aliases), (QStringList{"ff = app:firefox", "term = app:Alacritty"}));
    }

    void aFullFileSetsTheComboWithItsGroups() {
        QString error;
        const Config config = Config::parse(fullFile, &error);
        QCOMPARE(error, QString());
        QCOMPARE(described(config.combo), (QStringList{"t: Terminal command=omarchy-launch-terminal",
                                                       "d: Downloads item=file:~/Downloads action=reveal",
                                                       "w: Wiki url=https://wiki.archlinux.org",
                                                       "g: Greeting text=Dear all,",
                                                       "s: Settings search=settings",
                                                       "o: Omarchy",
                                                       "o > m: Menu command=omarchy menu",
                                                       "o > t: Themes",
                                                       "o > t > n: Next command=omarchy theme next"}));
        QVERIFY(!config.combo.at(0).isGroup());
        QVERIFY(config.combo.at(5).isGroup());
        QVERIFY(config.combo.at(5).bindings.at(1).isGroup());
    }

    void aFileSayingNothingIsTheDefaults_data() {
        QTest::addColumn<QByteArray>("toml");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("blank lines") << QByteArray("\n\n");
        QTest::newRow("only a comment") << QByteArray("# Nothing changed yet.\n");
        QTest::newRow("sections without keys") << QByteArray("[settings]\n[sources]\n[files]\n[scripts]\n[aliases]\n");
    }

    void aFileSayingNothingIsTheDefaults() {
        QFETCH(QByteArray, toml);
        QString error;
        const Config config = Config::parse(toml, &error);
        QCOMPARE(error, QString());
        QCOMPARE(described(config), described(Config::defaults()));
    }

    void oneSettingLeavesTheRestAtTheirDefaults() {
        QString error;
        const Config config = Config::parse("[settings]\nnavigation = 'vim'\n", &error);
        QCOMPARE(error, QString());
        Config expected = Config::defaults();
        expected.navigation = "vim";
        QCOMPARE(described(config), described(expected));
    }

    void oneSourceLeavesTheOtherSourcesAlone() {
        QString error;
        const Config config = Config::parse("[sources]\nfiles = 'off'\n", &error);
        QCOMPARE(error, QString());
        QCOMPARE(config.reach("files"), Config::Off);
        Config expected = Config::defaults();
        expected.sources["files"] = Config::Off;
        QCOMPARE(described(config), described(expected));
    }

    void foldersInTheFileReplaceTheDefaultOnes() {
        QString error;
        const Config config = Config::parse("[[files.folders]]\npath = '~/Projects'\ndepth = 3\n", &error);
        QCOMPARE(error, QString());
        Config expected = Config::defaults();
        expected.folders = {{"~/Projects", 3}};
        QCOMPARE(described(config), described(expected));
    }

    void linksInTheFileReplaceTheDefaultOnes() {
        QString error;
        const Config config =
            Config::parse("[[links]]\nname = 'Kagi'\nurl = 'https://kagi.com/search?q={{input}}'\n", &error);
        QCOMPARE(error, QString());
        Config expected = Config::defaults();
        expected.links = {{"Kagi", "https://kagi.com/search?q={{input}}"}};
        QCOMPARE(described(config), described(expected));
    }

    void comboInTheFileReplacesTheDefaultOne() {
        QString error;
        const Config config =
            Config::parse("[[combo]]\nkey = 'e'\nlabel = 'Editor'\ncommand = 'omarchy-launch-editor'\n", &error);
        QCOMPARE(error, QString());
        QCOMPARE(described(config.combo), QStringList{"e: Editor command=omarchy-launch-editor"});
        Config expected = Config::defaults();
        expected.combo = config.combo;
        QCOMPARE(described(config), described(expected));
    }

    void listsOfStringsInTheFileReplaceTheDefaultOnes() {
        QString error;
        const Config config =
            Config::parse("[files]\nignore = ['.cache']\n\n[scripts]\ndirectories = ['~/bin']\n", &error);
        QCOMPARE(error, QString());
        // The folders stay the default ones: [files] is there, but says nothing of them.
        Config expected = Config::defaults();
        expected.ignore = QStringList{".cache"};
        expected.scriptDirectories = QStringList{"~/bin"};
        QCOMPARE(described(config), described(expected));
    }

    void anEmptyListInTheFileLeavesNoneOfTheDefaultOnes() {
        QString error;
        const Config config = Config::parse("links = []\ncombo = []\n\n"
                                            "[files]\nfolders = []\nignore = []\n\n"
                                            "[scripts]\ndirectories = []\n",
                                            &error);
        QCOMPARE(error, QString());
        Config expected = Config::defaults();
        expected.links.clear();
        expected.combo.clear();
        expected.folders.clear();
        expected.ignore.clear();
        expected.scriptDirectories.clear();
        QCOMPARE(described(config), described(expected));
    }

    void aBindingWithoutALabelIsNamedAfterWhatItDoes() {
        QString error;
        const Config config = Config::parse("[[combo]]\nkey = 'a'\nitem = 'app:firefox'\n\n"
                                            "[[combo]]\nkey = 'b'\nurl = 'https://example.com'\n\n"
                                            "[[combo]]\nkey = 'c'\ncommand = 'notify-send hello'\n\n"
                                            "[[combo]]\nkey = 'd'\ntext = 'Dear all,'\n\n"
                                            "[[combo]]\nkey = 'e'\nsearch = 'wifi'\n",
                                            &error);
        QCOMPARE(error, QString());
        QStringList labels;
        for (const Config::Binding &binding : config.combo)
            labels << binding.label;
        QCOMPARE(labels, (QStringList{"app:firefox", "https://example.com", "notify-send hello", "Dear all,", "wifi"}));
    }

    void numbersAtTheEndsOfTheirRangeAreAccepted() {
        QString error;
        const Config least = Config::parse("[settings]\nresults_delay = 0\ntyping_timeout = 0\nmax_results = 5\n\n"
                                           "[[files.folders]]\npath = '~'\ndepth = 1\n",
                                           &error);
        QCOMPARE(error, QString());
        QCOMPARE(least.resultsDelay, 0.0);
        QCOMPARE(least.typingTimeout, 0.0);
        QCOMPARE(least.maxResults, 5);
        QCOMPARE(described(least.folders), QStringList{"~ 1"});

        const Config most = Config::parse("[settings]\nresults_delay = 10\ntyping_timeout = 10.0\nmax_results = 500\n\n"
                                          "[[files.folders]]\npath = '~'\ndepth = 8\n",
                                          &error);
        QCOMPARE(error, QString());
        QCOMPARE(most.resultsDelay, 10.0);
        QCOMPARE(most.typingTimeout, 10.0);
        QCOMPARE(most.maxResults, 500);
        QCOMPARE(described(most.folders), QStringList{"~ 8"});
    }

    void aFileWithoutMistakesLeavesNoErrorBehind() {
        // The error is the only sign that the result is not to be used, so one
        // left from the file before must not outlive a good file.
        QString error = "line 1: left from the file before";
        Config::parse("[settings]\nmax_results = 12\n", &error);
        QCOMPARE(error, QString());
    }

    void anUnknownKeyIsRefused_data() {
        mistakes();
        mistake("in settings", "[settings]\nmax_results = 40\nmax_result = 40\n", 3, "settings.max_result");
        mistake("before any section", "bogus = 1\n\n[settings]\nmax_results = 40\n", 1, "bogus");
        mistake("a source", "[sources]\nfiles = 'search'\nbookmarks = 'search'\n", 3, "sources.bookmarks");
        mistake("in files", "[files]\nignore = []\nfolder = '~'\n", 3, "files.folder");
        mistake("in a folder", "[[files.folders]]\npath = '~/Projects'\ndeep = 2\n", 3, "files.folders.deep");
        mistake("in a link", "[[links]]\nname = 'Kagi'\nurl = 'https://kagi.com/?q={{input}}'\nicon = 'kagi'\n", 4,
                "links.icon");
        mistake("in an item", "[[items]]\nname = 'Router'\nvalue = 'http://192.168.1.1'\nicon = 'router'\n", 4,
                "items.icon");
        mistake("in scripts", "[scripts]\ndirectory = ['~/bin']\n", 2, "scripts.directory");
        // The misspelt command also leaves the binding with nothing to do, and
        // it is the misspelling that gets reported.
        mistake("in a binding", "[[combo]]\nkey = 'a'\ncomand = 'true'\n", 3, "combo.comand");
        mistake("in a binding of a group",
                "[[combo]]\nkey = 'o'\nlabel = 'Omarchy'\n\n"
                "[[combo.bindings]]\nkey = 'm'\ncommand = 'true'\nicon = 'menu'\n",
                8, "combo.bindings.icon");
    }
    void anUnknownKeyIsRefused() { refused(); }

    void anUnknownSectionIsRefused_data() {
        mistakes();
        mistake("a table", "[settings]\nmax_results = 40\n\n[bogus]\nmax_results = 40\n", 4, "bogus");
        mistake("a list of tables", "[[bogus]]\nname = 'A'\n", 1, "bogus");
        mistake("a table inside a known one", "[settings]\nmax_results = 40\n\n[settings.colors]\naccent = 'red'\n", 4,
                "settings.colors");
    }
    void anUnknownSectionIsRefused() { refused(); }

    void aValueOfTheWrongTypeIsRefused_data() {
        mistakes();
        mistake("text for a number", "[settings]\n\nresults_delay = 'slow'\n", 3, "settings.results_delay");
        mistake("true for a number", "[settings]\ntyping_timeout = true\n", 2, "settings.typing_timeout");
        mistake("text for a whole number", "[settings]\nmax_results = 'many'\n", 2, "settings.max_results");
        mistake("a fraction for a whole number", "[settings]\nmax_results = 7.5\n", 2, "settings.max_results");
        mistake("a fraction for the depth of a folder", "[[files.folders]]\npath = '~/Projects'\ndepth = 2.5\n", 3,
                "files.folders.depth");
        mistake("a number for true or false", "[settings]\ntext_when_no_results = 1\n", 2,
                "settings.text_when_no_results");
        mistake("text for true or false", "[settings]\ntext_when_no_results = 'yes'\n", 2,
                "settings.text_when_no_results");
        mistake("a number for a choice", "[settings]\nnavigation = 3\n", 2, "settings.navigation");
        mistake("a value for a section", "settings = 3\n", 1, "settings");
        mistake("true for a source", "[sources]\nfiles = true\n", 2, "sources.files");
        mistake("a string for a list of strings", "[files]\nignore = 'node_modules'\n", 2, "files.ignore");
        mistake("a number in a list of strings", "[files]\nignore = ['node_modules',\n  3]\n", 3, "files.ignore");
        mistake("a string for the script folders", "[scripts]\ndirectories = '~/bin'\n", 2, "scripts.directories");
        mistake("a string for the folders", "[files]\nfolders = '~'\n", 2, "files.folders");
        mistake("a number for the path of a folder", "[[files.folders]]\npath = 3\n", 2, "files.folders.path");
        mistake("a table for the links", "[links]\nname = 'Kagi'\nurl = 'https://kagi.com'\n", 1, "links");
        mistake("values for the links", "links = [1, 2]\n", 1, "links");
        mistake("a number for an alias", "[aliases]\nff = 3\n", 2, "aliases.ff");
        mistake("a table for the combo", "[combo]\nkey = 'a'\ncommand = 'true'\n", 1, "combo");
        mistake("a number for the key of a binding", "[[combo]]\nkey = 5\ncommand = 'true'\n", 2, "combo.key");
        mistake("a string for the bindings of a group", "[[combo]]\nkey = 'o'\nbindings = 'm'\n", 3, "combo.bindings");
    }
    void aValueOfTheWrongTypeIsRefused() { refused(); }

    void aChoiceOutsideItsListIsRefused_data() {
        QTest::addColumn<QByteArray>("toml");
        QTest::addColumn<QString>("error");
        QTest::newRow("navigation") << QByteArray("[settings]\n# How the list is walked.\nnavigation = 'emac'\n")
                                    << "line 3: settings.navigation should be one of arrows, emacs, vim";
        QTest::newRow("backspace") << QByteArray("[settings]\nbackspace = 'word'\n")
                                   << "line 2: settings.backspace should be one of clear, delete";
        QTest::newRow("space") << QByteArray("[settings]\nspace = 'tab'\n")
                               << "line 2: settings.space should be one of normal, text, target";
        QTest::newRow("the reach of a source") << QByteArray("[sources]\nemoji = 'search'\nfiles = 'hidden'\n")
                                               << "line 3: sources.files should be one of search, browse, off";
        QTest::newRow("a choice in capitals") << QByteArray("[settings]\nnavigation = 'Vim'\n")
                                              << "line 2: settings.navigation should be one of arrows, emacs, vim";
        QTest::newRow("no choice at all") << QByteArray("[settings]\nspace = ''\n")
                                          << "line 2: settings.space should be one of normal, text, target";
    }

    // The message is the whole help there is, so it lists what may be chosen.
    void aChoiceOutsideItsListIsRefused() {
        QFETCH(QByteArray, toml);
        QFETCH(QString, error);
        QCOMPARE(complaint(toml), error);
    }

    void aNumberOutsideItsRangeIsRefused_data() {
        mistakes();
        mistake("too few results", "[settings]\nmax_results = 4\n", 2, "settings.max_results");
        mistake("too many results", "[settings]\nmax_results = 501\n", 2, "settings.max_results");
        mistake("a negative delay", "[settings]\nresults_delay = -0.1\n", 2, "settings.results_delay");
        mistake("too long a delay", "[settings]\nresults_delay = 10.5\n", 2, "settings.results_delay");
        mistake("a negative timeout", "[settings]\ntyping_timeout = -1\n", 2, "settings.typing_timeout");
        mistake("too long a timeout", "[settings]\ntyping_timeout = 11\n", 2, "settings.typing_timeout");
        mistake("a folder no level deep", "[[files.folders]]\npath = '~'\ndepth = 0\n", 3, "files.folders.depth");
        mistake("too deep a folder", "[[files.folders]]\npath = '~'\ndepth = 9\n", 3, "files.folders.depth");
        // TOML has these as numbers, and none of them is a time.
        mistake("an endless delay", "[settings]\nresults_delay = inf\n", 2, "settings.results_delay");
        mistake("a delay that is not a number", "[settings]\nresults_delay = nan\n", 2, "settings.results_delay");
        mistake("a timeout that is not a number", "[settings]\ntyping_timeout = nan\n", 2, "settings.typing_timeout");
    }
    void aNumberOutsideItsRangeIsRefused() { refused(); }

    void brokenTomlIsRefusedWithItsLine_data() {
        QTest::addColumn<QByteArray>("toml");
        QTest::addColumn<int>("line");
        QTest::newRow("a key without a value") << QByteArray("[settings]\nmax_results = 40\nnavigation = \n") << 3;
        QTest::newRow("a section name left open") << QByteArray("[settings\nmax_results = 40\n") << 1;
        QTest::newRow("a string left open") << QByteArray("[settings]\nnavigation = 'vim\n") << 2;
        QTest::newRow("a key given twice") << QByteArray("[settings]\nmax_results = 40\nmax_results = 41\n") << 3;
        QTest::newRow("a section given twice")
            << QByteArray("[settings]\nmax_results = 40\n\n[settings]\nspace = 'text'\n") << 4;
    }

    // What follows the line is the TOML reader's own wording, which isn't
    // pinned here beyond there being some.
    void brokenTomlIsRefusedWithItsLine() {
        QFETCH(QByteArray, toml);
        QFETCH(int, line);
        const QString error = complaint(toml);
        const QString start = QString("line %1: ").arg(line);
        QVERIFY2(error.startsWith(start) && error.size() > start.size(), qPrintable(error));
    }

    void anEntryMissingAPartIsRefused_data() {
        mistakes();
        mistake("a folder without a path", "[files]\nignore = []\n\n[[files.folders]]\ndepth = 2\n", 4,
                "files.folders");
        mistake("a folder with an empty path", "[[files.folders]]\npath = ''\n", 1, "files.folders");
        mistake("a link without a url",
                "[[links]]\nname = 'A'\nurl = 'https://a.example'\n\n[[links]]\nname = 'B'\n", 5, "links");
        mistake("a link without a name", "[[links]]\nurl = 'https://a.example'\n", 1, "links");
        mistake("an item without a value", "[[items]]\nname = 'Router'\n", 1, "items");
        mistake("an item without a name", "[[items]]\nvalue = 'http://192.168.1.1'\n", 1, "items");
        mistake("an alias for nothing", "[aliases]\nff = ''\n", 2, "aliases.ff");
    }
    void anEntryMissingAPartIsRefused() { refused(); }

    void aBindingNeedsExactlyOneDestination_data() {
        mistakes();
        mistake("none", "[[combo]]\nkey = 'a'\ncommand = 'true'\n\n[[combo]]\nkey = 'b'\nlabel = 'Nothing'\n", 5,
                "combo");
        mistake("two", "[[combo]]\nkey = 'a'\ncommand = 'true'\nurl = 'https://example.com'\n", 1, "combo");
        mistake("a command and a group",
                "[[combo]]\nkey = 'o'\ncommand = 'true'\n\n[[combo.bindings]]\nkey = 'm'\ncommand = 'true'\n", 1,
                "combo");
        mistake("a group without bindings", "[[combo]]\nkey = 'o'\nlabel = 'Omarchy'\nbindings = []\n", 1, "combo");
        mistake("none inside a group", "[[combo]]\nkey = 'o'\nlabel = 'Omarchy'\n\n[[combo.bindings]]\nkey = 'm'\n", 5,
                "combo.bindings");
    }
    void aBindingNeedsExactlyOneDestination() { refused(); }

    void aBindingKeyIsOneCharacterOtherThanQuestionMarkOrSpace_data() {
        mistakes();
        mistake("two characters", "[[combo]]\nkey = 'ab'\ncommand = 'true'\n", 1, "combo.key");
        mistake("a question mark", "[[combo]]\nkey = '?'\ncommand = 'true'\n", 1, "combo.key");
        mistake("a space", "[[combo]]\nkey = ' '\ncommand = 'true'\n", 1, "combo.key");
        mistake("empty", "[[combo]]\nkey = ''\ncommand = 'true'\n", 1, "combo.key");
        mistake("missing", "[[combo]]\ncommand = 'true'\n", 1, "combo.key");
        mistake("inside a group",
                "[[combo]]\nkey = 'o'\nlabel = 'Omarchy'\n\n[[combo.bindings]]\nkey = 'm'\ncommand = 'true'\n\n"
                "[[combo.bindings]]\nkey = 'tt'\ncommand = 'true'\n",
                9, "combo.bindings.key");
    }
    void aBindingKeyIsOneCharacterOtherThanQuestionMarkOrSpace() { refused(); }

    void aKeyIsBoundOnceInItsGroup() {
        const QString twice =
            complaint("[[combo]]\nkey = 'a'\ncommand = 'true'\n\n[[combo]]\nkey = 'a'\ncommand = 'false'\n");
        QVERIFY2(twice.startsWith("line 5: combo.key a "), qPrintable(twice));

        // A group starts over: its keys are only pressed after its own.
        QCOMPARE(complaint("[[combo]]\nkey = 'a'\ncommand = 'true'\n\n[[combo]]\nkey = 'o'\nlabel = 'Omarchy'\n\n"
                           "[[combo.bindings]]\nkey = 'a'\ncommand = 'false'\n"),
                 QString());
    }

    void anActionOnlyGoesWithAnItem() {
        const QString error = complaint("[[combo]]\nkey = 'a'\ncommand = 'true'\naction = 'reveal'\n");
        QVERIFY2(error.startsWith("line 1: combo.action "), qPrintable(error));
    }

    void expandPutsHomeInPlaceOfALeadingTilde_data() {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("expanded");
        const QString home = m_home.path();
        QTest::newRow("home itself") << "~" << home;
        QTest::newRow("a folder in home") << "~/Documents" << home + "/Documents";
        QTest::newRow("a file further down") << "~/Documents/a folder/notes.md"
                                             << home + "/Documents/a folder/notes.md";
        QTest::newRow("home with a slash") << "~/" << home + "/";
        QTest::newRow("an absolute path") << "/etc/hosts" << "/etc/hosts";
        QTest::newRow("a relative path") << "notes/today.md" << "notes/today.md";
        QTest::newRow("nothing") << "" << "";
        // Only the user's own home is known: ~name is left as it is written.
        QTest::newRow("the home of someone else") << "~someone/notes" << "~someone/notes";
        QTest::newRow("a tilde further in") << "/srv/~/notes" << "/srv/~/notes";
        QTest::newRow("a tilde in a web address") << "https://example.com/~someone" << "https://example.com/~someone";
    }

    void expandPutsHomeInPlaceOfALeadingTilde() {
        QFETCH(QString, path);
        QFETCH(QString, expanded);
        QCOMPARE(Config::expand(path), expanded);
    }

    void aMissingFileGivesTheDefaultsWithoutAnError() {
        const ConfigStore store(m_path);
        QCOMPARE(store.path(), m_path);
        QCOMPARE(store.error(), QString());
        QCOMPARE(described(store.config()), described(Config::defaults()));
    }

    void anExistingFileIsLoaded() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\nnavigation = 'emacs'\n"));
        const ConfigStore store(m_path);
        QCOMPARE(store.error(), QString());
        QCOMPARE(store.config().maxResults, 12);
        QCOMPARE(store.config().navigation, QString("emacs"));
    }

    void aBrokenFileAtTheStartLeavesTheDefaultsAndSaysSo() {
        // The first setting is fine, and still nothing of the file is taken.
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\nnavigatoin = 'emacs'\n"));
        const ConfigStore store(m_path);
        QVERIFY2(store.error().startsWith("config.toml: line 3: settings.navigatoin "), qPrintable(store.error()));
        QCOMPARE(described(store.config()), described(Config::defaults()));
    }

    void withoutAPathTheStoreReadsTheConfigFolder() {
        // initTestCase made sure that this folder is the temporary one.
        const QString path = m_home.filePath(".config/bonito/config.toml");
        QVERIFY(Support::write(path, "[settings]\nmax_results = 12\n"));
        const ConfigStore store;
        QCOMPARE(store.path(), path);
        QCOMPARE(store.error(), QString());
        QCOMPARE(store.config().maxResults, 12);
    }

    void reloadAppliesARewrittenFileAndSaysSo() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        ConfigStore store(m_path);
        QSignalSpy changed(&store, &ConfigStore::changed);

        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 34\nspace = 'text'\n"));
        store.reload();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(store.error(), QString());
        QCOMPARE(store.config().maxResults, 34);
        QCOMPARE(store.config().space, QString("text"));
    }

    void aSettingTakenOutOfTheFileReturnsToItsDefault() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\nnavigation = 'vim'\n"));
        ConfigStore store(m_path);
        QCOMPARE(store.config().navigation, QString("vim"));

        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        store.reload();
        QCOMPARE(store.config().navigation, QString("arrows"));
        QCOMPARE(store.config().maxResults, 12);
    }

    void aBrokenFileKeepsTheLastGoodConfiguration_data() {
        QTest::addColumn<QByteArray>("toml");
        QTest::addColumn<QString>("error");
        QTest::newRow("a mistake in a setting") << QByteArray("[settings]\nmax_results = 34\nnavigation = 'emac'\n")
                                                << "config.toml: line 3: settings.navigation ";
        QTest::newRow("broken TOML") << QByteArray("[settings]\nmax_results = 34\nnavigation = \n")
                                     << "config.toml: line 3: ";
    }

    void aBrokenFileKeepsTheLastGoodConfiguration() {
        QFETCH(QByteArray, toml);
        QFETCH(QString, error);
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\nspace = 'text'\n"));
        ConfigStore store(m_path);
        QSignalSpy changed(&store, &ConfigStore::changed);
        const QStringList before = described(store.config());

        QVERIFY(Support::write(m_path, toml));
        store.reload();
        QVERIFY2(store.error().startsWith(error), qPrintable(store.error()));
        QCOMPARE(described(store.config()), before);
        // The mistake has to reach the screen, so it is announced like any change.
        QCOMPARE(changed.count(), 1);
    }

    void fixingTheFileClearsTheError() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        ConfigStore store(m_path);
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 'many'\n"));
        store.reload();
        QVERIFY(!store.error().isEmpty());

        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 34\n"));
        store.reload();
        QCOMPARE(store.error(), QString());
        QCOMPARE(store.config().maxResults, 34);
    }

    void aFileThatCannotBeReadKeepsTheLastGoodConfiguration() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        ConfigStore store(m_path);
        QVERIFY(QFile::setPermissions(m_path, QFileDevice::Permissions()));
        if (QFile(m_path).open(QIODevice::ReadOnly))
            QSKIP("This user reads files whatever their permissions, as root does.");

        store.reload();
        const QString start = "config.toml: ";
        QVERIFY2(store.error().startsWith(start) && store.error().size() > start.size(), qPrintable(store.error()));
        QCOMPARE(store.config().maxResults, 12);

        QVERIFY(QFile::setPermissions(m_path, QFile::ReadOwner | QFile::WriteOwner));
        store.reload();
        QCOMPARE(store.error(), QString());
    }

    void aChangeOnDiskIsPickedUpByItself() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        ConfigStore store(m_path);
        QSignalSpy changed(&store, &ConfigStore::changed);

        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 34\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 34, patience);
        QVERIFY(!changed.isEmpty());
    }

    void aFileReplacedOnSavingIsStillFollowed() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        ConfigStore store(m_path);

        QVERIFY(replace(m_path, "[settings]\nmax_results = 34\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 34, patience);

        // Written in place this time, which nothing but a watch on the new
        // file notices: the folder sees no change.
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 56\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 56, patience);

        QVERIFY(replace(m_path, "[settings]\nmax_results = 78\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 78, patience);
    }

    void aFileCreatedLaterIsPickedUp() {
        ConfigStore store(m_path);
        QSignalSpy changed(&store, &ConfigStore::changed);

        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 34\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 34, patience);
        QVERIFY(!changed.isEmpty());
    }

    void aFileInFoldersCreatedLaterIsPickedUp() {
        const QString path = m_directory->filePath(".config/bonito/config.toml");
        ConfigStore store(path);
        QSignalSpy changed(&store, &ConfigStore::changed);
        QCOMPARE(store.error(), QString());

        // The folders come first and the file only once the store has looked
        // again, so the store has to move its watch down to the new folder.
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QVERIFY(changed.wait(patience));
        QVERIFY(Support::write(path, "[settings]\nmax_results = 34\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 34, patience);
    }

    void aDeletedFileGivesTheDefaultsAgain() {
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 12\n"));
        ConfigStore store(m_path);
        QCOMPARE(store.config().maxResults, 12);

        QVERIFY(QFile::remove(m_path));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, Config::defaults().maxResults, patience);
        QCOMPARE(store.error(), QString());

        // It is still followed when it comes back.
        QVERIFY(Support::write(m_path, "[settings]\nmax_results = 34\n"));
        QTRY_COMPARE_WITH_TIMEOUT(store.config().maxResults, 34, patience);
    }

private:
    QTemporaryDir m_home;
    std::unique_ptr<QTemporaryDir> m_directory;
    QString m_path;
};

QTEST_GUILESS_MAIN(ConfigTests)
#include "config_tests.moc"
