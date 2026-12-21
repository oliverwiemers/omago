#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

// Flea's typed matcher (github.com/thisisgm/flea, MIT, (c) 2026 GM), as
// omacast vendors it in search/src/backend and drives it from
// search/src/engine.rs: a candidate's text is an exact match, a prefix, a word
// start, a subsequence scored by a small DP, or a typo within an edit budget.
// Ported to C++ from searchmatch.rs, searchascii.rs and searchtypo.rs; the
// process and its NDJSON protocol are gone, the scores are the same.
namespace Flea {

constexpr int Exact = 5000000;
constexpr int Prefix = 4000000;
constexpr int Word = 3500000;
constexpr int Aligned = 3000000;
constexpr int Name = 2000000;
constexpr int Typo = 1000000;
// A DP hit moves a score at most this far inside its tier.
constexpr int HitSpan = 100000;
// A match only a query letter dropped inside a word gives is reported this
// many edits further: narrowing keeps it, answers never list it.
constexpr int Shadow = 8;
constexpr int ShadowTypo = Typo - Shadow * 1000;

constexpr int MaxQueryChars = 256;

enum class Sensitivity { Low, Medium, High };
Sensitivity sensitivity(const QString &name);

// One letter of a candidate, lowercased, and whether a word starts there.
struct Letter {
    char32_t lower = 0;
    bool boundary = false;
};

std::vector<Letter> fold(const QString &text);

// A query prepared once and scored against many texts.
class Matcher {
public:
    explicit Matcher(const QString &query);

    // The text's score in its tier, or nothing when it doesn't match at all.
    std::optional<int> name(const QString &text);

private:
    struct Plan {
        std::vector<quint64> equal = std::vector<quint64>(128, 0);
        quint64 letters = 0;
        quint64 goal = 0;
        std::vector<std::pair<int, quint32>> segments;
        std::vector<char32_t> literals;
    };

    std::optional<int> distance(const std::vector<Letter> &hay);
    bool possible(const std::vector<Letter> &hay) const;
    bool trailingPossible(const std::vector<Letter> &hay) const;
    std::optional<int> bitDistance(const std::vector<Letter> &hay) const;
    std::optional<int> scratchDistance(const std::vector<Letter> &hay);

    std::vector<char32_t> m_needle;
    int m_budget = 0;
    Plan m_plan;
    // The DP's rows, kept between candidates so a search allocates once.
    std::vector<int> m_older[2], m_previous[2], m_current[2];
    std::vector<int> m_best, m_end;
};

// What a candidate gives Flea: every text already folded the ranker's way.
struct Entry {
    QString title;
    QString subtitle;
    QStringList alternateTitles;
    QStringList keywords;
    QString bundleId;
};

// The best score in each channel; a channel without a match has none.
struct Hit {
    std::optional<int> title;
    std::optional<int> alternate;
    std::optional<int> subtitle;
    std::optional<int> keyword;
};

// The candidates, prepared once, searched for each query. Hits are keyed by
// the index of the entry they came from.
class Catalog {
public:
    void load(const QList<Entry> &entries);
    int size() const { return int(m_entries.size()); }
    QHash<int, Hit> search(const QString &query, Sensitivity sensitivity) const;

private:
    QList<Entry> m_entries;
};

} // namespace Flea
