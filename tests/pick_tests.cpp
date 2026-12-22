#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QtTest>

#include "client.h"
#include "pick.h"
#include "support.h"

namespace {

QStringList titles(const QList<RootSearch::Section> &sections) {
    QStringList list;
    for (const RootSearch::Section &section : sections)
        for (const RootSearch::Candidate &row : section.rows)
            list << row.title;
    return list;
}

QString idOf(const Pick::List &list, const QString &title) {
    for (const RootSearch::Candidate &row : list.sections(QString()).value(0).rows)
        if (row.title == title)
            return row.id;
    return QString();
}

Pick::Request request(const QStringList &lines, bool multi = false) {
    Pick::Request r;
    r.lines = lines;
    r.multi = multi;
    return r;
}

} // namespace

class PickTests : public QObject {
    Q_OBJECT

private slots:
    void theClientSendsTheOptionsAndTheLines() {
        QString error;
        const QStringList words = Client::pickWords({"--prompt", "Branch", "--multi"}, "main\r\n\n  \nfix/one\n", "/work", &error);
        QVERIFY(error.isEmpty());
        // The folder only matters for files.
        QCOMPARE(words, (QStringList{"pick", "Branch", "text", "multi", "", "main", "fix/one"}));
        QCOMPARE(Client::pickWords({"-f", "-p", "File"}, "a.txt", "/work", &error),
                 (QStringList{"pick", "File", "files", "one", "/work", "a.txt"}));

        const auto back = Pick::fromWords(words);
        QVERIFY(back);
        QCOMPARE(back->prompt, QString("Branch"));
        QVERIFY(back->multi);
        QVERIFY(!back->files);
        QCOMPARE(back->lines, (QStringList{"main", "fix/one"}));

        // Nothing to pick from is no pick, and says nothing.
        QVERIFY(Client::pickWords({}, "\n \n", "/work", &error).isEmpty());
        QVERIFY(error.isEmpty());
        QVERIFY(!Pick::fromWords({"pick", "", "text", "one", ""}));
        // An option it doesn't take says which.
        QVERIFY(Client::pickWords({"--sideways"}, "a", "/work", &error).isEmpty());
        QCOMPARE(error, QString("pick takes --prompt <text>, --files and --multi, not '--sideways'"));
        QVERIFY(Client::pickWords({"--prompt"}, "a", "/work", &error).isEmpty());
        QVERIFY(error.contains("'--prompt'"));
    }

    void theLinesAreListedInOrderAndRankedForAQuery() {
        const Pick::List list(request({"main", "feature/script-filters", "fix/focus", "release/0.2"}), "/home/ada");
        QCOMPARE(titles(list.sections(QString())), (QStringList{"main", "feature/script-filters", "fix/focus", "release/0.2"}));
        const QStringList found = titles(list.sections("filt"));
        QCOMPARE(found.value(0), QString("feature/script-filters"));
        QVERIFY(!found.contains("main"));
        QVERIFY(titles(list.sections("zzz")).isEmpty());
    }

    void oneLineIsPickedAsItWasGiven() {
        const Pick::List list(request({"  spaced out  ", "b"}), "/home/ada");
        const QString id = idOf(list, "  spaced out  ");
        QCOMPARE(list.picked(id), QStringList{"  spaced out  "});
        const QList<RootSearch::Action> actions = list.actions(id);
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions[0].id, QString("pick"));
        QCOMPARE(actions[0].title, QString("Pick"));
        // One line at a time: nothing to mark.
        Pick::List single(request({"a", "b"}), "/home/ada");
        QVERIFY(!single.toggle(idOf(single, "a")));
        QVERIFY(!list.candidate("pick:9"));
        QVERIFY(list.picked("pick:9").isEmpty());
    }

    void severalAreMarkedAndPickedInTheirOrder() {
        Pick::List list(request({"one", "two", "three"}, true), "/home/ada");
        QCOMPARE(list.actions(idOf(list, "three")).value(1).id, QString("pick-mark"));
        QCOMPARE(list.actions(idOf(list, "three")).value(1).title, QString("Mark"));
        QVERIFY(list.toggle(idOf(list, "three")));
        QVERIFY(list.toggle(idOf(list, "one")));
        QCOMPARE(list.marked(), 2);
        QVERIFY(list.candidate(idOf(list, "one"))->checked);
        QVERIFY(!list.candidate(idOf(list, "two"))->checked);
        QCOMPARE(list.sections(QString()).value(0).rows.value(2).checked, true);
        QCOMPARE(list.actions(idOf(list, "three")).value(1).title, QString("Unmark"));
        QCOMPARE(list.actions(idOf(list, "two")).value(0).title, QString("Pick 2 Marked"));
        // ↵ on any line picks the marked ones, in the order they came.
        QCOMPARE(list.picked(idOf(list, "two")), (QStringList{"one", "three"}));
        QVERIFY(list.toggle(idOf(list, "one")));
        QCOMPARE(list.picked(idOf(list, "two")), QStringList{"three"});
    }

    void filesShowTheirNameFolderAndKind() {
        QTemporaryDir home;
        QVERIFY(Support::write(home.path() + "/work/notes.md", "# Notes\n"));
        QVERIFY(QDir().mkpath(home.path() + "/work/src"));
        Pick::Request r;
        r.files = true;
        r.folder = home.path() + "/work";
        r.lines = {"notes.md", "src", "~/work/notes.md", "/etc/hostname", "gone/"};
        const Pick::List list(r, home.path());
        const QList<RootSearch::Candidate> rows = list.sections(QString()).value(0).rows;
        QCOMPARE(rows.size(), 5);
        QCOMPARE(rows[0].title, QString("notes.md"));
        QCOMPARE(rows[0].subtitle, QString("~/work"));
        QCOMPARE(rows[0].typeLabel, QString("File"));
        QCOMPARE(rows[0].icon, QString("text-markdown"));
        QCOMPARE(rows[1].title, QString("src"));
        QCOMPARE(rows[1].typeLabel, QString("Folder"));
        QCOMPARE(rows[1].icon, QString("folder"));
        QCOMPARE(rows[2].subtitle, QString("~/work"));
        QCOMPARE(rows[3].subtitle, QString("/etc"));
        // A trailing slash says it is a folder, there or not.
        QCOMPARE(rows[4].title, QString("gone"));
        QCOMPARE(rows[4].typeLabel, QString("Folder"));
        // What is picked is the line as it came, not the path made of it.
        QCOMPARE(list.picked(rows[2].id), QStringList{"~/work/notes.md"});
        // The folder is found by typing it, too.
        QCOMPARE(titles(list.sections("work/src")).value(0), QString("src"));

        QCOMPARE(Pick::path("~", "/w", "/home/ada"), QString("/home/ada"));
        QCOMPARE(Pick::path("./a/../b", "/w", "/home/ada"), QString("/w/b"));
        QCOMPARE(Pick::path("b", QString(), "/home/ada"), QString("/home/ada/b"));
    }

    void aLongListShowsItsFirstRowsAndIsSearchedQuickly() {
        QStringList lines;
        for (int i = 0; i < 20000; ++i)
            lines << QStringLiteral("item %1 of the long list").arg(i);
        lines << "needle in the haystack";
        const Pick::List list(request(lines), "/home/ada");
        QCOMPARE(list.sections(QString()).value(0).rows.size(), Pick::MaxRows);
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(titles(list.sections("needle")).value(0), QString("needle in the haystack"));
        qInfo("ranked %lld lines in %lld ms", qlonglong(lines.size()), timer.elapsed());
    }
};

QTEST_GUILESS_MAIN(PickTests)
#include "pick_tests.moc"
