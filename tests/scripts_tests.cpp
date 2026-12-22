#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include "scripts.h"
#include "support.h"

namespace {

// omacast's golden script (tests/script-commands.test.js), as it is.
const QString SwitchDisplay = QStringLiteral(
    "#!/bin/bash\n"
    "# @raycast.schemaVersion 1\n"
    "# @raycast.title Switch SwitchDisplay\n"
    "# @raycast.mode silent\n"
    "# @raycast.icon \U0001F5A5\uFE0F\n"
    "# @raycast.argument1 { \"type\": \"dropdown\", \"placeholder\": \"Input\", \"data\": [{\"title\": \"Mac mini\", \"value\": "
    "\"x0091\"}, {\"title\": \"MacBook Pro\", \"value\": \"x00d0\"}] }\n"
    "# @raycast.argument2 { \"type\": \"text\", \"placeholder\": \"Note\", \"optional\": true, \"percentEncoded\": true }\n"
    "echo \"$1\"");

Scripts::Command parsed(const QString &text, const QString &path) {
    const Scripts::Parsed result = Scripts::parse(text, path);
    if (!result.command)
        qWarning("%s", qPrintable(result.error));
    return result.command.value_or(Scripts::Command());
}

bool executable(const QString &path, const QByteArray &contents, bool run = true) {
    if (!Support::write(path, contents))
        return false;
    return QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | (run ? QFile::ExeOwner : QFile::Permissions()));
}

} // namespace

// Script Commands' headers, arguments and results, with omacast's cases,
// then Omago's own headers.
class ScriptsTests : public QObject {
    Q_OBJECT

private slots:
    void headersParseIntoACommandWithItsArguments() {
        const Scripts::Command command = parsed(SwitchDisplay, "/home/u/.config/omago/scripts/display.sh");
        QCOMPARE(command.title, QString("Switch SwitchDisplay"));
        QCOMPARE(command.mode, QString("silent"));
        // The folder's name, title-cased.
        QCOMPARE(command.packageName, QString("Scripts"));
        QCOMPARE(command.cwd, QString("/home/u/.config/omago/scripts/."));
        QCOMPARE(command.arguments.size(), 2);
        QCOMPARE(command.arguments[0].name, QString("argument1"));
        QCOMPARE(command.arguments[0].type, QString("dropdown"));
        QVERIFY(command.arguments[0].required);
        QCOMPARE(command.arguments[1].name, QString("argument2"));
        QCOMPARE(command.arguments[1].type, QString("text"));
        QVERIFY(!command.arguments[1].required);
        QCOMPARE(command.arguments[0].options.value(0).title, QString("Mac mini"));
        QCOMPARE(command.arguments[0].options.value(0).value, QString("x0091"));

        const RootSearch::Candidate c = Scripts::candidate(command);
        QCOMPARE(c.kind, QString("script"));
        QCOMPARE(c.id, QString("script:/home/u/.config/omago/scripts/display.sh"));
        QCOMPARE(c.glyph, QString("\U0001F5A5\uFE0F"));
        QCOMPARE(c.subtitle, QString("Scripts"));
    }

    void otherCommentStylesKeyCaseAndModes() {
        const QString js = "// @raycast.schemaVersion 1\n// @raycast.Title Hi\n// @raycast.mode full-output\n"
                           "// @raycast.currentDirectoryPath ../x\n// @raycast.needsConfirmation true";
        const Scripts::Command command = parsed(js, "/a/b/hi.js");
        QCOMPARE(command.title, QString("Hi"));
        QCOMPARE(command.mode, QString("fullOutput"));
        QCOMPARE(command.cwd, QString("/a/b/../x"));
        QVERIFY(command.needsConfirmation);
        // Inline needs a refresh time; without one it is compact.
        QCOMPARE(parsed("# @raycast.schemaVersion 1\n# @raycast.title T\n# @raycast.mode inline", "/a/t").mode, QString("compact"));
        const Scripts::Command clock =
            parsed("# @raycast.schemaVersion 1\n# @raycast.title T\n# @raycast.mode inline\n# @raycast.refreshTime 5m", "/a/t");
        QCOMPARE(clock.mode, QString("inline"));
        QCOMPARE(clock.refreshSeconds, 300);
        // Never more often than every ten seconds.
        QCOMPARE(parsed("# @raycast.schemaVersion 1\n# @raycast.title T\n# @raycast.mode inline\n# @raycast.refreshTime 1s", "/a/t")
                     .refreshSeconds,
                 10);
    }

    void invalidHeadersAreReported() {
        QVERIFY(Scripts::parse("# @raycast.title T\n# @raycast.mode silent", "/a").error.contains("schemaVersion"));
        QVERIFY(Scripts::parse("# @raycast.schemaVersion 1\n# @raycast.mode silent", "/a").error.contains("title"));
        QVERIFY(Scripts::parse("# @raycast.schemaVersion 1\n# @raycast.title T\n# @raycast.mode loud", "/a").error.contains("mode"));
        QVERIFY(Scripts::parse("# @raycast.schemaVersion 1\n# @raycast.title T\n# @raycast.mode silent\n# @raycast.argument1 {nope", "/a")
                    .error.contains("JSON"));
        QVERIFY(Scripts::parse("# @omago.output files", "/a").error.contains("output"));
    }

    void preparingChecksRequiredArgumentsAndDropdownValuesAndPercentEncodes() {
        const Scripts::Command command = parsed(SwitchDisplay, "/s/display.sh");
        QCOMPARE(Scripts::prepare(command, {}).index, 0);
        const Scripts::Run unknown = Scripts::prepare(command, {{"argument1", "x9999"}});
        QCOMPARE(unknown.index, 0);
        QVERIFY(unknown.error.contains("x9999"));
        QCOMPARE(Scripts::prepare(command, {{"argument1", "x00d0"}}).arguments, (QStringList{"x00d0", ""}));
        QCOMPARE(Scripts::prepare(command, {{"argument1", "x00d0"}, {"argument2", "a b"}}).arguments,
                 (QStringList{"x00d0", "a%20b"}));
        QVERIFY(Scripts::prepare(command, {{"argument1", "x00d0"}}).error.isEmpty());
    }

    void dropdownCyclingWrapsBothWays() {
        const RootSearch::Argument dropdown = parsed(SwitchDisplay, "/s/d").arguments[0];
        QCOMPARE(Scripts::cycleOption(dropdown, "", 1), QString("x0091"));
        QCOMPARE(Scripts::cycleOption(dropdown, "", -1), QString("x00d0"));
        QCOMPARE(Scripts::cycleOption(dropdown, "x00d0", 1), QString("x0091"));
        QCOMPARE(Scripts::cycleOption(dropdown, "x0091", -1), QString("x00d0"));
        QCOMPARE(Scripts::optionTitle(dropdown, "x00d0"), QString("MacBook Pro"));
    }

    void theResultIsTheLastNonEmptyLineWithoutColours() {
        Scripts::Command command;
        command.title = "T";
        Scripts::Result done = Scripts::outcome(command, 0, "one\n\x1b[32mDone\x1b[0m\n\n");
        QVERIFY(!done.failure);
        QCOMPARE(done.title, QString("Done"));
        done = Scripts::outcome(command, 2, "oops\n");
        QVERIFY(done.failure);
        QCOMPARE(done.title, QString("oops"));
        QCOMPARE(Scripts::outcome(command, 1, "").title, QString("T failed (exit 1)"));
        QCOMPARE(Scripts::outcome(command, 0, "").title, QString("T finished"));
        // A progress line redrawn in place reads as its last state.
        QCOMPARE(Scripts::lastLine("10%\r50%\r100%\n"), QString("100%"));
    }

    // Omago's own: no headers needed, text on stdin, text or rows out.
    void omagosOwnHeaders() {
        const Scripts::Command plain = parsed("#!/bin/sh\necho hi\n", "/c/omago/scripts/resize-images.sh");
        QCOMPARE(plain.title, QString("Resize Images"));
        QCOMPARE(plain.mode, QString("compact"));
        QVERIFY(plain.arguments.isEmpty());

        const Scripts::Command upper = parsed("#!/bin/sh\n# @omago.name Upper Case\n# @omago.input stdin-required\n"
                                              "# @omago.placeholder Some text\n# @omago.output text\ntr a-z A-Z\n",
                                              "/c/upper");
        QCOMPARE(upper.title, QString("Upper Case"));
        QCOMPARE(upper.output, QString("text"));
        QVERIFY(upper.stdinInput);
        QCOMPARE(upper.arguments.size(), 1);
        QCOMPARE(upper.arguments[0].name, Scripts::InputArgument);
        QCOMPARE(upper.arguments[0].placeholder, QString("Some text"));
        QVERIFY(upper.arguments[0].required);
        // What is typed goes on stdin, never into the arguments.
        const Scripts::Run run = Scripts::prepare(upper, {{Scripts::InputArgument, "  hello there "}});
        QVERIFY(run.arguments.isEmpty());
        QCOMPARE(run.input, QByteArray("hello there"));

        // Raycast's headers with Omago's beside them: Omago's win.
        const Scripts::Command both = parsed("# @raycast.schemaVersion 1\n# @raycast.title Raycast's\n# @raycast.mode compact\n"
                                             "# @omago.title Omago's\n# @omago.input stdin\n# @raycast.argument1 {\"placeholder\": \"A\"}",
                                             "/c/both");
        QCOMPARE(both.title, QString("Omago's"));
        QCOMPARE(both.arguments.size(), 2);
        QVERIFY(!both.arguments[1].required);

        // A script filter takes the query, and nothing else.
        const Scripts::Command filter = parsed("# @omago.output items\n# @omago.argument1 {\"placeholder\": \"A\"}", "/c/gh-prs");
        QCOMPARE(filter.output, QString("items"));
        QVERIFY(filter.arguments.isEmpty());
        QVERIFY(filter.stdinInput);
        QCOMPARE(Scripts::candidate(filter).typeLabel, QString("Script Filter"));
    }

    void theScanFindsExecutableScriptsOnlyAndKeepsTheirHeaders() {
        QTemporaryDir dir;
        QVERIFY(executable(dir.path() + "/display.sh", SwitchDisplay.toUtf8()));
        QVERIFY(executable(dir.path() + "/plain.sh", SwitchDisplay.toUtf8(), false));
        QVERIFY(executable(dir.path() + "/x.template.sh", SwitchDisplay.toUtf8()));
        QVERIFY(executable(dir.path() + "/empty.sh", ""));
        QVERIFY(executable(dir.path() + "/broken.sh", "# @raycast.schemaVersion 1\n# @raycast.mode silent\n"));
        QVERIFY(QDir(dir.path()).mkdir("sub"));
        const Scripts::Scan scan = Scripts::scan(dir.path());
        QCOMPARE(scan.commands.size(), 1);
        QCOMPARE(scan.commands[0].title, QString("Switch SwitchDisplay"));
        QCOMPARE(scan.problems, QStringList{"broken.sh: needs @raycast.title"});
    }

    void theCommandLineRunsTheScriptFromItsFolderWithItsArguments() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("bin"));
        QVERIFY(executable(dir.path() + "/bin/s.sh", "#!/bin/bash\necho \"$PWD|$1|$2|$#\"; echo err >&2; cat\n"));
        const Scripts::Command command = parsed(
            "# @raycast.schemaVersion 1\n# @raycast.title T\n# @raycast.mode silent\n# @raycast.currentDirectoryPath ..",
            dir.path() + "/bin/s.sh");
        const QStringList line = Scripts::commandLine(command, {"x00d0", ""});
        QProcess process;
        process.start(line.first(), line.mid(1));
        QVERIFY(process.waitForStarted());
        process.write("from stdin\n");
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished());
        // From the folder it names, the errors with the output.
        QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()),
                 QDir(dir.path()).canonicalPath() + "|x00d0||2\nerr\nfrom stdin\n");
    }

    void aFiltersJsonItemsAreAlfredsScriptFilterItems() {
        const QByteArray json =
            "{\"items\":["
            "{\"uid\":\"a\",\"title\":\"Tide table\",\"subtitle\":\"TIDE-12\",\"arg\":\"TIDE-12\","
            "\"icon\":{\"path\":\"icons/bug.png\"},\"text\":{\"copy\":\"TIDE-12: Tide table\"},"
            "\"quicklookurl\":\"https://tracker.example.org/TIDE-12\"},"
            "{\"title\":\"  Two\\nlines  \",\"arg\":[\"a\",\"b\"],\"icon\":\"\xf0\x9f\x90\x9b\",\"valid\":false,"
            "\"url\":\"file:///etc/passwd\"},"
            "{\"subtitle\":\"no title\"},"
            "{\"title\":42,\"arg\":7}"
            "]}";
        const Scripts::Items items = Scripts::parseItems(json, "/s");
        QVERIFY(items.error.isEmpty());
        QVERIFY(!items.lines);
        QCOMPARE(items.items.size(), 3);
        const Scripts::Item &first = items.items[0];
        QCOMPARE(first.title, QString("Tide table"));
        QCOMPARE(first.subtitle, QString("TIDE-12"));
        QCOMPARE(first.arg, QString("TIDE-12"));
        QCOMPARE(first.uid, QString("a"));
        QCOMPARE(first.icon, QString("/s/icons/bug.png"));
        QCOMPARE(first.copy, QString("TIDE-12: Tide table"));
        QCOMPARE(first.url, QString("https://tracker.example.org/TIDE-12"));
        // One line, a list of args a line each, characters as the icon,
        // and only a web address to open.
        const Scripts::Item &second = items.items[1];
        QCOMPARE(second.title, QString("Two lines"));
        QCOMPARE(second.arg, QString("a\nb"));
        QCOMPARE(second.glyph, QString::fromUtf8("🐛"));
        QVERIFY(!second.valid);
        QCOMPARE(second.url, QString());
        QCOMPARE(items.items[2].title, QString("42"));
        QCOMPARE(items.items[2].arg, QString("7"));

        // What a row does with it: an invalid one only copies.
        Scripts::Command command;
        command.path = "/s/issues.sh";
        command.icon = "🔎";
        const RootSearch::Candidate row = Scripts::itemCandidate(first, 0, command);
        QCOMPARE(row.id, QString("script-item:0"));
        QCOMPARE(row.kind, QString("script-item"));
        QCOMPARE(row.payload, QString("TIDE-12"));
        QCOMPARE(row.copy, QString("TIDE-12: Tide table"));
        QCOMPARE(row.glyph, QString());
        const RootSearch::Candidate invalid = Scripts::itemCandidate(second, 1, command);
        QCOMPARE(invalid.payload, QString());
        QCOMPARE(invalid.copy, QString("a\nb"));
        const RootSearch::Candidate plain = Scripts::itemCandidate(Scripts::Item{"Title", {}, {}, {}, {}, {}, {}, {}, true}, 2,
                                                                   command);
        QCOMPARE(plain.copy, QString("Title"));
        QCOMPARE(plain.glyph, QString::fromUtf8("🔎"));
    }

    void aFiltersOutputMayBeAListOrLinesAndSaysWhatIsWrong() {
        QCOMPARE(Scripts::parseItems("[{\"title\":\"One\"},{\"title\":\"Two\"}]", "/").items.size(), 2);
        QVERIFY(Scripts::parseItems("{\"items\": [", "/").error.startsWith("The script printed no valid JSON"));
        const Scripts::Items lines = Scripts::parseItems("\x1b[1mharbour\x1b[0m\n\n  lighthouse.local \n", "/");
        QVERIFY(lines.lines);
        QCOMPARE(lines.items.size(), 2);
        QCOMPARE(lines.items[0].title, QString("harbour"));
        QCOMPARE(lines.items[1].arg, QString("lighthouse.local"));
        QByteArray many;
        for (int i = 0; i < Scripts::MaxItems + 10; ++i)
            many += QByteArray::number(i) + '\n';
        QCOMPARE(Scripts::parseItems(many, "/").items.size(), Scripts::MaxItems);
    }
};

QTEST_GUILESS_MAIN(ScriptsTests)
#include "scripts_tests.moc"
