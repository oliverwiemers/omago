#include "shell.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <algorithm>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Shell)
};

const QString TerminalGlyph = QStringLiteral(u"\uf120");

} // namespace

const QString Shell::Prefix = QStringLiteral(">");
const QString Shell::RunId = QStringLiteral("shell:run");
const QString Shell::ExecPrefix = QStringLiteral("shell:exec:");

std::optional<QString> Shell::command(const QString &query) {
    const QString trimmed = query.trimmed();
    if (!trimmed.startsWith(Prefix))
        return std::nullopt;
    return trimmed.mid(Prefix.size()).trimmed();
}

QString Shell::programWord(const QString &command) {
    for (const QChar c : command)
        if (c.isSpace())
            return QString();
    return command;
}

QList<Shell::Executable> Shell::executables(const QString &path) {
    QList<Executable> found;
    QSet<QString> seen;
    for (const QString &folder : path.split(':', Qt::SkipEmptyParts)) {
        const QDir dir(folder);
        if (!dir.exists())
            continue;
        for (const QFileInfo &info : dir.entryInfoList(QDir::Files | QDir::Executable | QDir::NoDotAndDotDot, QDir::Name)) {
            if (seen.contains(info.fileName()))
                continue;
            seen << info.fileName();
            found << Executable{info.fileName(), dir.absolutePath()};
        }
    }
    return found;
}

QList<Shell::Executable> Shell::complete(const QList<Executable> &all, const QString &word, int most) {
    if (word.isEmpty())
        return {};
    QList<Executable> matches;
    for (const Executable &executable : all)
        if (executable.name.startsWith(word))
            matches << executable;
    std::stable_sort(matches.begin(), matches.end(), [](const Executable &a, const Executable &b) {
        return a.name.size() != b.name.size() ? a.name.size() < b.name.size() : a.name < b.name;
    });
    return matches.mid(0, most);
}

QString Shell::quoted(const QString &text) {
    QString out = text;
    out.replace('\'', QStringLiteral("'\\''"));
    return '\'' + out + '\'';
}

QByteArray Shell::terminalScript(const QString &file, const QString &command) {
    return ("# Omago's `> command`: read once, then gone.\n"
            "rm -f -- " + quoted(file) + "\n"
            "[ -f ~/.bashrc ] && . ~/.bashrc\n"
            "history -s -- " + quoted(command) + "\n"
            + command + "\n").toUtf8();
}

QByteArray Shell::backgroundScript(const QString &file, const QString &command) {
    return ("# Omago's `> command`: read once, then gone.\n"
            "rm -f -- " + quoted(file) + "\n"
            "cd ~ || exit\n"
            + command + "\n").toUtf8();
}

QStringList Shell::terminalLine(const QString &file, const QString &home) {
    return {"omarchy-launch-terminal", "--dir=" + home, "--", "bash", "--rcfile", file, "-i"};
}

QStringList Shell::backgroundLine(const QString &file) { return {"bash", "-l", file}; }

RootSearch::Candidate Shell::runCandidate(const QString &command, const QList<Executable> &all) {
    RootSearch::Candidate c;
    c.id = RunId;
    c.kind = QStringLiteral("shell");
    c.glyph = TerminalGlyph;
    c.typeLabel = Text::tr("Shell Command");
    c.alwaysMatching = true;
    if (command.isEmpty()) {
        c.title = Text::tr("Run a Shell Command");
        c.subtitle = Text::tr("Type a command after >");
        return c;
    }
    c.title = command;
    c.target = command;
    for (const Executable &executable : complete(all, programWord(command), 1))
        if (executable.name != command)
            c.payload = executable.name;
    return c;
}

RootSearch::Candidate Shell::executableCandidate(const Executable &executable) {
    RootSearch::Candidate c;
    c.id = ExecPrefix + executable.name;
    c.kind = QStringLiteral("shell");
    c.title = executable.name;
    c.subtitle = executable.folder;
    c.glyph = TerminalGlyph;
    c.typeLabel = Text::tr("Program");
    c.target = executable.name;
    c.alwaysMatching = true;
    return c;
}

QList<RootSearch::Action> Shell::actions(const RootSearch::Candidate &candidate) {
    if (candidate.target.isEmpty())
        return {};
    QList<RootSearch::Action> list{
        {"run-terminal", Text::tr("Run in Terminal"), "↵", "primary", TerminalGlyph},
        {"run-background", Text::tr("Run and Show Output"), "Ctrl ↵", "primary", QStringLiteral(u"\uf15c")},
    };
    // A program's name goes into the search, to add its arguments to.
    if (candidate.id.startsWith(ExecPrefix) || !candidate.payload.isEmpty())
        list << RootSearch::Action{"complete", Text::tr("Complete"), "Tab", "primary", QStringLiteral(u"\uf061")};
    list << RootSearch::Action{"copy-command", Text::tr("Copy Command"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5")};
    return list;
}

QList<RootSearch::Section> Shell::sections(const QString &command, const QList<Executable> &all) {
    RootSearch::Section section;
    section.id = QStringLiteral("shell");
    section.title = Text::tr("Shell");
    section.rows << runCandidate(command, all);
    for (const Executable &executable : complete(all, programWord(command)))
        if (executable.name != command)
            section.rows << executableCandidate(executable);
    return {section};
}
