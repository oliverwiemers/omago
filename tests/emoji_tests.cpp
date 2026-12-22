#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>

#include "emoji.h"
#include "emojistore.h"
#include "rootsearch.h"
#include "support.h"

namespace {

const qint64 now = QDateTime(QDate(2026, 11, 4), QTime(15, 0)).toMSecsSinceEpoch();

// The symbols of every section, in order.
QStringList symbols(const QList<Emoji::Section> &sections) {
    QStringList out;
    for (const Emoji::Section &section : sections)
        for (const Emoji::Item *item : section.items)
            out << item->symbol;
    return out;
}

QStringList titles(const QList<Emoji::Section> &sections) {
    QStringList out;
    for (const Emoji::Section &section : sections)
        out << section.title;
    return out;
}

QByteArray bundled() {
    QFile file(":/emoji.json");
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class EmojiTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    Emoji::Data m_data;

private slots:
    void initTestCase() {
        QFile keywords(Support::emojiKeywords(m_dir.path()));
        QVERIFY(keywords.open(QIODevice::ReadOnly));
        m_data = Emoji::parse(bundled(), keywords.readAll());
    }

    // omacast's tests/emoji.test.js, case by case.
    void parsesTheBundledDataIntoGroupsWithoutComponentsOrTonedVariants() {
        QCOMPARE(m_data.groups.value(0), QString("Smileys & Emotion"));
        QVERIFY(!m_data.groups.contains("Component"));
        QVERIFY(m_data.list.size() > 1800);
        for (const Emoji::Item &item : m_data.list)
            for (char32_t c : item.symbol.toUcs4())
                QVERIFY2(c < 0x1F3FB || c > 0x1F3FF, qPrintable(item.symbol));
        QCOMPARE(m_data.list.first().title, QString("Grinning Face"));
        QCOMPARE(m_data.list.first().group, QString("Smileys & Emotion"));
    }

    void searchRanksNameMatchesOverKeywordMatchesAndMergesOmarchysKeywords() {
        const Emoji::State state;
        QCOMPARE(symbols(Emoji::sections(m_data, "lol", state)).value(0), QString::fromUtf8("😂"));
        // A keyword without the variation selector still merges.
        QVERIFY(symbols(Emoji::sections(m_data, "love", state)).contains(QString::fromUtf8("❤️")));
        QCOMPARE(symbols(Emoji::sections(m_data, "red heart", state)).value(0), QString::fromUtf8("❤️"));
        QVERIFY(Emoji::sections(m_data, "zzqqxx", state).isEmpty());
        QCOMPARE(titles(Emoji::sections(m_data, "lol", state)), QStringList({"Results"}));
    }

    void anEmptyQueryShowsPinnedRecentThenCategoriesAndAFilterNarrows() {
        Emoji::State state;
        state.pinned = {QString::fromUtf8("🔥")};
        state.recent = {QString::fromUtf8("🔥"), QString::fromUtf8("👍")};
        const QList<Emoji::Section> sections = Emoji::sections(m_data, "", state);
        QCOMPARE(titles(sections).mid(0, 3), QStringList({"Pinned", "Recently Used", "Smileys & Emotion"}));
        QCOMPARE(symbols({sections[1]}), QStringList({QString::fromUtf8("👍")}));
        Emoji::State flags;
        flags.filter = "Flags";
        QCOMPARE(titles(Emoji::sections(m_data, "", flags)), QStringList({"Flags"}));
        // A filter narrows a search too.
        flags.pinned = state.pinned;
        QVERIFY(Emoji::sections(m_data, "fire", flags).isEmpty());
    }

    void recentlyUsedStopsAtTwoLines() {
        Emoji::State state;
        for (int i = 0; i < 20; ++i)
            state.recent << m_data.list[i].symbol;
        const QList<Emoji::Section> sections = Emoji::sections(m_data, "", state);
        QCOMPARE(sections[0].title, QString("Recently Used"));
        QCOMPARE(sections[0].items.size(), Emoji::RecentLimit);
    }

    void aSkinToneAppliesToToneableEmojiOnly() {
        QCOMPARE(Emoji::applyTone(QString::fromUtf8("👋"), "medium"), QString::fromUtf8("👋🏽"));
        QCOMPARE(Emoji::applyTone(QString::fromUtf8("🖐️"), "dark"), QString::fromUtf8("🖐🏿"));
        QCOMPARE(Emoji::applyTone(QString::fromUtf8("🏃‍♂️"), "light"), QString::fromUtf8("🏃🏻‍♂️"));
        QCOMPARE(Emoji::applyTone(QString::fromUtf8("👋"), "none"), QString::fromUtf8("👋"));
        Emoji::State dark;
        dark.tone = "dark";
        const auto wave = RootSearch::emojiSections(m_data, "waving hand", dark).value(0).rows.value(0);
        QCOMPARE(wave.glyph, QString::fromUtf8("👋🏿"));
        QCOMPARE(wave.copy, QString::fromUtf8("👋🏿"));
        QCOMPARE(wave.id, QString::fromUtf8("emoji:👋"));
        const auto smile = RootSearch::emojiSections(m_data, "grinning face", dark).value(0).rows.value(0);
        QCOMPARE(smile.glyph, QString::fromUtf8("😀"));
    }

    void fleasHitsRankByBestFieldThenNameThenRecentlyUsed() {
        const int T = Flea::Prefix;
        QHash<QString, Flea::Hit> hits;
        hits.insert(QString::fromUtf8("🔥"), Flea::Hit{Flea::Exact, {}, {}, {}});
        hits.insert(QString::fromUtf8("🚒"), Flea::Hit{T, {}, {}, Flea::Exact});
        hits.insert(QString::fromUtf8("🧯"), Flea::Hit{T, {}, {}, Flea::Exact});
        Emoji::State state;
        state.recent = {QString::fromUtf8("🧯")};
        state.hits = &hits;
        QCOMPARE(symbols(Emoji::sections(m_data, "fire", state)),
                 QStringList({QString::fromUtf8("🔥"), QString::fromUtf8("🧯"), QString::fromUtf8("🚒")}));
        const Emoji::Item &fire = m_data.list[m_data.bySymbol.value(QString::fromUtf8("🔥"))];
        QCOMPARE(fire.name, QString("fire"));
    }

    void titleCaseFollowsWordsColonsHyphensAndParentheses() {
        QCOMPARE(Emoji::titleCase("flag: united states"), QString("Flag: United States"));
        QCOMPARE(Emoji::titleCase("keycap: 1"), QString("Keycap: 1"));
        QCOMPARE(Emoji::titleCase("t-rex"), QString("T-Rex"));
        QCOMPARE(Emoji::titleCase("japanese \"here\" button"), QString("Japanese \"here\" Button"));
        QCOMPARE(Emoji::titleCase("a button (blood type)"), QString("A Button (Blood Type)"));
    }

    void matchScoreWantsEveryWordAtTheStartOfAWord() {
        const Emoji::Item &joy = m_data.list[m_data.bySymbol.value(QString::fromUtf8("😂"))];
        QCOMPARE(Emoji::matchScore(joy, {"tears"}), 4);
        QCOMPARE(Emoji::matchScore(joy, {"lol"}), 3);
        QCOMPARE(Emoji::matchScore(joy, {"tea"}), 2);
        QCOMPARE(Emoji::matchScore(joy, {"ha"}), 1);
        QCOMPARE(Emoji::matchScore(joy, {"ears"}), 0);
        QCOMPARE(Emoji::matchScore(joy, {"face", "joy"}), 8);
        QCOMPARE(Emoji::matchScore(joy, {"face", "with", "tears", "of", "joy"}), 30);
        // Symbols in a query are plain text, not a pattern.
        QCOMPARE(Emoji::matchScore(joy, {"f.ce"}), 0);
    }

    void aboutListsTheEmojiItsCodePointsAndKeywords() {
        const Emoji::Item &wave = m_data.list[m_data.bySymbol.value(QString::fromUtf8("👋"))];
        const auto about = RootSearch::emojiAbout(wave, "dark");
        QCOMPARE(about.value(0).second, QString::fromUtf8("👋🏿"));
        QCOMPARE(about.value(1).second, QString("Waving Hand"));
        QCOMPARE(about.value(2).second, QString("People & Body"));
        QCOMPARE(about.value(3).second, QString("U+1F44B U+1F3FF"));
        QCOMPARE(about.size(), 4); // no keywords for it in the fixture
        const Emoji::Item &joy = m_data.list[m_data.bySymbol.value(QString::fromUtf8("😂"))];
        QCOMPARE(RootSearch::emojiAbout(joy, "none").value(4).second, QString("lol, haha"));
    }

    void actionsOfferPinningAndEveryToneWithTheOneInUseMarked() {
        const Emoji::Item &wave = m_data.list[m_data.bySymbol.value(QString::fromUtf8("👋"))];
        Emoji::State state;
        state.tone = "medium";
        QList<RootSearch::Action> actions = RootSearch::emojiActions(wave, state, "Foot");
        QCOMPARE(actions.value(0).title, QString("Paste to Foot"));
        QCOMPARE(actions.value(1).id, QString("copy"));
        QCOMPARE(actions.value(2).id, QString("copy-name"));
        QCOMPARE(actions.value(3).id, QString("pin"));
        QCOMPARE(actions.value(3).shortcut, QString("Ctrl Shift P"));
        QStringList marked;
        for (const RootSearch::Action &action : actions)
            if (action.icon == "✓")
                marked << action.id;
        QCOMPARE(marked, QStringList({"tone:medium"}));
        QCOMPARE(actions.constLast().title, QString("Skin Tone: Dark"));
        state.pinned = {wave.symbol};
        actions = RootSearch::emojiActions(wave, state, QString());
        QCOMPARE(actions.value(0).title, QString("Paste to Active App"));
        QCOMPARE(actions.value(3).id, QString("unpin"));
        QVERIFY(RootSearch::confirmationFor(RootSearch::EmojiPrefix + wave.symbol, "clear-recent").has_value());
        QVERIFY(!RootSearch::confirmationFor(RootSearch::EmojiPrefix + wave.symbol, "remove-recent").has_value());
    }

    void theStoreKeepsVisitsPinsAndTheToneInOmacastsShape() {
        QTemporaryDir dir;
        const QString keywords = Support::emojiKeywords(dir.path());
        {
            EmojiStore store(dir.path() + "/data", keywords);
            QSignalSpy changed(&store, &EmojiStore::changed);
            store.recordVisit(QString::fromUtf8("👍"), "thumbs", now - 3600000);
            store.recordVisit(QString::fromUtf8("🎉"), "", now - 60000);
            store.recordVisit(QString::fromUtf8("🎉"), "", now);
            store.setPinned(QString::fromUtf8("🌊"), true);
            store.setPinned(QString::fromUtf8("⚓"), true);
            store.setPinned(QString::fromUtf8("🌊"), false);
            store.setTone("medium-dark");
            store.setTone("purple"); // not a tone: ignored
            QCOMPARE(changed.count(), 7);
            QCOMPARE(store.state(now).recent, QStringList({QString::fromUtf8("🎉"), QString::fromUtf8("👍")}));
            QVERIFY(store.flush());
        }
        const QString file = dir.path() + "/data/db/emoji.json";
        struct stat info{};
        QCOMPARE(::stat(QFile::encodeName(file).constData(), &info), 0);
        QCOMPARE(info.st_mode & 0777, 0600u);
        const QJsonObject json = QJsonDocument::fromJson(Support::read(file)).object();
        QCOMPARE(json.value("skinTone").toString(), QString("medium-dark"));
        QCOMPARE(json.value("pinned").toArray().size(), 1);
        QVERIFY(json.value("items").toObject().value(QString::fromUtf8("👍")).toObject().contains("anchor"));

        EmojiStore again(dir.path() + "/data", keywords);
        QCOMPARE(again.tone(), QString("medium-dark"));
        QCOMPARE(again.pinned(), QStringList({QString::fromUtf8("⚓")}));
        QVERIFY(again.removeRecent(QString::fromUtf8("👍")));
        QVERIFY(!again.removeRecent(QString::fromUtf8("👍")));
        QCOMPARE(again.state(now).recent, QStringList({QString::fromUtf8("🎉")}));
        again.clearRecent();
        QVERIFY(again.state(now).recent.isEmpty());
    }

    void theStoreSearchesWithFleaAndFindsByName() {
        QTemporaryDir dir;
        EmojiStore store(dir.path(), Support::emojiKeywords(dir.path()));
        const QHash<QString, Flea::Hit> hits = store.hits("fire");
        QVERIFY(hits.contains(QString::fromUtf8("🔥")));
        Emoji::State state = store.state(now);
        state.hits = &hits;
        QCOMPARE(symbols(Emoji::sections(store.data(), "fire", state)).value(0), QString::fromUtf8("🔥"));
        // Omarchy's keywords are searched too.
        const QHash<QString, Flea::Hit> lol = store.hits("lol");
        state.hits = &lol;
        QCOMPARE(symbols(Emoji::sections(store.data(), "lol", state)).value(0), QString::fromUtf8("😂"));
        // Without Omarchy's file, the names alone.
        EmojiStore bare(dir.path(), dir.path() + "/missing.json");
        QVERIFY(bare.data().list.size() > 1800);
        QVERIFY(!bare.hits("lol").contains(QString::fromUtf8("😂")));
    }

    void anImportAddsWhatIsNewAndKeepsWhatIsThere() {
        QTemporaryDir dir;
        EmojiStore store(dir.path(), Support::emojiKeywords(dir.path()));
        store.recordVisit(QString::fromUtf8("👍"), "", now);
        store.setPinned(QString::fromUtf8("🌊"), true);
        QHash<QString, Frecency::Entry> items;
        items.insert(QString::fromUtf8("👍"), Frecency::Entry{1.0, 0, {}});
        items.insert(QString::fromUtf8("🎉"), Frecency::recordVisit(std::nullopt, now - 60000, QString()));
        store.merge(items, {QString::fromUtf8("⚓"), QString::fromUtf8("🌊")}, "dark");
        QCOMPARE(store.items().size(), 2);
        QVERIFY(store.items().value(QString::fromUtf8("👍")).anchor.value() > 1.0);
        QCOMPARE(store.pinned(), QStringList({QString::fromUtf8("🌊"), QString::fromUtf8("⚓")}));
        QCOMPARE(store.tone(), QString("dark"));
    }
};

QTEST_GUILESS_MAIN(EmojiTests)
#include "emoji_tests.moc"
