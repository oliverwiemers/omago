#include <QtTest>

#include "item.h"
#include "matcher.h"

namespace {

int score(const QString &query, const QString &name) { return Matcher::match(query, name).score; }

QList<int> positions(const QString &query, const QString &name) { return Matcher::match(query, name).positions; }

Item app(const QString &title, const QStringList &keys = {}) {
    Item item;
    item.kind = Item::App;
    item.id = "app:" + title.toLower();
    item.title = title;
    item.keys = keys;
    return item;
}

} // namespace

class MatcherTests : public QObject {
    Q_OBJECT

private slots:
    void lettersMustAppearInOrder() {
        QVERIFY(Matcher::match("sfi", "Safari").matched());
        QVERIFY(Matcher::match("fcp", "Final Cut Pro").matched());

        QVERIFY(!Matcher::match("ifs", "Safari").matched());
        QVERIFY(!Matcher::match("pcf", "Final Cut Pro").matched());
        QVERIFY(!Matcher::match("safaris", "Safari").matched());
    }

    void everyLetterNeedsAPlaceOfItsOwn() {
        QCOMPARE(positions("aa", "Safari"), QList<int>({1, 3}));
        QVERIFY(!Matcher::match("aaa", "Safari").matched());
    }

    void aNameThatDoesNotFitScoresNothing() {
        const Match match = Matcher::match("xyz", "Safari");
        QVERIFY(!match.matched());
        QCOMPARE(match.score, 0);
        QVERIFY(match.positions.isEmpty());
        QCOMPARE(match.key, -1);
    }

    void anEmptyQueryFitsNothing() {
        QVERIFY(!Matcher::match("", "Safari").matched());
        QVERIFY(!Matcher::match("   ", "Safari").matched());
        QVERIFY(!Matcher::match("", app("Safari", {"Web Browser"})).matched());
        QVERIFY(!Matcher::match("saf", "").matched());
    }

    void positionsMarkWhereTheLettersLanded() {
        QCOMPARE(positions("sfi", "Safari"), QList<int>({0, 2, 5}));
        QCOMPARE(positions("fcp", "Final Cut Pro"), QList<int>({0, 6, 10}));
        QCOMPARE(positions("term", "Open Terminal"), QList<int>({5, 6, 7, 8}));
    }

    void lettersLandWhereTheyScoreMost() {
        // The first "to" is inside Photo; the one that starts Tools is the
        // better reading, and the highlight has to follow it.
        QCOMPARE(positions("to", "Photo Tools"), QList<int>({6, 7}));
        QCOMPARE(positions("ff", "FireFox"), QList<int>({0, 4}));
    }

    void wordStartsBeatLettersInsideWords() {
        QVERIFY(score("dt", "Dark Table") > score("dt", "Darkstable"));
        QVERIFY(score("fcp", "Final Cut Pro") > score("fcp", "Finalcutpros"));
    }

    void punctuationHumpsAndDigitsStartWordsToo() {
        QVERIFY(score("fb", "foo-bar") > score("fb", "fooxbar"));
        QVERIFY(score("fb", "foo_bar") > score("fb", "fooxbar"));
        QVERIFY(score("fb", "foo.bar") > score("fb", "fooxbar"));
        QVERIFY(score("fb", "foo2bar") > score("fb", "fooxbar"));
        QVERIFY(score("fb", "fooBar") > score("fb", "foobar"));
        QVERIFY(score("ff", "FireFox") > score("ff", "Firefox"));
    }

    void lettersInARowBeatScatteredOnes() {
        // Both names hold "ode" away from any word start; only Decoder holds
        // it in one piece.
        QCOMPARE(positions("ode", "Decoder"), QList<int>({3, 4, 5}));
        QCOMPARE(positions("ode", "Modules"), QList<int>({1, 2, 5}));
        QVERIFY(score("ode", "Decoder") > score("ode", "Modules"));
    }

    void aFitNearTheStartBeatsOneFurtherIn() {
        QVERIFY(score("saf", "My Safari Tab") > score("saf", "My Tab Safari"));
    }

    void exactBeatsPrefixBeatsWordStartBeatsInside() {
        const int exact = score("term", "Term");
        const int prefix = score("term", "Terminal");
        const int wordStart = score("term", "Open Terminal");
        const int inside = score("term", "Determine");

        QVERIFY(exact > prefix);
        QVERIFY(prefix > wordStart);
        QVERIFY(wordStart > inside);
        QVERIFY(inside > 0);
    }

    void theShorterNameWinsBetweenEqualFits() {
        QVERIFY(score("fire", "Firefox") > score("fire", "Firefox Developer Edition"));
    }

    void caseDoesNotMatter() {
        QCOMPARE(score("TERM", "terminal"), score("term", "terminal"));
        QCOMPARE(score("term", "TERMINAL"), score("term", "terminal"));
        QCOMPARE(score("SAFARI", "safari"), score("safari", "Safari"));
        QCOMPARE(positions("SFI", "safari"), QList<int>({0, 2, 5}));

        // Letters beyond ASCII fold too, which German app names need.
        QCOMPARE(positions("über", "Übersicht"), QList<int>({0, 1, 2, 3}));
        QCOMPARE(score("ÜBER", "übersicht"), score("über", "übersicht"));
    }

    void spacesAroundTheQueryAreIgnored() {
        const Match bare = Matcher::match("saf", "Safari");
        const Match padded = Matcher::match("  saf ", "Safari");
        QCOMPARE(padded.score, bare.score);
        QCOMPARE(padded.positions, bare.positions);
    }

    void severalWordsFitInAnyOrder() {
        const Match shuffled = Matcher::match("cut final", "Final Cut Pro");
        QVERIFY(shuffled.matched());
        QCOMPARE(shuffled.positions, QList<int>({0, 1, 2, 3, 4, 6, 7, 8}));

        QVERIFY(Matcher::match("pro cut final", "Final Cut Pro").matched());
        QVERIFY(Matcher::match("p f c", "Final Cut Pro").matched());
    }

    void everyWordOfTheQueryHasToFit() {
        QVERIFY(!Matcher::match("final xyz", "Final Cut Pro").matched());
        QVERIFY(!Matcher::match("xyz final", "Final Cut Pro").matched());
        QVERIFY(Matcher::match("final xyz", "Final Cut Pro").positions.isEmpty());
    }

    void wordsInTheNamesOwnOrderBeatTheSameWordsShuffled() {
        const int asWritten = score("final cut", "Final Cut Pro");
        const int shuffled = score("cut final", "Final Cut Pro");
        QVERIFY(asWritten > shuffled);
        QVERIFY(shuffled > 0);
    }

    void wordsThatShareLettersHighlightEachOnce() {
        // "cut" and "cu" both land on the Cut of the name; a position listed
        // twice would be highlighted twice.
        QCOMPARE(positions("cut cu", "Final Cut Pro"), QList<int>({6, 7, 8}));
    }

    void aTitleFitLeavesTheKeyUnset() {
        const Match match = Matcher::match("fire", app("Firefox", {"Web Browser", "Internet"}));
        QVERIFY(match.matched());
        QCOMPARE(match.key, -1);
        QCOMPARE(match.positions, QList<int>({0, 1, 2, 3}));
        QCOMPARE(match.score, score("fire", "Firefox"));
    }

    void aHiddenKeyFitsWhenTheTitleDoesNot() {
        const Item firefox = app("Firefox", {"Web Browser", "Internet"});

        const Match browser = Matcher::match("brow", firefox);
        QVERIFY(browser.matched());
        QCOMPARE(browser.key, 0);
        // The positions are places in the key that won, not in the title.
        QCOMPARE(browser.positions, QList<int>({4, 5, 6, 7}));

        const Match internet = Matcher::match("inter", firefox);
        QVERIFY(internet.matched());
        QCOMPARE(internet.key, 1);
        QCOMPARE(internet.positions, QList<int>({0, 1, 2, 3, 4}));
    }

    void aKeyCountsALittleLessThanTheSameTitle() {
        const Match title = Matcher::match("term", app("Terminal"));
        const Match hidden = Matcher::match("term", app("Alacritty", {"Terminal"}));

        QCOMPARE(hidden.key, 0);
        QVERIFY(hidden.score < title.score);
        // Only a little less: a key is still a far better fit than a miss.
        QVERIFY(hidden.score > title.score / 2);
    }

    void theTitleWinsATieWithItsOwnKey() {
        const Match match = Matcher::match("files", app("Files", {"Files"}));
        QCOMPARE(match.key, -1);
        QCOMPARE(match.score, score("files", "Files"));
    }

    void aGoodKeyBeatsAPoorTitleFit() {
        // Alacritty holds a "t" deep inside; its key starts with one.
        const Match match = Matcher::match("t", app("Alacritty", {"Terminal"}));
        QCOMPARE(match.key, 0);
        QCOMPARE(match.positions, QList<int>({0}));
        QVERIFY(match.score > score("t", "Alacritty"));
    }

    void aQueryIsNotSpreadAcrossTitleAndKeys() {
        const Item item = app("Fire", {"Fox"});
        QVERIFY(Matcher::match("fire", item).matched());
        QVERIFY(Matcher::match("fox", item).matched());

        QVERIFY(!Matcher::match("firefox", item).matched());
        QVERIFY(!Matcher::match("fire fox", item).matched());
    }

    void aVeryLongNameIsMatchedOnItsStart() {
        const QString name = "Quarterly report " + QString(2000, 'x') + " zebra";

        const Match start = Matcher::match("report", name);
        QVERIFY(start.matched());
        QCOMPARE(start.positions, QList<int>({10, 11, 12, 13, 14, 15}));

        // Nobody types their way to the end of such a name, and looking
        // there must neither fit nor read past the part that is matched.
        QVERIFY(!Matcher::match("zebra", name).matched());
        const Match spread = Matcher::match("qx", name);
        QVERIFY(spread.matched());
        for (int position : spread.positions)
            QVERIFY(position >= 0 && position < name.size());
    }
};

QTEST_GUILESS_MAIN(MatcherTests)
#include "matcher_tests.moc"
