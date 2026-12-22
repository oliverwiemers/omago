// omacast's tests/rootsearch.test.js, ported, and the same root search with
// Flea's hits as the window runs it.
#include <QtTest>

#include "rootsearch.h"
#include "support.h"

namespace {

const qint64 Now = QDateTime(QDate(2026, 10, 19), QTime(12, 0), QTimeZone::UTC).toMSecsSinceEpoch();

QList<Apps::Entry> apps() {
    const QList<QStringList> table{
        {"firefox", "Firefox", "Web Browser"},
        {"chromium", "Chromium", "Web Browser"},
        {"signal-desktop", "Signal", ""},
        {"org.gnome.Nautilus", "Files", "File Manager"},
        {"Alacritty", "Alacritty", ""},
        {"libreoffice-writer", "LibreOffice Writer", ""},
    };
    QList<Apps::Entry> out;
    for (const QStringList &row : table) {
        Apps::Entry entry;
        entry.id = row[0];
        entry.name = row[1];
        entry.genericName = row[2];
        entry.icon = row[0];
        out << entry;
    }
    return out;
}

OmarchyMenu::Tree menu() {
    return OmarchyMenu::buildTree(OmarchyMenu::parse(R"({
      "system": {"label":"System"},
      "system.lock": {"icon":"l","label":"Lock","action":"omarchy-system-lock"},
      "system.shutdown": {"label":"Shutdown","action":"omarchy-system shutdown"},
      "trigger": {"label":"Trigger"},
      "trigger.toggle": {"label":"Toggle"},
      "trigger.toggle.nightlight": {"label":"Nightlight","action":"omarchy-toggle-nightlight"},
      "style": {"label":"Style"},
      "style.font": {"label":"Font","provider":"fonts"}
    })").items, {});
}

QList<RootSearch::Candidate> candidates(const OmarchyMenu::Guards &guards = {},
                                        const QHash<QString, QList<OmarchyMenu::Item>> &providers = {}) {
    QList<RootSearch::Candidate> out;
    for (const Apps::Entry &entry : apps())
        out << RootSearch::appCandidate(entry);
    out += RootSearch::menuCandidates(menu(), guards, providers);
    out += RootSearch::builtins();
    return out;
}

RootSearch::Context context() {
    RootSearch::Context c;
    c.nowMs = Now;
    return c;
}

QStringList titles(const RootSearch::Section &section) {
    QStringList out;
    for (const RootSearch::Candidate &row : section.rows)
        out << row.title;
    return out;
}

QStringList sectionIds(const QList<RootSearch::Section> &sections) {
    QStringList out;
    for (const RootSearch::Section &section : sections)
        out << section.id;
    return out;
}

QList<RootSearch::Section> results(const QString &query, const RootSearch::Context &c = context()) {
    return RootSearch::rootSections(candidates(), query, c);
}

// The same search with Flea's hits, as the window runs it.
QList<RootSearch::Section> typed(const QString &query, RootSearch::Context c = context()) {
    const QList<RootSearch::Candidate> all = candidates();
    RootSearch::Index index;
    index.load(all);
    const QHash<QString, Flea::Hit> hits = index.hits(query, c.sensitivity);
    c.fleaHits = &hits;
    return RootSearch::rootSections(all, query, c);
}

} // namespace

class RootSearchTests : public QObject {
    Q_OBJECT

private slots:
    void firFindsFirefoxFirst() {
        for (const auto &sections : {results("fir"), typed("fir")}) {
            QCOMPARE(sections[0].id, QString("results"));
            QCOMPARE(titles(sections[0]).value(0), QString("Firefox"));
        }
    }

    void aQueryAlwaysEndsWithTheFallbacks() {
        const auto sections = results("zzzz-nothing");
        QCOMPARE(sections.size(), 1);
        QCOMPARE(sections[0].id, QString("fallback-commands"));
        QCOMPARE(sections[0].title, QString("Use “zzzz-nothing” with…"));
        QCOMPARE(titles(sections[0]), (QStringList{"Search Google", "Search DuckDuckGo"}));
        QCOMPARE(typed("zzzz-nothing").size(), 1);
    }

    void anExactAliasPutsItsCommandOnTop() {
        RootSearch::Context c = context();
        c.commands.insert("app:chromium", {"ff"});
        QCOMPARE(titles(results("ff", c)[0]).value(0), QString("Chromium"));
        QCOMPARE(titles(results("f", c)[0]).value(0), QString("Chromium"));
        QCOMPARE(titles(typed("ff", c)[0]).value(0), QString("Chromium"));
    }

    void launchingBumpsFrecencyAndTeachesTheQuery() {
        QCOMPARE(titles(results("web")[0]).mid(0, 2), (QStringList{"Chromium", "Firefox"}));
        RootSearch::Context c = context();
        c.frecency.insert("app:firefox", Frecency::recordVisit(std::nullopt, Now - 1000, "web"));
        QCOMPARE(titles(results("web", c)[0]).mid(0, 2), (QStringList{"Firefox", "Chromium"}));
        QCOMPARE(titles(typed("web", c)[0]).value(0), QString("Firefox"));
    }

    void deepOmarchyItemsOnlyAppearWhileSearching() {
        QStringList all;
        for (const auto &section : results(""))
            all += titles(section);
        QVERIFY(all.contains("System") && all.contains("Trigger"));
        QVERIFY(!all.contains("Nightlight"));
        for (const auto &sections : {results("nightlight"), typed("nightlight")}) {
            const RootSearch::Candidate night = sections[0].rows[0];
            QCOMPARE(night.title, QString("Nightlight"));
            QCOMPARE(night.subtitle, QString("Trigger › Toggle"));
            QCOMPARE(night.kind, QString("omarchy-action"));
        }
    }

    void theEmptyRootHasFavoritesSuggestionsCommandsAndApplications() {
        RootSearch::Context c = context();
        c.commands.insert("omarchy:system.lock", {QString(), 0});
        c.frecency.insert("app:signal-desktop", Frecency::recordVisit(std::nullopt, Now - 1000, ""));
        const auto sections = results("", c);
        QCOMPARE(sectionIds(sections), (QStringList{"favorites", "suggestions", "commands", "apps"}));
        QCOMPARE(titles(sections[0]), QStringList{"Lock"});
        QCOMPARE(titles(sections[1]), QStringList{"Signal"});
        QVERIFY(!titles(sections[3]).contains("Signal"));
    }

    void hiddenMenuRowsAndDisabledCommandsAreLeftOut() {
        OmarchyMenu::Guards guards;
        guards.when.insert("system.shutdown", false);
        const auto sections = RootSearch::rootSections(candidates(guards), "shutdown", context());
        QCOMPARE(sections[0].id, QString("fallback-commands"));
        RootSearch::Context c = context();
        RootSearch::Settings off;
        off.enabled = false;
        c.commands.insert("app:signal-desktop", off);
        for (const auto &section : results("signal", c))
            QVERIFY(section.id != "results" || !titles(section).contains("Signal"));
    }

    void aSubmenuListsItsChildrenAndSearchesItsDescendants() {
        const auto children = RootSearch::submenuSections(candidates(), "trigger", "", context());
        QCOMPARE(titles(children[0]), QStringList{"Toggle"});
        QCOMPARE(children[0].rows[0].subtitle, QString());
        const auto found = RootSearch::submenuSections(candidates(), "trigger", "night", context());
        QCOMPARE(titles(found[0]), QStringList{"Nightlight"});
    }

    void providerRowsAreSearchableUnderTheirMenu() {
        const auto rows = OmarchyMenu::providerItems("style.font", "fonts", "Iosevka\tIosevka\tIosevka\n");
        const auto sections = RootSearch::rootSections(candidates({}, {{"style.font", rows}}), "iosevka", context());
        const RootSearch::Candidate hit = sections[0].rows[0];
        QCOMPARE(hit.title, QString("Iosevka"));
        QCOMPARE(hit.subtitle, QString("Style › Font"));
        QVERIFY(hit.checked);
    }

    void actionsPutThePrimaryFirstAndOfferFavoritesAndAliases() {
        const RootSearch::Candidate app = RootSearch::decorate(RootSearch::appCandidate(apps()[0]), context());
        QStringList ids;
        for (const RootSearch::Action &action : RootSearch::actionsFor(app))
            ids << action.id;
        QCOMPARE(ids.value(0), QString("open"));
        QVERIFY(ids.contains("favorite-add") && ids.contains("set-alias") && ids.contains("copy-id"));
        QVERIFY(ids.contains("show-in-file-manager"));
        for (const RootSearch::Action &action : RootSearch::actionsFor(app))
            if (action.id == "open-new")
                QCOMPARE(action.shortcut, QString("Shift ↵"));
        RootSearch::Candidate lock;
        for (const RootSearch::Candidate &c : candidates())
            if (c.id == "omarchy:system.lock")
                lock = RootSearch::decorate(c, context());
        const auto actions = RootSearch::actionsFor(lock);
        QCOMPARE(actions.value(0).id, QString("open"));
        QCOMPARE(actions.value(1).id, QString("open-in-omarchy-menu"));
    }

    void favouritesAreReordered() {
        QHash<QString, RootSearch::Settings> commands{{"a", {QString(), 0}}, {"b", {QString(), 1}}, {"c", {}}};
        using Orders = QHash<QString, std::optional<int>>;
        QCOMPARE(RootSearch::reorderFavorites(commands, "c", "favorite-add"), (Orders{{"a", 0}, {"b", 1}, {"c", 2}}));
        QCOMPARE(RootSearch::reorderFavorites(commands, "b", "favorite-up"), (Orders{{"b", 0}, {"a", 1}}));
        QCOMPARE(RootSearch::reorderFavorites(commands, "a", "favorite-remove"), (Orders{{"a", std::nullopt}, {"b", 0}}));
        QCOMPARE(RootSearch::reorderFavorites(commands, "a", "favorite-down"), (Orders{{"b", 0}, {"a", 1}}));
    }

    void fallbackUrlsEncodeTheQuery() {
        QCOMPARE(RootSearch::fallbackUrl("https://www.google.com/search?q={query}", " a&b c "),
                 QString("https://www.google.com/search?q=a%26b%20c"));
        QCOMPARE(RootSearch::encodeComponent("it's (ok)!*~"), QString("it's%20(ok)!*~"));
    }

    void webSearchesTakeAnInlineArgument() {
        const RootSearch::Candidate google = results("google")[0].rows[0];
        QCOMPARE(google.id, QString("builtin:google-search"));
        QCOMPARE(google.arguments.size(), 1);
        QCOMPARE(google.arguments[0].name, QString("query"));
        QCOMPARE(RootSearch::missingArgument(google.arguments, {}), 0);
        QCOMPARE(RootSearch::missingArgument(google.arguments, {{"query", " a b "}}), -1);
        QCOMPARE(RootSearch::fillArguments(google.url, {{"query", " a&b "}}), QString("https://www.google.com/search?q=a%26b"));
        QCOMPARE(results("ddg")[0].rows[0].id, QString("builtin:duckduckgo-search"));
        QCOMPARE(typed("ddg")[0].rows[0].id, QString("builtin:duckduckgo-search"));
    }

    void theRootFilterNarrowsByTypeAndDropsTheFallbacks() {
        RootSearch::Context c = context();
        c.filter = "applications";
        QCOMPARE(sectionIds(results("", c)), QStringList{"apps"});
        c.filter = "commands";
        const auto commands = results("lock", c);
        QCOMPARE(sectionIds(commands), QStringList{"results"});
        for (const RootSearch::Candidate &row : commands[0].rows)
            QCOMPARE(row.type, QString("command"));
    }

    void powerCommandsAskForConfirmation() {
        QCOMPARE(RootSearch::confirmationFor("omarchy:system.shutdown", "open")->primary, QString("Shut Down"));
        QVERIFY(!RootSearch::confirmationFor("omarchy:system.shutdown", "copy-command"));
        QVERIFY(!RootSearch::confirmationFor("omarchy:system.lock", "open"));
        QVERIFY(RootSearch::confirmationFor("omarchy:system.logout", "open")->destructive);
    }

    void theAboutPanelDescribesARow() {
        const RootSearch::Candidate lock = results("lock")[0].rows[0];
        QHash<QString, QString> about;
        for (const auto &line : RootSearch::aboutFor(lock, Now))
            about.insert(line.first, line.second);
        QCOMPARE(about["Command"], QString("omarchy-system-lock"));
        QCOMPARE(about["ID"], QString("omarchy:system.lock"));
        QCOMPARE(about["Location"], QString("System"));
        QCOMPARE(RootSearch::relativeTime(Now - 30 * 1000, Now), QString("Just now"));
        QCOMPARE(RootSearch::relativeTime(Now - 5 * 60 * 1000, Now), QString("5 min ago"));
        QCOMPARE(RootSearch::relativeTime(Now - 26 * 3600 * 1000, Now), QString("Yesterday"));
        QCOMPARE(RootSearch::relativeTime(Now - 3 * 86400 * 1000, Now), QString("3 days ago"));
    }

    void desktopActionsAreRowsWhileSearching() {
        Apps::Entry chromium = apps()[1];
        chromium.actions << Apps::Action{"new-private-window", "New Incognito Window", {}, "chromium --incognito"};
        QList<RootSearch::Candidate> all = candidates();
        all += RootSearch::appActionCandidates(chromium);
        QStringList empty;
        for (const auto &section : RootSearch::rootSections(all, "", context()))
            empty += titles(section);
        QVERIFY(!empty.contains("New Incognito Window"));
        RootSearch::Index index;
        index.load(all);
        for (const QString &query : {QString("incognito"), QString("chromium incognito")}) {
            const QHash<QString, Flea::Hit> hits = index.hits(query, "medium");
            RootSearch::Context c = context();
            c.fleaHits = &hits;
            const auto sections = RootSearch::rootSections(all, query, c);
            QCOMPARE(sections[0].rows.value(0).id, QString("app:chromium#new-private-window"));
            QCOMPARE(sections[0].rows.value(0).subtitle, QString("Chromium"));
        }
    }

    void aQueryTooLongForFleaFallsBackToTheFuzzyRanker() {
        QVERIFY(RootSearch::Index::usable("fir"));
        QVERIFY(!RootSearch::Index::usable(QString(300, 'a')));
        QVERIFY(!RootSearch::Index::usable("   "));
        RootSearch::Index index;
        index.load(candidates());
        QVERIFY(index.hits(QString(300, 'a'), "medium").isEmpty());
    }

    void aCalculationComesBeforeTheResultsWhenNotFiltered() {
        Calculator::Result four;
        four.kind = "math";
        four.input = "2+2";
        four.result = "4";
        four.copy = "4";
        four.inputCaption = "Expression";
        four.resultCaption = "Four";
        RootSearch::Context c = context();
        c.calculation = &four;
        const auto sections = results("2+2", c);
        QCOMPARE(sections.value(0).id, QString("calculator"));
        QCOMPARE(sections.value(0).title, QString("Calculator"));
        const RootSearch::Candidate row = sections.value(0).rows.value(0);
        QCOMPARE(row.id, RootSearch::CalculatorId);
        QCOMPARE(row.title, QString("4"));
        QCOMPARE(row.subtitle, QString("2+2"));
        QCOMPARE(row.questionCaption, QString("Expression"));
        QCOMPARE(row.answerCaption, QString("Four"));
        QCOMPARE(sections.constLast().id, QString("fallback-commands"));
        c.filter = "commands";
        QVERIFY(!sectionIds(results("2+2", c)).contains("calculator"));
    }

    void calculatorRowsCopyPasteAndGoOn() {
        auto ids = [](const RootSearch::Candidate &candidate) {
            QStringList out;
            for (const RootSearch::Action &action : RootSearch::actionsFor(candidate))
                out << action.id;
            return out;
        };
        RootSearch::Candidate row;
        row.kind = "calculator";
        row.calcKind = "math";
        QCOMPARE(ids(row), (QStringList{"copy-answer", "paste-answer", "copy-question-answer", "keep-calculating",
                                        "open-history"}));
        QCOMPARE(RootSearch::actionsFor(row).value(1).shortcut, QString("Ctrl ↵"));
        // A date reads as words, which don't calculate again.
        row.calcKind = "date";
        QVERIFY(!ids(row).contains("keep-calculating"));
        row.kind = "calculator-history";
        row.calcKind = "conversion";
        QCOMPARE(ids(row), (QStringList{"copy-answer", "paste-answer", "copy-question-answer", "keep-calculating",
                                        "delete-entry", "delete-all-entries"}));
        QVERIFY(RootSearch::confirmationFor(RootSearch::HistoryPrefix + "1", "delete-all-entries"));
        QVERIFY(!RootSearch::confirmationFor(RootSearch::HistoryPrefix + "1", "delete-entry"));
    }

    void calculatorHistoryIsTodayThenEarlierAndSearchable() {
        const QList<Calculator::HistoryEntry> history{{"2", "2+2", "4", "4", "math", Now - 60 * 1000},
                                                      {"1", "10 km in mi", "6.2137 mi", "6.2137 mi", "conversion",
                                                       Now - 3 * 86400 * 1000}};
        const auto sections = RootSearch::historySections(history, QString(), Now);
        QCOMPARE(sectionIds(sections), (QStringList{"history-today", "history-older"}));
        QCOMPARE(sections[0].title, QString("Today"));
        QCOMPARE(sections[1].title, QString("Earlier"));
        const RootSearch::Candidate entry = sections[1].rows.value(0);
        QCOMPARE(entry.id, RootSearch::HistoryPrefix + "1");
        QCOMPARE(entry.title, QString("6.2137 mi"));
        QCOMPARE(entry.subtitle, QString("10 km in mi"));
        QCOMPARE(entry.typeLabel, QString("3 days ago"));
        QCOMPARE(entry.historyId, QString("1"));
        QHash<QString, QString> about;
        for (const auto &line : RootSearch::aboutFor(entry, Now))
            about.insert(line.first, line.second);
        QCOMPARE(about["Question"], QString("10 km in mi"));
        QCOMPARE(about["Answer"], QString("6.2137 mi"));
        QCOMPARE(about["Saved"], QString("3 days ago"));
        QCOMPARE(sectionIds(RootSearch::historySections(history, "km", Now)), QStringList{"history-older"});
        QVERIFY(RootSearch::historySections(history, "nothing like it", Now).isEmpty());
        QVERIFY(RootSearch::historySections({}, QString(), Now).isEmpty());
    }

    void calculatorHistoryIsACommand() {
        const auto sections = results("calc hist");
        QCOMPARE(sections.value(0).rows.value(0).id, QString("builtin:calculator-history"));
        QCOMPARE(sections.value(0).rows.value(0).view, QString("calculator-history"));
    }
};

QTEST_GUILESS_MAIN(RootSearchTests)
#include "rootsearch_tests.moc"
