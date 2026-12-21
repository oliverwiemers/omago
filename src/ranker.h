#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

#include "flea.h"

// omacast's root-search ranker (core/Ranker.js, MIT, (c) 2026 typecraft and
// omacast contributors), itself a reconstruction of Raycast's: a fuzzy DP over
// titles, subtitles, alternate titles and keywords, aliases, learned search
// terms, frecency, and four buckets with their tie-break chains. Ported line
// by line; its golden tests are in tests/ranker_tests.cpp.
namespace Ranker {

// A query the user typed before opening something, remembered for 17 days.
struct SearchTerm {
    QString term;
    qint64 at = 0; // ms
};

constexpr qint64 SearchTermWindowMs = 1468800000;

struct Candidate {
    QString id;
    QString type; // application, command, quicklink, menu-bar, preference, file…
    QString title;
    QString subtitle;
    QStringList alternateTitles;
    QStringList keywords;
    QStringList boostedTerms;
    QString bundleId;
    QString alias;
    QString extensionTitle;
    double frecency = 1;
    std::optional<qint64> openedAt = {}; // ms
    QList<SearchTerm> searchTerms;
    std::optional<double> pinPriority = {};
    bool alwaysMatching = false;
    double sortHeuristic = 0;
};

struct Match {
    enum Kind { Unmatched, Exact, Scored };
    Kind kind = Unmatched;
    double score = 0;
    int skipped = 0;

    static Match scored(double score, int skipped = 0) { return {Scored, score, skipped}; }
    bool unmatched() const { return kind == Unmatched; }
    bool exact() const { return kind == Exact; }
};

enum class AliasMatch { Unmatched, Exact, Prefix };
enum class TitleMatch { None, Exact, Prefix };

struct TermMatch {
    enum Kind { None, Exact, Prefix, Overbounds };
    Kind kind = None;
    int count = 0;
};

// What one candidate scored against one query.
struct Record {
    const Candidate *candidate = nullptr;
    QString query;
    QString type;
    int typePriority = 0;
    double frecency = 1;
    bool hasAlias = false;
    AliasMatch alias = AliasMatch::Unmatched;
    bool isBoostedSearchTerm = false;
    Match title;
    TitleMatch titleMatch = TitleMatch::None;
    double titleScore = 0;
    QList<Match> alternates;
    std::optional<Match> subtitle = {};
    bool subtitleExact = false;
    double subtitleScore = 0;
    QList<Match> keywords;
    TermMatch searchTerm;
    bool textMatched = false;
    bool isMatching = false;
    bool flea = false;
    double keywordScore = 0;
};

struct Options {
    QString sensitivity = QStringLiteral("medium");
    qint64 nowMs = 0;
    // Flea's hits by candidate id; with them the fuzzy DP stands aside.
    const QHash<QString, Flea::Hit> *fleaHits = nullptr;
    bool literalQueryDots = false;
};

struct Normalized {
    QString text;
    QList<bool> boundaries;
};

Normalized normalize(const QString &text);
QString transliterate(const QString &text);
Match fuzzyMatch(const QString &target, const QString &query, bool literalQueryDots = false);
double matchScore(const Match &match);
bool passesThreshold(const Match &match, int queryLength, const QString &sensitivity = QString());
AliasMatch aliasMatch(const QString &alias, const QString &query);
TermMatch searchTermMatch(const QList<SearchTerm> &terms, const QString &query, double frecency,
                          std::optional<qint64> openedAtMs, qint64 nowMs);
bool wholeWordIn(const QString &title, const QString &query);
int typePriority(const QString &type);
Record buildRecord(const Candidate &candidate, const QString &query, const Options &options = {});

// The candidates that match, best first; with an empty query, all of them in
// their resting order. Records point into `candidates`, which must outlive them.
QList<Record> rank(const QList<Candidate> &candidates, const QString &query, const Options &options = {});

} // namespace Ranker

// Decaying visit scores (core/Frecency.js): each visit adds 100 to a score
// that halves every 10 days. The anchor is when the score will have decayed
// to exactly 1, so it is stored once and never rewritten by time passing.
namespace Frecency {

constexpr int MaxSearchTerms = 20;

double score(std::optional<double> anchorSec, double nowSec);
double visit(std::optional<double> anchorSec, double nowSec);

struct Entry {
    std::optional<double> anchor = {}; // s
    qint64 openedAt = 0;               // ms
    QList<Ranker::SearchTerm> searchTerms;
};

Entry recordVisit(const std::optional<Entry> &prior, qint64 nowMs, const QString &searchTerm);

} // namespace Frecency
