#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "config.h"

#include <QRegularExpression>
#include <toml++/toml.hpp>
#include "support.h"

// config.toml: what it can say, and what it says about its mistakes.
class ConfigTests : public QObject {
    Q_OBJECT

private slots:
    void anEmptyFileIsTheDefaults() {
        QStringList problems;
        bool readable = false;
        const Config config = Config::parse("", &problems, &readable);
        QVERIFY(readable);
        QVERIFY(problems.isEmpty());
        QCOMPARE(config.zoom, 1.0);
        QCOMPARE(config.mode, QString("expanded"));
        QCOMPARE(config.popToRootTimeout, 90);
        QCOMPARE(config.navigation, QString("emacs"));
        QCOMPARE(config.clipboardKeep, QString("P1W"));
        QVERIFY(config.clipboardIgnore.contains("org.keepassxc.KeePassXC"));
        QVERIFY(config.exchangeRates);
        QVERIFY(config.filesIndex);
        QVERIFY(config.filesInRoot);
        QVERIFY(config.filesIgnore.contains("node_modules"));
        QVERIFY(config.ai);
        QCOMPARE(config.aiProvider, QString("auto"));
        QVERIFY(config.aiModel.isEmpty());
        QCOMPARE(config.aiEffort, QString("low"));
        QVERIFY(config.aiFallback);
        QVERIFY(config.notes);
        QCOMPARE(config.notesFolder, QString("~/Notes"));
        QCOMPARE(config.notesFile, QString("yyyy-MM-dd"));
        QVERIFY(config.passwords);
        QCOMPARE(config.passwordsManager, QString("auto"));
        QCOMPARE(config.passwordsClearAfter, 30);
        QCOMPARE(config.passwordsLockAfter, 15);
    }

    void everySettingIsRead() {
        QStringList problems;
        const Config config = Config::parse(
                                            "[window]\n"
                                            "zoom = 1.25\n"
                                            "mode = \"compact\"\n"
                                            "keep_visible_on_focus_loss = true\n"
                                            "pop_to_root_timeout = 0\n"
                                            "escape = \"close-and-pop-to-root\"\n"
                                            "\n"
                                            "[search]\n"
                                            "sensitivity = \"high\"\n"
                                            "root_filter = false\n"
                                            "navigation = \"vim\"\n"
                                            "\n"
                                            "[calculator]\n"
                                            "exchange_rates = false\n"
                                            "rem_to_px = 10\n"
                                            "work_hours_per_day = 7.5\n"
                                            "clock = \"24h\"\n"
                                            "\n"
                                            "[clipboard]\n"
                                            "history = false\n"
                                            "keep = \"unlimited\"\n"
                                            "ignore_applications = [\"Bitwarden\"]\n"
                                            "\n"
                                            "[files]\n"
                                            "index = false\n"
                                            "hidden = true\n"
                                            "ignore = [\"node_modules\", \"Steam\"]\n"
                                            "root_search = false\n"
                                            "\n"
                                            "[ai]\n"
                                            "enabled = true\n"
                                            "provider = \"openai\"\n"
                                            "model = \"made-up/model-1\"\n"
                                            "url = \"https://openrouter.ai/api/v1\"\n"
                                            "effort = \"high\"\n"
                                            "fallback = false\n"
                                            "\n"
                                            "[[ai.commands]]\n"
                                            "name = \"Rewrite as a Pirate\"\n"
                                            "prompt = \"Say it as a pirate would: {selection}\"\n"
                                            "output = \"copy\"\n"
                                            "\n"
                                            "[[ai.commands]]\n"
                                            "name = \"Haiku\"\n"
                                            "prompt = \"Turn it into a haiku.\"\n"
                                            "\n"
                                            "[notes]\n"
                                            "enabled = false\n"
                                            "folder = \"~/Documents/Journal\"\n"
                                            "file = \"dd.MM.yyyy\"\n"
                                            "\n"
                                            "[passwords]\n"
                                            "enabled = false\n"
                                            "manager = \"rbw\"\n"
                                            "store = \"~/vault\"\n"
                                            "clear_after = 45\n"
                                            "lock_after = 0\n"
                                            "\n"
                                            "[windows]\n"
                                            "screen_gap = 8\n"
                                            "window_gap = 4\n"
                                            "\n"
                                            "[aliases]\n"
                                            "FF = \"app:firefox\"\n"
                                            "t = \"builtin:switch-theme\"\n"
                                            "\n"
                                            "[[links]]\n"
                                            "name = \"Arch Wiki\"\n"
                                            "url = \"https://wiki.archlinux.org/index.php?search={{input}}\"\n",
                                            &problems);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
        QCOMPARE(config.zoom, 1.25);
        QCOMPARE(config.mode, QString("compact"));
        QVERIFY(config.keepVisibleOnFocusLoss);
        QCOMPARE(config.popToRootTimeout, 0);
        QCOMPARE(config.escape, QString("close-and-pop-to-root"));
        QCOMPARE(config.sensitivity, QString("high"));
        QVERIFY(!config.rootFilter);
        QCOMPARE(config.navigation, QString("vim"));
        QVERIFY(!config.exchangeRates);
        QCOMPARE(config.remToPx, 10.0);
        QCOMPARE(config.workHoursPerDay, 7.5);
        QCOMPARE(config.clock, QString("24h"));
        QVERIFY(!config.clipboardHistory);
        QCOMPARE(config.clipboardKeep, QString("unlimited"));
        QCOMPARE(config.clipboardIgnore, QStringList{"Bitwarden"});
        QVERIFY(!config.filesIndex);
        QVERIFY(config.filesHidden);
        QCOMPARE(config.filesIgnore, QStringList({"node_modules", "Steam"}));
        QVERIFY(!config.filesInRoot);
        QVERIFY(config.ai);
        QCOMPARE(config.aiProvider, QString("openai"));
        QCOMPARE(config.aiModel, QString("made-up/model-1"));
        QCOMPARE(config.aiUrl, QString("https://openrouter.ai/api/v1"));
        QCOMPARE(config.aiEffort, QString("high"));
        QVERIFY(!config.aiFallback);
        QCOMPARE(config.aiCommands.size(), 2);
        QCOMPARE(config.aiCommands[0].name, QString("Rewrite as a Pirate"));
        QCOMPARE(config.aiCommands[0].prompt, QString("Say it as a pirate would: {selection}"));
        QCOMPARE(config.aiCommands[0].output, QString("copy"));
        QCOMPARE(config.aiCommands[1].output, QString("preview"));
        QVERIFY(!config.notes);
        QCOMPARE(config.notesFolder, QString("~/Documents/Journal"));
        QCOMPARE(config.notesFile, QString("dd.MM.yyyy"));
        QVERIFY(!config.passwords);
        QCOMPARE(config.passwordsManager, QString("rbw"));
        QCOMPARE(config.passwordsStore, QString("~/vault"));
        QCOMPARE(config.passwordsClearAfter, 45);
        QCOMPARE(config.passwordsLockAfter, 0);
        QCOMPARE(config.screenGap, 8);
        QCOMPARE(config.windowGap, 4);
        // An alias is matched as typed, in any case.
        QCOMPARE(config.aliases.value("ff"), QString("app:firefox"));
        QCOMPARE(config.aliases.value("t"), QString("builtin:switch-theme"));
        QCOMPARE(config.links.size(), 1);
        QCOMPARE(config.links.constFirst().name, QString("Arch Wiki"));
    }

    void aMistakeKeepsTheDefaultAndSaysWhere() {
        QStringList problems;
        const Config config = Config::parse("[window]\n"
                                            "zoom = 3\n"
                                            "mode = \"tiny\"\n"
                                            "keep_visible_on_focus_loss = \"yes\"\n"
                                            "pop_to_root_timeout = 1.5\n"
                                            "zom = 1.1\n"
                                            "\n"
                                            "[search]\n"
                                            "navigation = \"vim\"\n",
                                            &problems);
        QCOMPARE(problems, QStringList({
                               "line 2: window.zoom should be between 0.8 and 1.5",
                               "line 3: window.mode should be one of expanded, compact",
                               "line 4: window.keep_visible_on_focus_loss should be true or false",
                               "line 5: window.pop_to_root_timeout should be a whole number",
                               "line 6: window.zom is not a setting",
                           }));
        QCOMPARE(config.zoom, 1.0);
        QCOMPARE(config.mode, QString("expanded"));
        QVERIFY(!config.keepVisibleOnFocusLoss);
        QCOMPARE(config.popToRootTimeout, 90);
        // The rest of the file still counts.
        QCOMPARE(config.navigation, QString("vim"));
    }

    void anAiCommandNeedsANameAndAPrompt() {
        QStringList problems;
        const Config config = Config::parse("[ai]\n"
                                            "\n"
                                            "[[ai.commands]]\n"
                                            "name = \"No Prompt\"\n"
                                            "\n"
                                            "[[ai.commands]]\n"
                                            "name = \"Loud\"\n"
                                            "prompt = \"Shout it.\"\n"
                                            "output = \"shout\"\n"
                                            "model = \"x\"\n",
                                            &problems);
        QCOMPARE(problems, QStringList({"line 3: ai.commands needs a name and a prompt",
                                        "line 9: ai.commands.output should be one of replace, preview, copy, answer",
                                        "line 10: ai.commands.model is not a setting"}));
        // A wrong output keeps the default.
        QCOMPARE(config.aiCommands.size(), 1);
        QCOMPARE(config.aiCommands[0].output, QString("preview"));
    }

    void unknownSectionsAndBadShapesAreNamed() {
        QStringList problems;
        Config::parse("window = 3\n[themes]\nx = 1\n[aliases]\nff = 1\n\"two words\" = \"app:x\"\n[[links]]\nname = \"x\"\n",
                      &problems);
        QCOMPARE(problems, QStringList({
                               "line 1: window should be a section, as [window]",
                               "line 5: aliases.ff should be the id of a command in quotes, such as \"app:firefox\"",
                               "line 6: aliases.two words should be one word",
                               "line 7: links needs a name and a url",
                               "line 2: themes is not a setting",
                           }));
    }

    void theEarlierOmagosSectionsAreMentionedOnceEach() {
        // The Tuna-style Omago's file: its aliases and links carry over.
        QStringList problems;
        const Config config = Config::parse("[settings]\n"
                                            "navigation = \"arrows\"\n"
                                            "results_delay = 0.2\n"
                                            "[sources]\n"
                                            "emoji = \"browse\"\n"
                                            "[aliases]\n"
                                            "ff = \"app:firefox\"\n"
                                            "[[links]]\n"
                                            "name = \"Claude\"\n"
                                            "url = \"https://claude.ai/new?q={{input}}\"\n"
                                            "[[combo]]\n"
                                            "key = \"t\"\n"
                                            "command = \"omarchy-launch-terminal\"\n"
                                            "[files]\n"
                                            "ignore = [\"vendor\"]\n"
                                            "[[files.folders]]\n"
                                            "path = \"~/Work\"\n",
                                            &problems);
        QCOMPARE(problems, QStringList({
                               "line 16: files.folders belongs to the earlier Omago and is ignored",
                               "line 1: settings belongs to the earlier Omago and is ignored",
                               "line 4: sources belongs to the earlier Omago and is ignored",
                               "line 11: combo belongs to the earlier Omago and is ignored",
                           }));
        // Its folders to leave out still are.
        QCOMPARE(config.filesIgnore, QStringList{"vendor"});
        QCOMPARE(config.aliases.value("ff"), QString("app:firefox"));
        QCOMPARE(config.links.constFirst().url, QString("https://claude.ai/new?q={{input}}"));
    }

    void aFileThatIsNotTomlSaysSo() {
        QStringList problems;
        bool readable = true;
        const Config config = Config::parse("[window]\nzoom = = 1.2\n", &problems, &readable);
        QVERIFY(!readable);
        QCOMPARE(problems.size(), 1);
        QVERIFY2(problems.constFirst().startsWith("line 2: "), qPrintable(problems.constFirst()));
        QCOMPARE(config.zoom, 1.0);
    }

    void theStoreFollowsTheFileAndKeepsTheLastGoodOne() {
        QTemporaryDir dir;
        // The folder doesn't exist yet: the user hasn't made one.
        const QString path = dir.path() + "/omago/config.toml";
        ConfigStore store(path);
        QVERIFY(store.problems().isEmpty());
        QCOMPARE(store.config().zoom, 1.0);
        QSignalSpy changed(&store, &ConfigStore::changed);

        QVERIFY(Support::write(path, "[window]\nzoom = 1.2\n"));
        QTRY_COMPARE(store.config().zoom, 1.2);

        // Half-saved: not TOML. The last good settings stay.
        QVERIFY(Support::write(path, "[window\nzoom = 0.9\n"));
        QTRY_VERIFY(!store.problems().isEmpty());
        QVERIFY(store.problems().constFirst().startsWith("config.toml line 1: "));
        QCOMPARE(store.config().zoom, 1.2);

        // Saved again by replacing the file, as editors do.
        QVERIFY(Support::write(path + ".new", "[window]\nzoom = 0.9\nmode = \"wide\"\n"));
        QVERIFY(QFile::remove(path));
        QVERIFY(QFile::rename(path + ".new", path));
        QTRY_COMPARE(store.config().zoom, 0.9);
        QCOMPARE(store.problems(), QStringList{"config.toml line 3: window.mode should be one of expanded, compact"});

        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(store.problems().isEmpty());
        QCOMPARE(store.config().zoom, 1.0);
        QVERIFY(changed.count() >= 4);
    }

    // Open Configuration File's first file: as it is, it says nothing; with
    // every "# " taken away, it says every setting there is, at its default.
    void theExampleHasEverySettingAtItsDefault() {
        const QByteArray example = Config::example();
        QVERIFY(!example.isEmpty());
        QStringList problems;
        Config::parse(example, &problems);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));

        static const QRegularExpression setting(QStringLiteral("^# ((?:\\[\\[[a-z.]+\\]\\])|(?:[a-z_]+ = .*))$"));
        QStringList lines;
        for (const QString &line : QString::fromUtf8(example).split('\n')) {
            const QRegularExpressionMatch match = setting.match(line);
            lines << (match.hasMatch() ? match.captured(1) : line);
        }
        const QByteArray uncommented = lines.join('\n').toUtf8();
        const Config config = Config::parse(uncommented, &problems);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
        const Config defaults;
#define SAME(field) QVERIFY2(config.field == defaults.field, #field)
        SAME(zoom); SAME(mode); SAME(keepVisibleOnFocusLoss); SAME(popToRootTimeout); SAME(escape);
        SAME(sensitivity); SAME(rootFilter); SAME(navigation); SAME(bookmarks);
        SAME(exchangeRates); SAME(remToPx); SAME(workHoursPerDay); SAME(clock);
        SAME(clipboardHistory); SAME(clipboardKeep); SAME(clipboardIgnore);
        SAME(filesIndex); SAME(filesHidden); SAME(filesIgnore); SAME(filesInRoot);
        SAME(selectionCopyFallback);
        SAME(translate); SAME(translateInline); SAME(translateLanguage); SAME(translateSecond);
        SAME(ai); SAME(aiProvider); SAME(aiModel); SAME(aiUrl); SAME(aiEffort); SAME(aiFallback);
        SAME(notes); SAME(notesFolder); SAME(notesFile);
        SAME(passwords); SAME(passwordsManager); SAME(passwordsStore); SAME(passwordsClearAfter); SAME(passwordsLockAfter);
        SAME(screenGap); SAME(windowGap);
#undef SAME
        // The examples of lists and words, which have no default.
        QCOMPARE(config.aiCommands.size(), 1);
        QCOMPARE(config.links.size(), 1);
        QCOMPARE(config.aliases.size(), 1);

        // And it has every one, as a key of its own section.
        const toml::table read = toml::parse(std::string_view(uncommented.constData(), size_t(uncommented.size())));
        const QStringList names = Config::settingNames();
        QVERIFY(names.contains("window.zoom"));
        QVERIFY(names.contains("ai.commands.prompt"));
        QVERIFY(names.contains("links.url"));
        QVERIFY(!names.contains("ai.commands"));
        QVERIFY(!names.contains("files.folders"));
        for (QString name : names) {
            name.replace(QLatin1String("ai.commands."), QLatin1String("ai.commands[0]."));
            name.replace(QRegularExpression(QStringLiteral("^links\\.")), QStringLiteral("links[0]."));
            QVERIFY2(read.at_path(name.toStdString()), qPrintable(name + " is not in the example"));
        }
    }

    void theExampleIsWrittenPrivately() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago/config.toml";
        QString error;
        QVERIFY2(Config::writeExample(path, &error), qPrintable(error));
        QCOMPARE(Support::read(path), Config::example());
        // 0600: the owner reads and writes it, nobody else anything.
        const QFileDevice::Permissions file = QFileInfo(path).permissions();
        QCOMPARE(file & 0x7077, QFile::ReadOwner | QFile::WriteOwner);
        QCOMPARE(QFileInfo(dir.path() + "/omago").permissions() & 0x0077, QFileDevice::Permissions());
    }
};

QTEST_GUILESS_MAIN(ConfigTests)
#include "config_tests.moc"
