#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include "shell.h"
#include "support.h"

namespace {

bool program(const QString &path, bool executable = true) {
    if (!Support::write(path, "#!/bin/sh\n"))
        return false;
    return !executable || Support::makeExecutable(path);
}

// Runs bash as Omago would, in a made-up home, and gives what it printed.
QString bash(const QStringList &arguments, const QString &home, const QByteArray &input = QByteArray()) {
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("HOME", home);
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(home);
    process.start("bash", arguments);
    if (!process.waitForStarted())
        return QString();
    process.write(input);
    process.closeWriteChannel();
    process.waitForFinished();
    return QString::fromUtf8(process.readAllStandardOutput());
}

} // namespace

class ShellTests : public QObject {
    Q_OBJECT

private slots:
    void aCommandStartsWithTheChevron() {
        QCOMPARE(Shell::command("> ls -la "), std::optional<QString>("ls -la"));
        QCOMPARE(Shell::command(">htop"), std::optional<QString>("htop"));
        QCOMPARE(Shell::command(">"), std::optional<QString>(""));
        QCOMPARE(Shell::command("ls >"), std::nullopt);
        QCOMPARE(Shell::programWord("bto"), QString("bto"));
        QCOMPARE(Shell::programWord("git st"), QString());
    }

    void programsOnThePathAreCompletedShortestFirst() {
        QTemporaryDir dir;
        QVERIFY(program(dir.path() + "/a/lsblk"));
        QVERIFY(program(dir.path() + "/a/ls"));
        QVERIFY(program(dir.path() + "/a/lsnotes", false));
        QVERIFY(program(dir.path() + "/b/ls"));
        QVERIFY(program(dir.path() + "/b/lsof"));
        const QList<Shell::Executable> all = Shell::executables(dir.path() + "/a::" + dir.path() + "/missing:" + dir.path() + "/b");
        QStringList names;
        for (const Shell::Executable &e : Shell::complete(all, "ls"))
            names << e.name + "@" + e.folder.section('/', -1);
        // The first ls on the path wins, and what can't run isn't offered.
        QCOMPARE(names, (QStringList{"ls@a", "lsof@b", "lsblk@a"}));
        QCOMPARE(Shell::complete(all, "ls", 1).size(), 1);
        QVERIFY(Shell::complete(all, QString()).isEmpty());

        // The command's row completes to the first program it may be, and
        // the rows after it are those programs.
        const QList<RootSearch::Section> sections = Shell::sections("lsb", all);
        QCOMPARE(sections.value(0).rows.size(), 2);
        const RootSearch::Candidate run = sections[0].rows[0];
        QCOMPARE(run.id, Shell::RunId);
        QCOMPARE(run.payload, QString("lsblk"));
        QStringList actions;
        for (const RootSearch::Action &action : Shell::actions(run))
            actions << action.id + "=" + action.shortcut;
        QCOMPARE(actions, (QStringList{"run-terminal=↵", "run-background=Ctrl ↵", "complete=Tab", "copy-command=Ctrl Shift C"}));
        QCOMPARE(sections[0].rows[1].id, Shell::ExecPrefix + "lsblk");
        // Nothing typed yet runs nothing.
        QVERIFY(Shell::actions(Shell::sections(QString(), all)[0].rows[0]).isEmpty());
    }

    void theCommandGoesToBashInAFileNeverInItsArguments() {
        QTemporaryDir home;
        const QString command = "printf '%s|' \"$PWD\" it\\'s; echo \"$1\"";
        QCOMPARE(Shell::quoted("it's"), QString("'it'\\''s'"));

        // In the background: a login shell's script, from the home folder.
        const QString background = home.path() + "/background.sh";
        QVERIFY(Support::write(background, Shell::backgroundScript(background, command)));
        const QStringList line = Shell::backgroundLine(background);
        QCOMPARE(line.first(), QString("bash"));
        QVERIFY(!line.join(' ').contains("printf"));
        QCOMPARE(bash(line.mid(1), home.path()), home.path() + "|it's|\n");
        QVERIFY(!QFile::exists(background));

        // In a terminal: the rc file of an interactive shell, after the
        // user's own, so aliases work and the command is in its history.
        Support::write(home.path() + "/.bashrc", "alias greet='echo hello from an alias'\n");
        const QString terminal = home.path() + "/terminal.sh";
        QVERIFY(Support::write(terminal, Shell::terminalScript(terminal, "greet")));
        const QStringList terminalLine = Shell::terminalLine(terminal, home.path());
        QCOMPARE(terminalLine.mid(0, 3), (QStringList{"omarchy-launch-terminal", "--dir=" + home.path(), "--"}));
        QVERIFY(!terminalLine.join(' ').contains("greet"));
        const QString shown = bash(terminalLine.mid(4), home.path(), "history 3\nexit\n");
        QVERIFY2(shown.contains("hello from an alias"), qPrintable(shown));
        QVERIFY2(shown.contains("greet"), qPrintable(shown));
        QVERIFY(!QFile::exists(terminal));
    }
};

QTEST_GUILESS_MAIN(ShellTests)
#include "shell_tests.moc"
