#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

#include "learning.h"
#include "support.h"

namespace {

// Noon on a fixed day, and the same time so many days later. Every time a
// test needs is one of these, so none depends on the clock or the time zone
// of the machine it runs on.
QDateTime day(int number) { return QDateTime(QDate(2025, 3, 10), QTime(12, 0), QTimeZone::UTC).addDays(number); }

void choose(Learning &learning, const QString &query, const QString &itemId, int times, const QDateTime &when = day(0)) {
    for (int i = 0; i < times; ++i)
        learning.recordChoice(query, itemId, when);
}

} // namespace

class LearningTests : public QObject {
    Q_OBJECT

private slots:
    void aChoiceTeachesItsQuery() {
        Learning learning;
        QCOMPARE(learning.queryBoost("fc", "app:finalcut"), 0);

        learning.recordChoice("fc", "app:finalcut", day(0));
        QVERIFY(learning.queryBoost("fc", "app:finalcut") > 0);
        QCOMPARE(learning.queryBoost("fc", "app:facetime"), 0);
        QCOMPARE(learning.queryBoost("xy", "app:finalcut"), 0);
    }

    void aLongerQueryInheritsTheChoiceInPart() {
        Learning learning;
        learning.recordChoice("fc", "app:finalcut", day(0));

        const int exact = learning.queryBoost("fc", "app:finalcut");
        const int inherited = learning.queryBoost("fcp", "app:finalcut");
        QVERIFY(inherited > 0);
        QVERIFY(inherited < exact);
        QCOMPARE(learning.queryBoost("fcpx", "app:finalcut"), inherited);
        QCOMPARE(learning.queryBoost("fcp", "app:facetime"), 0);
    }

    void aShorterQueryLearnsNothingFromALongerOne() {
        Learning learning;
        learning.recordChoice("fcp", "app:finalcut", day(0));
        QCOMPARE(learning.queryBoost("fc", "app:finalcut"), 0);
        QCOMPARE(learning.queryBoost("f", "app:finalcut"), 0);
    }

    void aOneLetterChoiceStaysWithThatLetter() {
        Learning learning;
        learning.recordChoice("f", "app:firefox", day(0));

        QVERIFY(learning.queryBoost("f", "app:firefox") > 0);
        QCOMPARE(learning.queryBoost("fi", "app:firefox"), 0);
        QCOMPARE(learning.queryBoost("files", "app:firefox"), 0);
    }

    void inheritanceLooksPastQueriesThatCameToMeanSomethingElse() {
        Learning learning;
        learning.recordChoice("fi", "app:firefox", day(0));
        learning.recordChoice("fir", "app:firewall", day(0));

        // "fir" was taught for the firewall, yet "fi" still speaks for Firefox.
        QVERIFY(learning.queryBoost("fire", "app:firefox") > 0);
        QVERIFY(learning.queryBoost("fire", "app:firewall") > 0);
    }

    void repeatedChoicesCountMoreUpToACap() {
        Learning learning;
        int last = 0;
        for (int times = 1; times <= 5; ++times) {
            learning.recordChoice("fc", "app:finalcut", day(0));
            const int boost = learning.queryBoost("fc", "app:finalcut");
            QVERIFY2(boost > last, qPrintable(QString("choice %1").arg(times)));
            last = boost;
        }
        const int inherited = learning.queryBoost("fcp", "app:finalcut");

        choose(learning, "fc", "app:finalcut", 20);
        QCOMPARE(learning.queryBoost("fc", "app:finalcut"), last);
        QCOMPARE(learning.queryBoost("fcp", "app:finalcut"), inherited);
    }

    void anExactChoiceMadeOnceBeatsAnInheritedOneMadeOften() {
        Learning learning;
        choose(learning, "fi", "app:firefox", 20);
        learning.recordChoice("fil", "app:files", day(0));

        QVERIFY(learning.queryBoost("fil", "app:files") > learning.queryBoost("fil", "app:firefox"));
    }

    void queriesAreComparedWithoutCaseOrSpacesAround() {
        Learning learning;
        learning.recordChoice("  FC ", "app:finalcut", day(0));

        const int boost = learning.queryBoost("fc", "app:finalcut");
        QVERIFY(boost > 0);
        QCOMPARE(learning.queryBoost(" Fc  ", "app:finalcut"), boost);
    }

    void aChoiceWithoutAQueryCountsAsUseOnly() {
        Learning learning;
        learning.recordChoice("", "app:firefox", day(0));
        learning.recordChoice("   ", "app:firefox", day(0));

        QCOMPARE(learning.queryBoost("", "app:firefox"), 0);
        QCOMPARE(learning.queryBoost("fi", "app:firefox"), 0);
        QVERIFY(learning.usageBoost("app:firefox", day(0)) > 0);
        QCOMPARE(learning.favorites(10, day(0)), QStringList({"app:firefox"}));
    }

    void aChoiceWithoutAnItemIsIgnored() {
        Learning learning;
        learning.recordChoice("fc", "", day(0));

        QCOMPARE(learning.queryBoost("fc", ""), 0);
        QVERIFY(learning.favorites(10, day(0)).isEmpty());
    }

    void anItemNeverUsedGetsNoUsageBoost() {
        Learning learning;
        learning.recordChoice("fi", "app:firefox", day(0));
        QCOMPARE(learning.usageBoost("app:files", day(0)), 0);
    }

    void usageBoostGrowsWithUse() {
        Learning learning;
        choose(learning, "", "app:once", 1);
        choose(learning, "", "app:thrice", 3);
        choose(learning, "", "app:daily", 7);

        const int once = learning.usageBoost("app:once", day(0));
        const int thrice = learning.usageBoost("app:thrice", day(0));
        const int daily = learning.usageBoost("app:daily", day(0));
        QVERIFY(once > 0);
        QVERIFY(thrice > once);
        QVERIFY(daily > thrice);
    }

    void usageBoostStaysASmallNudge() {
        Learning learning;
        choose(learning, "", "app:often", 50);
        choose(learning, "", "app:always", 5000);
        learning.recordChoice("fc", "app:finalcut", day(0));

        // However often an item is used, a single choice made with the query
        // being typed has to stay the stronger signal.
        QCOMPARE(learning.usageBoost("app:always", day(0)), learning.usageBoost("app:often", day(0)));
        QVERIFY(learning.usageBoost("app:always", day(0)) < learning.queryBoost("fc", "app:finalcut"));
        QVERIFY(learning.usageBoost("app:always", day(0)) < learning.queryBoost("fcp", "app:finalcut"));
    }

    void usageBoostFadesWithTime() {
        Learning learning;
        choose(learning, "", "app:firefox", 3, day(0));

        const int sameDay = learning.usageBoost("app:firefox", day(0).addSecs(3600));
        const int thatWeek = learning.usageBoost("app:firefox", day(3));
        const int thatMonth = learning.usageBoost("app:firefox", day(14));
        const int longAgo = learning.usageBoost("app:firefox", day(90));
        QVERIFY(sameDay > thatWeek);
        QVERIFY(thatWeek > thatMonth);
        QVERIFY(thatMonth > longAgo);
        QVERIFY(longAgo > 0);
    }

    void aNewUseMakesAnOldItemFreshAgain() {
        Learning learning;
        choose(learning, "", "app:firefox", 3, day(0));
        const int stale = learning.usageBoost("app:firefox", day(90));

        learning.recordChoice("", "app:firefox", day(90));
        QVERIFY(learning.usageBoost("app:firefox", day(90)) > stale);
    }

    void favoritesListTheMostUsedFirst() {
        Learning learning;
        choose(learning, "", "app:terminal", 2);
        choose(learning, "", "app:firefox", 5);
        choose(learning, "", "app:files", 1);

        QCOMPARE(learning.favorites(10, day(0)), QStringList({"app:firefox", "app:terminal", "app:files"}));
    }

    void favoritesStopAtTheLimit() {
        Learning learning;
        choose(learning, "", "app:terminal", 2);
        choose(learning, "", "app:firefox", 5);
        choose(learning, "", "app:files", 1);

        QCOMPARE(learning.favorites(2, day(0)), QStringList({"app:firefox", "app:terminal"}));
        QVERIFY(learning.favorites(0, day(0)).isEmpty());
        QVERIFY(Learning().favorites(10, day(0)).isEmpty());
    }

    void favoritesPutLateUseBeforeOldHabit() {
        Learning learning;
        choose(learning, "", "app:oldhabit", 3, day(0));
        choose(learning, "", "app:newcomer", 1, day(90));

        QCOMPARE(learning.favorites(10, day(90)), QStringList({"app:newcomer", "app:oldhabit"}));
    }

    void favoritesUsedAlikeComeLatestFirst() {
        Learning learning;
        learning.recordChoice("", "app:earlier", day(0));
        learning.recordChoice("", "app:later", day(0).addSecs(60));
        QCOMPARE(learning.favorites(10, day(0).addSecs(120)), QStringList({"app:later", "app:earlier"}));

        // Used alike and at the same moment, they still come in one fixed
        // order, so the list doesn't shuffle from one look to the next.
        Learning twins;
        twins.recordChoice("", "app:b", day(0));
        twins.recordChoice("", "app:a", day(0));
        twins.recordChoice("", "app:c", day(0));
        QCOMPARE(twins.favorites(10, day(0)), QStringList({"app:a", "app:b", "app:c"}));
    }

    void thePreferredActionIsTheOneLastUsed() {
        Learning learning;
        QCOMPARE(learning.preferredAction("App"), QString());

        learning.recordAction("App", "open");
        QCOMPARE(learning.preferredAction("App"), QString("open"));
        learning.recordAction("App", "reveal");
        QCOMPARE(learning.preferredAction("App"), QString("reveal"));

        // Each kind of item keeps its own.
        learning.recordAction("File", "copy-path");
        QCOMPARE(learning.preferredAction("File"), QString("copy-path"));
        QCOMPARE(learning.preferredAction("App"), QString("reveal"));
        QCOMPARE(learning.preferredAction("Folder"), QString());
    }

    void whatWasLearnedIsThereOnTheNextStart() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("learning.json");

        Learning first(path);
        choose(first, "fc", "app:finalcut", 3, day(0));
        first.recordChoice("fi", "app:firefox", day(2));
        first.recordAction("App", "reveal");
        QVERIFY(QFile::exists(path));

        const Learning second(path);
        QVERIFY(second.queryBoost("fc", "app:finalcut") > 0);
        QCOMPARE(second.queryBoost("fc", "app:finalcut"), first.queryBoost("fc", "app:finalcut"));
        QCOMPARE(second.queryBoost("fcp", "app:finalcut"), first.queryBoost("fcp", "app:finalcut"));
        QCOMPARE(second.queryBoost("fi", "app:firefox"), first.queryBoost("fi", "app:firefox"));
        // The time of each use is kept too, or old items would look fresh.
        for (int later : {2, 5, 20, 90}) {
            QCOMPARE(second.usageBoost("app:finalcut", day(later)), first.usageBoost("app:finalcut", day(later)));
            QCOMPARE(second.usageBoost("app:firefox", day(later)), first.usageBoost("app:firefox", day(later)));
        }
        QVERIFY(second.usageBoost("app:finalcut", day(2)) > second.usageBoost("app:finalcut", day(90)));
        QCOMPARE(second.favorites(10, day(2)), QStringList({"app:finalcut", "app:firefox"}));
        QCOMPARE(second.preferredAction("App"), QString("reveal"));
    }

    void theCommandsRunLatelyAreKeptLastFirst() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("learning.json");

        Learning learning(path);
        learning.recordSentence({{"app:firefox"}, "open-new", {}});
        learning.recordSentence({{"file:/notes.md", "file:/budget.ods"}, "move-to", "file:/Documents"});
        learning.recordSentence({{"link:Wikipedia"}, "open-link", {}});
        // Running one again brings it to the front rather than repeating it.
        learning.recordSentence({{"app:firefox"}, "open-new", {}});
        // Half a command is no command.
        learning.recordSentence({{}, "open", {}});
        learning.recordSentence({{"app:firefox"}, {}, {}});

        const QList<Learning::Sentence> kept = Learning(path).sentences();
        QCOMPARE(kept.size(), 3);
        QCOMPARE(kept[0].subjects, QStringList({"app:firefox"}));
        QCOMPARE(kept[0].action, QString("open-new"));
        QCOMPARE(kept[1].subjects, QStringList({"link:Wikipedia"}));
        QCOMPARE(kept[2].subjects, QStringList({"file:/notes.md", "file:/budget.ods"}));
        QCOMPARE(kept[2].action, QString("move-to"));
        QCOMPARE(kept[2].target, QString("file:/Documents"));

        // Fifty is enough to step through.
        for (int i = 0; i < 60; ++i)
            learning.recordSentence({{QString("app:%1").arg(i)}, "open", {}});
        QCOMPARE(learning.sentences().size(), 50);
        QCOMPARE(learning.sentences().constFirst().subjects, QStringList({"app:59"}));

        learning.clear();
        QVERIFY(Learning(path).sentences().isEmpty());
    }

    void aMissingFileStartsEmptyAndIsNotMade() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("learning.json");

        const Learning learning(path);
        QCOMPARE(learning.queryBoost("fc", "app:finalcut"), 0);
        QVERIFY(learning.favorites(10, day(0)).isEmpty());
        QCOMPARE(learning.preferredAction("App"), QString());
        // Looking things up is not a reason to leave a file behind.
        QVERIFY(!QFile::exists(path));
    }

    void aMissingFolderIsMadeForTheUserAlone() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("state/bonito");
        const QString path = folder + "/learning.json";

        Learning learning(path);
        learning.recordChoice("fc", "app:finalcut", day(0));
        QVERIFY(QFile::exists(path));

        // What was typed and run is private, so nobody else may look inside.
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
                                          | QFile::WriteOther | QFile::ExeOther;
        QVERIFY(!(QFileInfo(folder).permissions() & others));
        QVERIFY(Learning(path).queryBoost("fc", "app:finalcut") > 0);
    }

    void aDamagedFileStartsEmptyAndIsReplaced() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("learning.json");
        QVERIFY(Support::write(path, "{\"queries\": {\"fc\": [1, 2"));

        Learning learning(path);
        QCOMPARE(learning.queryBoost("fc", "app:finalcut"), 0);
        QVERIFY(learning.favorites(10, day(0)).isEmpty());

        learning.recordChoice("fc", "app:finalcut", day(0));
        QVERIFY(Learning(path).queryBoost("fc", "app:finalcut") > 0);
    }

    void clearForgetsEverything() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("learning.json");

        Learning learning(path);
        choose(learning, "fc", "app:finalcut", 3, day(0));
        learning.recordAction("App", "reveal");
        learning.clear();

        QCOMPARE(learning.queryBoost("fc", "app:finalcut"), 0);
        QCOMPARE(learning.queryBoost("fcp", "app:finalcut"), 0);
        QCOMPARE(learning.usageBoost("app:finalcut", day(0)), 0);
        QVERIFY(learning.favorites(10, day(0)).isEmpty());
        QCOMPARE(learning.preferredAction("App"), QString());

        // The file forgets as well, not only the running launcher.
        const Learning restarted(path);
        QCOMPARE(restarted.queryBoost("fc", "app:finalcut"), 0);
        QVERIFY(restarted.favorites(10, day(0)).isEmpty());
        QCOMPARE(restarted.preferredAction("App"), QString());
    }
};

QTEST_GUILESS_MAIN(LearningTests)
#include "learning_tests.moc"
