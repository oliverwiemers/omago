#include <QtTest>
#include <cmath>

#include "flea.h"
#include "ranker.h"

// omacast's tests/ranker.test.js, tests/frecency.test.js and the ranking part
// of tests/native-search.test.js, and the Flea engine's tests from
// search/src/engine.rs and search/tests/protocol.rs, kept as golden data.

namespace {

constexpr qint64 Now = 1800000000000;
constexpr qint64 DayMs = 86400000;

Ranker::Candidate app(const QString &title) {
    Ranker::Candidate c;
    c.id = title;
    c.type = "application";
    c.title = title;
    return c;
}

Ranker::Candidate command(const QString &id, const QString &title) {
    Ranker::Candidate c;
    c.id = id;
    c.type = "command";
    c.title = title;
    return c;
}

Ranker::Options at(qint64 nowMs, const QString &sensitivity = "medium") {
    Ranker::Options options;
    options.nowMs = nowMs;
    options.sensitivity = sensitivity;
    return options;
}

QStringList titles(const QList<Ranker::Record> &ranked) {
    QStringList out;
    for (const auto &r : ranked)
        out << r.candidate->title;
    return out;
}

QStringList ids(const QList<Ranker::Record> &ranked) {
    QStringList out;
    for (const auto &r : ranked)
        out << r.candidate->id;
    return out;
}

bool scored(const Ranker::Match &m, double score, int skipped = 0) {
    return m.kind == Ranker::Match::Scored && m.score == score && m.skipped == skipped;
}

QList<Ranker::SearchTerm> terms(const QStringList &words, qint64 at = 0) {
    QList<Ranker::SearchTerm> out;
    for (const QString &w : words)
        out << Ranker::SearchTerm{w, at};
    return out;
}

bool near(double a, double b, double eps = 1e-6) { return std::abs(a - b) < eps; }

Flea::Entry entry(const QString &title, const QString &subtitle = {}, const QStringList &alternates = {},
                  const QStringList &keywords = {}, const QString &bundleId = {}) {
    return {title, subtitle, alternates, keywords, bundleId};
}

Flea::Catalog catalog(const QList<Flea::Entry> &entries) {
    Flea::Catalog c;
    c.load(entries);
    return c;
}

bool inNameTier(std::optional<int> score) {
    return score && *score >= Flea::Name - Flea::HitSpan && *score <= Flea::Name + Flea::HitSpan;
}

} // namespace

class RankerTests : public QObject {
    Q_OBJECT

private slots:
    void normalizeLowercasesAndMarksCamelCase() {
        const auto n = Ranker::normalize("LibreOffice");
        QCOMPARE(n.text, QString("libreoffice"));
        QList<int> at;
        for (int i = 0; i < n.boundaries.size(); ++i)
            if (n.boundaries[i])
                at << i;
        QCOMPARE(at, QList<int>{5});
    }

    void transliterateFoldsDiacritics() {
        QCOMPARE(Ranker::transliterate(QString::fromUtf8("Café Ærø Straße")), QString("Cafe AEro Strasse"));
    }

    void fuzzyMatchGoldenScores() {
        QVERIFY(scored(Ranker::fuzzyMatch("Firefox", "fir"), 8));
        QVERIFY(scored(Ranker::fuzzyMatch("Firefox", "fx"), 5));
        QVERIFY(scored(Ranker::fuzzyMatch("LibreOffice Writer", "lw"), 6));
        QVERIFY(scored(Ranker::fuzzyMatch("LibreOffice Writer", "lo"), 6));
        QVERIFY(scored(Ranker::fuzzyMatch("Visual Studio Code", "vsc"), 8));
        QVERIFY(scored(Ranker::fuzzyMatch("foo-bar", "f-b"), 7));
        QVERIFY(scored(Ranker::fuzzyMatch("Font Viewer", "fir"), 6));
        QVERIFY(scored(Ranker::fuzzyMatch("LibreOffice Writer", "fir"), 5));
    }

    void fuzzyMatchExactUnmatchedAndSeparators() {
        QVERIFY(Ranker::fuzzyMatch("Firefox", "firefox").exact());
        QVERIFY(Ranker::fuzzyMatch("abc", "cba").unmatched());
        QVERIFY(Ranker::fuzzyMatch("Files", "fir").unmatched());
        QVERIFY(Ranker::fuzzyMatch("ab", "abc").unmatched());
        QVERIFY(scored(Ranker::fuzzyMatch("Firefox", "fire "), 10, 1));
        QVERIFY(Ranker::fuzzyMatch("org-gnome", "org.g", true).unmatched());
        QVERIFY(!Ranker::fuzzyMatch("org-gnome", "org.g").unmatched());
    }

    void thresholdsBySensitivity() {
        auto m = [](double score, int skipped = 0) { return Ranker::Match::scored(score, skipped); };
        QVERIFY(Ranker::passesThreshold(m(6), 3, "medium"));
        QVERIFY(!Ranker::passesThreshold(m(5), 3, "medium"));
        QVERIFY(Ranker::passesThreshold(m(5.5), 3, "medium"));
        QVERIFY(!Ranker::passesThreshold(m(5.5), 4, "medium"));
        QVERIFY(Ranker::passesThreshold(m(5.5, 1), 4, "medium"));
        QVERIFY(!Ranker::passesThreshold(m(6), 3, "high"));
        QVERIFY(Ranker::passesThreshold(m(6.5), 3, "high"));
        QVERIFY(Ranker::passesThreshold(m(-3), 3, "low"));
        QVERIFY(!Ranker::passesThreshold(m(5), 3));
        QVERIFY(Ranker::passesThreshold({Ranker::Match::Exact, 0, 0}, 9, "high"));
        QVERIFY(!Ranker::passesThreshold({}, 1, "low"));
    }

    void queryFirOverRealisticApps() {
        QList<Ranker::Candidate> apps;
        for (const char *t : {"Firefox", "Files", "Fire Dragon", "Chromium", "Signal", "LibreOffice Writer", "Alacritty", "Font Viewer"})
            apps << app(t);
        QCOMPARE(titles(Ranker::rank(apps, "fir", at(Now))), (QStringList{"Fire Dragon", "Firefox", "Font Viewer"}));
        QCOMPARE(titles(Ranker::rank(apps, "fir", at(Now, "high"))), (QStringList{"Fire Dragon", "Firefox"}));
        apps[0].frecency = 101;
        QCOMPARE(titles(Ranker::rank(apps, "fir", at(Now))), (QStringList{"Firefox", "Fire Dragon", "Font Viewer"}));
    }

    void aliases() {
        QCOMPARE(Ranker::aliasMatch("ff", "ff"), Ranker::AliasMatch::Exact);
        QCOMPARE(Ranker::aliasMatch("ffx", "ff"), Ranker::AliasMatch::Prefix);
        QCOMPARE(Ranker::aliasMatch("f", "ff"), Ranker::AliasMatch::Unmatched);
        QList<Ranker::Candidate> items{app("Firefox"), command("c", "ff"), app("Fluffy")};
        items[0].alias = "ff";
        items[1].frecency = 500;
        QCOMPARE(titles(Ranker::rank(items, "ff", at(Now))).value(0), QString("Firefox"));
        QList<Ranker::Candidate> prefix{app("Fluffy Forest"), command("x", "Xylophone")};
        prefix[1].alias = "flu";
        QCOMPARE(titles(Ranker::rank(prefix, "fl", at(Now))), (QStringList{"Xylophone", "Fluffy Forest"}));
    }

    void searchTerms() {
        const auto browser = terms({"browser"}, Now - DayMs);
        auto kind = [&](const QString &q, double frecency, qint64 openedAt) {
            return Ranker::searchTermMatch(browser, q, frecency, openedAt, Now);
        };
        QCOMPARE(kind("browser", 101, Now - DayMs).kind, Ranker::TermMatch::Exact);
        QCOMPARE(kind("brow", 101, Now - DayMs).kind, Ranker::TermMatch::Prefix);
        QCOMPARE(kind("browsers!", 101, Now - DayMs).kind, Ranker::TermMatch::Overbounds);
        QCOMPARE(kind("browsers!", 101, Now - DayMs).count, 2);
        QCOMPARE(kind("browser1234", 101, Now - DayMs).kind, Ranker::TermMatch::None);
        QCOMPARE(kind("browser", 1, Now - DayMs).kind, Ranker::TermMatch::None);
        QCOMPARE(kind("browser", 101, Now - 18 * DayMs).kind, Ranker::TermMatch::None);

        QList<Ranker::Candidate> items{app("Firefox"), app("Web Builder")};
        items[0].subtitle = "Web Browser";
        items[0].frecency = 101;
        items[0].openedAt = Now - DayMs;
        items[0].searchTerms = terms({"web"});
        QCOMPARE(titles(Ranker::rank(items, "web", at(Now))), (QStringList{"Firefox", "Web Builder"}));
        items[0].openedAt = Now - 18 * DayMs;
        QCOMPARE(titles(Ranker::rank(items, "web", at(Now))), (QStringList{"Web Builder", "Firefox"}));
    }

    void overboundsOfThreeBeatsABetterTitle() {
        QList<Ranker::Candidate> items{app("Terminal"), app("Tetris")};
        items[0].frecency = 50;
        items[0].openedAt = Now - DayMs;
        items[0].searchTerms = terms({"te"});
        QCOMPARE(titles(Ranker::rank(items, "tetr", at(Now))), QStringList{"Tetris"});

        QList<Ranker::Candidate> items2{app("Kitty"), app("Tetris")};
        items2[0].keywords = {"terminal"};
        items2[0].frecency = 50;
        items2[0].openedAt = Now - DayMs;
        items2[0].searchTerms = terms({"t"});
        QCOMPARE(titles(Ranker::rank(items2, "term", at(Now))), QStringList{"Kitty"});

        QList<Ranker::Candidate> items3 = items2;
        items3[1] = app("Termius");
        QCOMPARE(titles(Ranker::rank(items3, "term", at(Now))), (QStringList{"Kitty", "Termius"}));
    }

    void titleBoostForWholeWords() {
        const auto writer = app("LibreOffice Writer");
        QCOMPARE(Ranker::buildRecord(writer, "writer", at(Now)).titleScore, 4 + 5 * 2 + 0.5);
        QVERIFY(Ranker::wholeWordIn("LibreOffice Writer", "office"));
        QVERIFY(!Ranker::wholeWordIn("Firefox", "fire"));
        const auto notes = app("Writerly Notes App");
        QCOMPARE(Ranker::buildRecord(notes, "writer", at(Now)).titleScore, 14.0);
        const QList<Ranker::Candidate> items{notes, writer};
        QCOMPARE(titles(Ranker::rank(items, "writer", at(Now))), (QStringList{"LibreOffice Writer", "Writerly Notes App"}));
    }

    void emptyQueryOrder() {
        QList<Ranker::Candidate> items{command("1", "Zeta"), app("Beta"), app("Alpha"), command("4", "Gamma"),
                                       app("Pinned Two"),    app("Pinned One"), command("7", "Hot")};
        items[3].alias = "g";
        items[4].pinPriority = 2;
        items[5].pinPriority = 1;
        items[6].type = "quicklink";
        items[6].frecency = 300;
        QCOMPARE(titles(Ranker::rank(items, "", at(Now))),
                 (QStringList{"Pinned One", "Pinned Two", "Hot", "Gamma", "Alpha", "Beta", "Zeta"}));
    }

    void exactTitlesWinInABucket() {
        const QList<Ranker::Candidate> items{app("Code Editor"), command("c", "Code")};
        QCOMPARE(titles(Ranker::rank(items, "code", at(Now))), (QStringList{"Code", "Code Editor"}));
    }

    void subtitlesCountOnlyWhenTheyDiffer() {
        auto files = app("Files");
        files.subtitle = "files";
        QVERIFY(!Ranker::buildRecord(files, "fil", at(Now)).subtitle.has_value());
        auto nautilus = app("Nautilus");
        nautilus.subtitle = "Files";
        const auto r2 = Ranker::buildRecord(nautilus, "files", at(Now));
        QVERIFY(r2.subtitleExact);
        QVERIFY(r2.isMatching);
    }

    void bundleIdsMatchOnlyWithADot() {
        auto c = app("Firefox");
        c.bundleId = "org.mozilla.firefox";
        QVERIFY(!Ranker::buildRecord(c, "mozilla", at(Now)).isMatching);
        QVERIFY(Ranker::buildRecord(c, "org.moz", at(Now)).isMatching);
    }

    void pinnedAndAlwaysMatchingBuckets() {
        QList<Ranker::Candidate> items{app("Firefox"), command("p", "Pinned Fire"), command("a", "Search Web"),
                                       command("pa", "Pinned Always")};
        items[1].pinPriority = 1;
        items[2].alwaysMatching = true;
        items[3].pinPriority = 0;
        items[3].alwaysMatching = true;
        QCOMPARE(titles(Ranker::rank(items, "fire", at(Now))),
                 (QStringList{"Pinned Fire", "Pinned Always", "Firefox", "Search Web"}));
    }

    void fleaScoresKeepAliasesLearningPinsAndFrecency() {
        QList<Ranker::Candidate> c{app("Firefox Developer Edition"), app("Firefox"), app("Unrelated")};
        c[0].id = "long";
        c[1].id = "short";
        c[2].id = "alias";
        c[2].alias = "fir";
        Flea::Hit hit;
        hit.title = 4000000;
        QHash<QString, Flea::Hit> scores{{"long", hit}, {"short", hit}};
        auto order = [&] {
            Ranker::Options options = at(1000);
            options.fleaHits = &scores;
            return ids(Ranker::rank(c, "fir", options));
        };
        QCOMPARE(order(), (QStringList{"alias", "short", "long"}));
        c[0].frecency = 100;
        QCOMPARE(order(), (QStringList{"alias", "long", "short"}));
        c[1].pinPriority = 1;
        QCOMPARE(order().value(0), QString("short"));
        c[1].pinPriority.reset();
        c[1].frecency = 100;
        QCOMPARE(order().value(1), QString("short"));
        c[0].openedAt = 1000;
        c[0].searchTerms = terms({"fir"});
        QCOMPARE(order().value(1), QString("long"));
        Flea::Hit alternate;
        alternate.alternate = 5000000;
        scores["short"] = alternate;
        Ranker::Options options = at(0);
        options.fleaHits = &scores;
        QCOMPARE(Ranker::buildRecord(c[1], "fir", options).titleMatch, Ranker::TitleMatch::Exact);
    }

    // tests/frecency.test.js

    void frecencyUnvisitedScoresOne() {
        constexpr double T = 1800000000;
        QCOMPARE(Frecency::score(std::nullopt, T), 1.0);
        QCOMPARE(Frecency::score(std::nan(""), T), 1.0);
        QCOMPARE(Frecency::score(T - 100 * 86400, T), 1.0);
    }

    void frecencyFirstVisitScores101AndHalves() {
        constexpr double T = 1800000000, Day = 86400;
        const double anchor = Frecency::visit(std::nullopt, T);
        QVERIFY(near(Frecency::score(anchor, T), 101));
        QVERIFY(near(Frecency::score(anchor, T + 10 * Day), 50.5));
        QVERIFY(near(Frecency::score(anchor, T + 20 * Day), 25.25));
        const double a2 = Frecency::visit(anchor, T + 10 * Day);
        QVERIFY(near(Frecency::score(a2, T + 10 * Day), 150.5));
        const double a3 = Frecency::visit(a2, T + 10 * Day);
        QVERIFY(near(Frecency::score(a3, T + 10 * Day), 250.5));
        QVERIFY(std::isfinite(Frecency::visit(T + 1e9 * Day, T)));
        QVERIFY(std::isfinite(Frecency::score(T + 1e9 * Day, T)));
    }

    void frecencyRecordsTerms() {
        constexpr qint64 nowMs = 1800000000000;
        auto e = Frecency::recordVisit(std::nullopt, nowMs, "  Fir ");
        QCOMPARE(e.searchTerms.size(), 1);
        QCOMPARE(e.searchTerms[0].term, QString("fir"));
        QCOMPARE(e.searchTerms[0].at, nowMs);
        QCOMPARE(e.openedAt, nowMs);
        QVERIFY(near(Frecency::score(e.anchor, 1800000000), 101));
        e = Frecency::recordVisit(e, nowMs + 1000, "ff");
        e = Frecency::recordVisit(e, nowMs + 2000, "FIR");
        QCOMPARE(e.searchTerms.size(), 2);
        QCOMPARE(e.searchTerms[0].term, QString("ff"));
        QCOMPARE(e.searchTerms[1].term, QString("fir"));
        e = Frecency::recordVisit(e, nowMs + 3000, "");
        QCOMPARE(e.searchTerms.size(), 2);
        for (int i = 0; i < 30; ++i)
            e = Frecency::recordVisit(e, nowMs + 4000 + i, "q" + QString::number(i));
        QCOMPARE(e.searchTerms.size(), Frecency::MaxSearchTerms);
        QCOMPARE(e.searchTerms.constLast().term, QString("q29"));
        QCOMPARE(Ranker::SearchTermWindowMs, qint64(17) * 86400 * 1000);
    }

    // search/src/engine.rs

    void fleaNameTiersKeepLoadedOrder() {
        const auto c = catalog({entry("Fire"), entry("Firefox"), entry("Mozilla Fire"), entry("first-response"), entry("zzzz")});
        const auto hits = c.search("fire", Flea::Sensitivity::Medium);
        QCOMPARE(hits.size(), 4);
        QCOMPARE(hits[0].title, Flea::Exact);
        QCOMPARE(hits[1].title, Flea::Prefix);
        QCOMPARE(hits[2].title, Flea::Word);
        QVERIFY(inNameTier(hits[3].title));
        QVERIFY(!hits.contains(4));
    }

    void fleaTyposSurviveLowAndMediumNotHigh() {
        const auto c = catalog({entry("Firefox")});
        for (const char *query : {"firefoc", "fierfox"}) {
            for (auto sensitivity : {Flea::Sensitivity::Low, Flea::Sensitivity::Medium})
                QCOMPARE(c.search(query, sensitivity).value(0).title, Flea::Typo - 1000);
            QVERIFY(c.search(query, Flea::Sensitivity::High).isEmpty());
        }
        QVERIFY(!c.search("frfx", Flea::Sensitivity::High).isEmpty());
    }

    void fleaShadowTyposAreNeverReturned() {
        Flea::Matcher matcher("firre");
        const auto raw = matcher.name("Firefox");
        QVERIFY(raw && *raw <= Flea::ShadowTypo);
        const auto c = catalog({entry("Firefox", {}, {"Firefox"}, {"Firefox"}), entry("zzzz", "Firefox")});
        QVERIFY(c.search("firre", Flea::Sensitivity::Low).isEmpty());
    }

    void fleaCombinedKeywordsKeepRealSubsequences() {
        const auto c = catalog({entry("Firefox", "Firefox Tool")});
        const auto hits = c.search("firre", Flea::Sensitivity::High);
        QCOMPARE(hits.size(), 1);
        QVERIFY(!hits[0].title);
        QVERIFY(!hits[0].subtitle);
        QVERIFY(inNameTier(hits[0].keyword));
    }

    void fleaUnicodeFoldingAndLongQueries() {
        const QString longText = QString(65, QChar(0xE9));
        const auto c = catalog({entry(QString::fromUtf8("Файл")), entry(QString::fromUtf8("Café")), entry(longText)});
        QCOMPARE(c.search(QString::fromUtf8("фАЙЛ"), Flea::Sensitivity::High).value(0).title, Flea::Exact);
        QVERIFY(inNameTier(c.search(QString::fromUtf8("фл"), Flea::Sensitivity::High).value(0).title));
        QCOMPARE(c.search(QString::fromUtf8("café"), Flea::Sensitivity::High).value(1).title, Flea::Exact);
        QVERIFY(!c.search("cafe", Flea::Sensitivity::High).contains(1));
        QCOMPARE(c.search(longText, Flea::Sensitivity::High).value(2).title, Flea::Exact);
    }

    void fleaChannelsAndTheBundleGate() {
        const auto c = catalog({entry("Alpha", "Beta", {"Alpha Tool", "Alpha"}, {"Beta Alpha Tool", "Beta Alpha"}, "org.unique.app")});
        const auto hits = c.search("alpha", Flea::Sensitivity::Medium);
        QCOMPARE(hits[0].title, Flea::Exact);
        QCOMPARE(hits[0].alternate, Flea::Exact);
        QVERIFY(!hits[0].subtitle);
        QCOMPARE(c.search("beta", Flea::Sensitivity::Medium)[0].subtitle, Flea::Exact);
        QCOMPARE(c.search("alpha beta", Flea::Sensitivity::High)[0].keyword, Flea::Exact);
        QCOMPARE(c.search("beta alpha", Flea::Sensitivity::High)[0].keyword, Flea::Exact);
        QVERIFY(c.search("unique", Flea::Sensitivity::High).isEmpty());
        QCOMPARE(c.search("org.unique.app", Flea::Sensitivity::High)[0].keyword, Flea::Exact);
    }

    void fleaRepeatedSubtitleIsSuppressed() {
        const auto c = catalog({entry(QString::fromUtf8("CAFÉ"), QString::fromUtf8("café"))});
        const auto hits = c.search(QString::fromUtf8("café"), Flea::Sensitivity::High);
        QCOMPARE(hits[0].title, Flea::Exact);
        QVERIFY(!hits[0].subtitle);
    }

    // search/tests/protocol.rs

    void fleaProtocolGoldenScores() {
        const auto upper = catalog({entry("Firefox"), entry("zzzz")});
        const auto hits = upper.search(QString("FIREFOX").toLower(), Flea::Sensitivity::High);
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits[0].title, Flea::Exact);

        const auto c = catalog({entry("Firefox", "Browser", {"fierfox"}, {"Browser"})});
        QCOMPARE(c.search("fierfox", Flea::Sensitivity::Medium)[0].title, 999000);
        const auto high = c.search("fierfox", Flea::Sensitivity::High);
        QVERIFY(!high[0].title);
        QCOMPARE(high[0].alternate, Flea::Exact);
        QCOMPARE(c.search("broxser", Flea::Sensitivity::Low)[0].subtitle, 999000);
        QVERIFY(c.search("broxser", Flea::Sensitivity::High).isEmpty());
    }

    // The bit-set automaton and the DP are one automaton: a non-ASCII query
    // takes the DP, and the same typo must cost the same there.
    void fleaTyposCostTheSameWithoutTheBitSets() {
        const auto c = catalog({entry(QString::fromUtf8("Firefox Préférences"))});
        QCOMPARE(c.search(QString::fromUtf8("préférenxes"), Flea::Sensitivity::Medium).value(0).title, Flea::Typo - 1000);
        QVERIFY(!c.search("preferenxes", Flea::Sensitivity::Medium).value(0).title);
        const auto plain = catalog({entry("Firefox Preferences")});
        QCOMPARE(plain.search("preferenxes", Flea::Sensitivity::Medium).value(0).title, Flea::Typo - 1000);
    }
};

QTEST_GUILESS_MAIN(RankerTests)
#include "ranker_tests.moc"
