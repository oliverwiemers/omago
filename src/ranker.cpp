#include "ranker.h"

#include <QCollator>
#include <QLocale>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace Ranker {

namespace {

const QString separators = QStringLiteral("\t\n -./()[]");
constexpr double Max = 9007199254740991.0; // Number.MAX_SAFE_INTEGER
constexpr double Neg = -std::numeric_limits<double>::infinity();

bool isSeparator(QChar c) { return separators.contains(c); }
bool lowerAlnum(QChar c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
bool upperAscii(QChar c) { return c >= 'A' && c <= 'Z'; }

int compareCollated(const QString &a, const QString &b) {
    // localeCompare(…, {numeric: true, sensitivity: "base"}).
    static QCollator collator = [] {
        QCollator c{QLocale(QLocale::English, QLocale::UnitedStates)};
        c.setNumericMode(true);
        c.setCaseSensitivity(Qt::CaseInsensitive);
        return c;
    }();
    return collator.compare(a, b);
}

int sign(double x) { return x < 0 ? -1 : (x > 0 ? 1 : 0); }

double heuristic(const Record &r) { return std::isfinite(r.candidate->sortHeuristic) ? r.candidate->sortHeuristic : 0; }

double comparePlain(const Record &a, const Record &b) {
    if (a.frecency != b.frecency)
        return b.frecency - a.frecency;
    if (a.hasAlias != b.hasAlias)
        return a.hasAlias ? -1 : 1;
    if (a.typePriority != b.typePriority)
        return b.typePriority - a.typePriority;
    const double h = heuristic(a) - heuristic(b);
    if (h != 0)
        return h;
    const int ext = compareCollated(a.candidate->extensionTitle, b.candidate->extensionTitle);
    if (ext != 0)
        return ext;
    return compareCollated(a.candidate->title, b.candidate->title);
}

bool hasStrongMatch(const Record &r) {
    return r.alias == AliasMatch::Exact || r.alias == AliasMatch::Prefix || r.titleMatch == TitleMatch::Exact
           || r.titleMatch == TitleMatch::Prefix || r.subtitleExact || r.searchTerm.kind == TermMatch::Exact
           || r.searchTerm.kind == TermMatch::Prefix;
}

int overboundsCount(const Record &r) { return r.searchTerm.kind == TermMatch::Overbounds ? r.searchTerm.count : 0; }

int searchTermClass(const TermMatch &m) {
    switch (m.kind) {
    case TermMatch::Exact:
        return 3;
    case TermMatch::Prefix:
        return 2;
    case TermMatch::Overbounds:
        return 1;
    default:
        return 0;
    }
}

int searchTermRank(const TermMatch &m) {
    return searchTermClass(m) * 10 + (m.kind == TermMatch::Overbounds ? m.count : 0);
}

struct Context {
    bool hasExactTitle = false;
    bool hasExactSearchTerm = false;
};

double compareMatched(const Record &a, const Record &b, const Context &context) {
    const bool aExactAlias = a.alias == AliasMatch::Exact, bExactAlias = b.alias == AliasMatch::Exact;
    if (aExactAlias != bExactAlias)
        return aExactAlias ? -1 : 1;

    const bool aTermExact = a.searchTerm.kind == TermMatch::Exact, bTermExact = b.searchTerm.kind == TermMatch::Exact;
    if (context.hasExactTitle && context.hasExactSearchTerm) {
        if (aTermExact != bTermExact)
            return aTermExact ? -1 : 1;
        if (aTermExact && bTermExact && a.frecency != b.frecency)
            return b.frecency - a.frecency;
    }

    if (a.isBoostedSearchTerm != b.isBoostedSearchTerm) {
        const Record &boosted = a.isBoostedSearchTerm ? a : b;
        const Record &other = a.isBoostedSearchTerm ? b : a;
        if (!(other.frecency > 1 && other.frecency > boosted.frecency))
            return a.isBoostedSearchTerm ? -1 : 1;
    }

    const bool aContact = a.typePriority == 0 && a.type == "contact";
    const bool bContact = b.typePriority == 0 && b.type == "contact";
    if (aContact != bContact) {
        const Record &contact = aContact ? a : b;
        const Record &rival = aContact ? b : a;
        const bool contactWins = (contact.frecency > 1 && contact.frecency > rival.frecency)
                                 || (hasStrongMatch(contact) && !hasStrongMatch(rival));
        if (!contactWins)
            return aContact ? 1 : -1;
    }

    if (context.hasExactTitle) {
        const bool aExactTitle = a.titleMatch == TitleMatch::Exact, bExactTitle = b.titleMatch == TitleMatch::Exact;
        if (aExactTitle && bExactTitle) {
            const int classDiff = searchTermRank(b.searchTerm) - searchTermRank(a.searchTerm);
            if (classDiff != 0)
                return classDiff;
            if (a.frecency != b.frecency)
                return b.frecency - a.frecency;
            return comparePlain(a, b);
        }
        if (aExactTitle != bExactTitle)
            return aExactTitle ? -1 : 1;
    }

    if (aTermExact != bTermExact)
        return aTermExact ? -1 : 1;
    if (aTermExact && bTermExact) {
        if (a.frecency != b.frecency)
            return b.frecency - a.frecency;
        return comparePlain(a, b);
    }

    if (a.subtitleExact != b.subtitleExact)
        return a.subtitleExact ? -1 : 1;
    if (a.subtitleExact && b.subtitleExact) {
        if (a.frecency != b.frecency)
            return b.frecency - a.frecency;
        if (a.titleScore != b.titleScore)
            return b.titleScore - a.titleScore;
        return comparePlain(a, b);
    }

    const bool aAliasPrefix = a.alias == AliasMatch::Prefix, bAliasPrefix = b.alias == AliasMatch::Prefix;
    if (aAliasPrefix != bAliasPrefix)
        return aAliasPrefix ? -1 : 1;
    const bool aTermPrefix = a.searchTerm.kind == TermMatch::Prefix, bTermPrefix = b.searchTerm.kind == TermMatch::Prefix;
    if (aTermPrefix != bTermPrefix)
        return aTermPrefix ? -1 : 1;
    if ((aAliasPrefix && bAliasPrefix) || (aTermPrefix && bTermPrefix)) {
        if (a.frecency != b.frecency)
            return b.frecency - a.frecency;
    }

    const int ao = overboundsCount(a), bo = overboundsCount(b);
    if ((ao >= 3 || bo >= 3) && ao != bo)
        return bo - ao;

    const double aBest = std::max(a.titleScore, a.subtitleScore);
    const double bBest = std::max(b.titleScore, b.subtitleScore);
    if (aBest != bBest)
        return bBest - aBest;
    if (a.flea && b.flea && aBest == -Max && a.keywordScore != b.keywordScore)
        return b.keywordScore - a.keywordScore;

    if (a.frecency != b.frecency)
        return b.frecency - a.frecency;
    if (a.flea && (aBest == Flea::Prefix || aBest == Flea::Word)) {
        const qsizetype shorter = a.candidate->title.size() - b.candidate->title.size();
        if (shorter != 0)
            return double(shorter);
    }
    if (a.titleScore != b.titleScore)
        return b.titleScore - a.titleScore;
    if (a.typePriority != b.typePriority)
        return b.typePriority - a.typePriority;
    const double h = heuristic(a) - heuristic(b);
    if (h != 0)
        return h;
    return compareCollated(a.candidate->title, b.candidate->title);
}

template <typename Compare>
QList<Record> stableSort(QList<Record> records, Compare compare) {
    std::stable_sort(records.begin(), records.end(),
                     [&](const Record &x, const Record &y) { return sign(compare(x, y)) < 0; });
    return records;
}

std::optional<double> pinOf(const Record &r) {
    const auto &p = r.candidate->pinPriority;
    return p && std::isfinite(*p) ? p : std::nullopt;
}

Context bucketContext(const QList<Record> &records) {
    Context context;
    for (const Record &r : records) {
        context.hasExactTitle |= r.titleMatch == TitleMatch::Exact;
        context.hasExactSearchTerm |= r.searchTerm.kind == TermMatch::Exact;
    }
    return context;
}

template <typename Then>
auto byPinThen(Then then) {
    return [then](const Record &a, const Record &b) {
        const double d = *pinOf(a) - *pinOf(b);
        return d != 0 ? d : then(a, b);
    };
}

Match fleaMatch(std::optional<int> score) {
    if (!score)
        return {};
    if (*score == Flea::Exact)
        return {Match::Exact, 0, 0};
    return Match::scored(*score);
}

Record fleaRecord(Record record, const Flea::Hit *hit, double frecency, qint64 nowMs) {
    const Candidate &c = *record.candidate;
    const QString &q = record.query;
    record.flea = true;
    record.keywordScore = -Max;
    record.searchTerm = searchTermMatch(c.searchTerms, q, frecency, c.openedAt, nowMs);
    if (hit) {
        record.keywordScore = matchScore(fleaMatch(hit->keyword));
        record.title = fleaMatch(hit->title);
        record.titleScore = matchScore(record.title);
        record.subtitle = fleaMatch(hit->subtitle);
        record.subtitleExact = record.subtitle->exact();
        record.subtitleScore = matchScore(*record.subtitle);
        if (hit->title == Flea::Exact || hit->alternate == Flea::Exact)
            record.titleMatch = TitleMatch::Exact;
        else if (hit->title == Flea::Prefix || hit->alternate == Flea::Prefix)
            record.titleMatch = TitleMatch::Prefix;
        if (hit->alternate)
            record.titleScore = std::max(record.titleScore, matchScore(fleaMatch(hit->alternate)));
    }
    record.textMatched = record.alias != AliasMatch::Unmatched || hit;
    record.isMatching = c.alwaysMatching || record.textMatched;
    return record;
}

} // namespace

Normalized normalize(const QString &text) {
    Normalized out;
    out.boundaries.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i)
        out.boundaries << (i > 0 && lowerAlnum(text.at(i - 1)) && upperAscii(text.at(i)));
    out.text = text.toLower();
    return out;
}

QString transliterate(const QString &text) {
    static const QHash<QChar, QString> translit = {
        {QChar(0x00DF), "ss"}, {QChar(0x00E6), "ae"}, {QChar(0x00C6), "AE"}, {QChar(0x00F8), "o"},
        {QChar(0x00D8), "O"},  {QChar(0x0111), "d"},  {QChar(0x0110), "D"},  {QChar(0x0142), "l"},
        {QChar(0x0141), "L"},  {QChar(0x0153), "oe"}, {QChar(0x0152), "OE"}, {QChar(0x00FE), "th"},
        {QChar(0x00DE), "Th"}, {QChar(0x00F0), "d"},  {QChar(0x00D0), "D"},  {QChar(0x0131), "i"},
        {QChar(0x0127), "h"},  {QChar(0x0126), "H"},
    };
    const QString decomposed = text.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.unicode() >= 0x0300 && c.unicode() <= 0x036F)
            continue;
        const auto it = translit.constFind(c);
        if (it != translit.constEnd())
            out += *it;
        else
            out += c;
    }
    return out;
}

Match fuzzyMatch(const QString &target, const QString &query, bool literalQueryDots) {
    const Normalized tn = normalize(target);
    const QString &t = tn.text;
    const QList<bool> &bounds = tn.boundaries;
    const QString q = query.toLower();
    auto querySep = [&](QChar c) { return literalQueryDots && c == '.' ? false : isSeparator(c); };
    auto boundaryAt = [&](qsizetype e) { return e < bounds.size() && bounds.at(e); };

    if (q.isEmpty())
        return {};
    if (t == q)
        return {Match::Exact, 0, 0};

    int sepCount = 0;
    for (const QChar c : q)
        if (querySep(c))
            ++sepCount;
    const int u = int(q.size()) - sepCount;
    if (u > t.size())
        return {};

    if (u > 2) {
        qsizetype ti = 0;
        for (const QChar qc : q) {
            if (querySep(qc)) {
                for (qsizetype s = ti; s < t.size(); ++s) {
                    if (isSeparator(t.at(s))) {
                        ti = s + 1;
                        break;
                    }
                }
                continue;
            }
            const qsizetype found = t.indexOf(qc, ti);
            if (found < 0)
                return {};
            ti = found + 1;
        }
    }

    const int n = int(t.size());
    std::vector<double> prev;
    bool hasPrev = false;
    int d = -1;
    int p = 0;
    int skipped = 0;

    for (qsizetype row = 0; row < q.size(); ++row) {
        const QChar ch = q.at(row);
        const bool chSep = querySep(ch);
        std::vector<double> cur(size_t(n), Neg);
        int firstCol = -1;
        const int end = std::min(n, n - (u - 1 - p));

        for (int e = d + 1; e < end; ++e) {
            const QChar tc = t.at(e);
            const bool sepMatch = chSep && isSeparator(tc);
            if (!(tc == ch || sepMatch))
                continue;

            double cellScore;
            if (sepMatch) {
                cellScore = 1;
            } else if (p == 0 && e == 0) {
                cellScore = 4;
            } else {
                const bool wordStart = boundaryAt(e) || (e > 0 && isSeparator(t.at(e - 1)));
                cellScore = (wordStart && !isSeparator(tc)) ? 3 : 2;
            }

            double cell = Neg;
            if (p == 0) {
                cell = cellScore;
            } else {
                for (int r = d; r < e; ++r) {
                    if (prev[size_t(r)] == Neg)
                        continue;
                    const double v = prev[size_t(r)] + cellScore - (r == e - 1 ? 0 : 1);
                    if (v > cell)
                        cell = v;
                }
            }
            if (cell == Neg)
                continue;
            cur[size_t(e)] = cell;
            if (firstCol < 0)
                firstCol = e;
        }

        if (firstCol >= 0) {
            d = firstCol;
            ++p;
            prev = std::move(cur);
            hasPrev = true;
        } else if (chSep) {
            ++skipped;
        } else {
            return {};
        }
    }

    if (!hasPrev)
        return {};
    double best = Neg;
    for (const double v : prev)
        best = std::max(best, v);
    if (best == Neg)
        return {};
    return Match::scored(best, skipped);
}

double matchScore(const Match &match) {
    if (match.exact())
        return Max;
    if (match.unmatched())
        return -Max;
    return match.score;
}

bool passesThreshold(const Match &match, int queryLength, const QString &sensitivity) {
    if (match.exact())
        return true;
    if (match.unmatched())
        return false;
    const QString mode = sensitivity.isEmpty() ? QStringLiteral("medium") : sensitivity;
    const int len = queryLength - match.skipped;
    if (mode == "low")
        return true;
    if (mode == "high")
        return match.score > 2 * len;
    return match.score >= 1.5 * (len - 2) + 4;
}

AliasMatch aliasMatch(const QString &alias, const QString &query) {
    const QString a = alias.toLower();
    const QString q = query.toLower();
    if (a.isEmpty() || q.isEmpty())
        return AliasMatch::Unmatched;
    if (a == q)
        return AliasMatch::Exact;
    if (a.size() > q.size() && a.startsWith(q))
        return AliasMatch::Prefix;
    return AliasMatch::Unmatched;
}

TermMatch searchTermMatch(const QList<SearchTerm> &terms, const QString &query, double frecency,
                          std::optional<qint64> openedAtMs, qint64 nowMs) {
    const TermMatch none;
    if (terms.isEmpty() || !(frecency > 1) || !openedAtMs || nowMs - *openedAtMs > SearchTermWindowMs)
        return none;
    const QString q = query.toLower();
    if (q.isEmpty())
        return none;

    TermMatch best = none;
    for (const SearchTerm &raw : terms) {
        const QString s = raw.term.toLower();
        if (s.isEmpty())
            continue;
        TermMatch m = none;
        if (s == q) {
            m = {TermMatch::Exact, 0};
        } else if (s.size() > q.size() && s.startsWith(q)) {
            m = {TermMatch::Prefix, 0};
        } else if (q.startsWith(s)) {
            const int leftover = int(q.size() - s.size());
            if (leftover >= 1 && leftover <= 3)
                m = {TermMatch::Overbounds, leftover};
        }
        if (searchTermRank(m) > searchTermRank(best))
            best = m;
    }
    return best;
}

bool wholeWordIn(const QString &title, const QString &query) {
    const Normalized tn = normalize(title);
    const QString &t = tn.text;
    const QList<bool> &b = tn.boundaries;
    auto boundaryAt = [&](qsizetype at) { return at < b.size() && b.at(at); };
    qsizetype from = 0;
    while (true) {
        const qsizetype at = t.indexOf(query, from);
        if (at < 0)
            return false;
        const qsizetype endAt = at + query.size();
        const bool startOk = at == 0 || isSeparator(t.at(at - 1)) || boundaryAt(at);
        const bool endOk = endAt == t.size() || (endAt < t.size() && isSeparator(t.at(endAt))) || boundaryAt(endAt);
        if (startOk && endOk)
            return true;
        from = at + 1;
    }
}

int typePriority(const QString &type) {
    static const QHash<QString, int> priorities = {
        {"application", 5}, {"command", 4}, {"quicklink", 3},      {"menu-bar", 3},
        {"preference", 1},  {"file", 1},    {"calendar-event", 1}, {"contact", 0},
    };
    return priorities.value(type, 0);
}

Record buildRecord(const Candidate &c, const QString &query, const Options &opts) {
    const QString &sensitivity = opts.sensitivity;
    const bool literalDots = opts.literalQueryDots;
    const QString q = query.trimmed().toLower();
    const QString tq = transliterate(q);
    const double frecency = std::isfinite(c.frecency) ? c.frecency : 1;

    Record record;
    record.candidate = &c;
    record.query = q;
    record.type = c.type;
    record.typePriority = typePriority(c.type);
    record.frecency = frecency;
    record.hasAlias = !c.alias.isEmpty();
    record.alias = aliasMatch(c.alias, q);
    record.titleScore = -Max;
    record.subtitleScore = -Max;
    record.isMatching = c.alwaysMatching;
    if (q.isEmpty())
        return record;

    record.isBoostedSearchTerm = std::any_of(c.boostedTerms.begin(), c.boostedTerms.end(),
                                             [&](const QString &term) { return term.toLower() == q; });

    if (opts.fleaHits) {
        const auto it = opts.fleaHits->constFind(c.id);
        return fleaRecord(record, it == opts.fleaHits->constEnd() ? nullptr : &*it, frecency, opts.nowMs);
    }

    QString title = transliterate(c.title);
    if (tq.startsWith('/')) {
        const qsizetype slash = title.indexOf('/');
        if (slash >= 0)
            title[slash] = ' ';
    }
    const QString titleLower = title.toLower();
    const QStringList &alternates = c.alternateTitles;
    record.title = fuzzyMatch(title, tq, literalDots);
    if (record.title.exact())
        record.titleMatch = TitleMatch::Exact;
    else if (titleLower.startsWith(q)
             || std::any_of(alternates.begin(), alternates.end(), [&](const QString &a) { return a.toLower().startsWith(q); }))
        record.titleMatch = TitleMatch::Prefix;
    record.titleScore = matchScore(record.title);

    for (const QString &a : alternates)
        record.alternates << fuzzyMatch(a, q, literalDots);

    const QString &subtitle = c.subtitle;
    if (!subtitle.isEmpty() && subtitle.toLower() != c.title.toLower()) {
        record.subtitle = fuzzyMatch(subtitle, q, literalDots);
        record.subtitleExact = record.subtitle->exact();
        record.subtitleScore = matchScore(*record.subtitle);
    }

    QStringList keywords = c.keywords;
    if (!subtitle.isEmpty()) {
        keywords << c.title + " " + subtitle;
        keywords << subtitle + " " + c.title;
    }
    if (!c.bundleId.isEmpty() && q.contains('.'))
        keywords << c.bundleId;
    for (const QString &k : keywords)
        record.keywords << fuzzyMatch(k, q, literalDots);

    record.searchTerm = searchTermMatch(c.searchTerms, q, frecency, c.openedAt, opts.nowMs);

    static const QRegularExpression whitespace("\\s");
    if (q.size() >= 3 && !q.contains(whitespace)) {
        if (!record.title.exact() && wholeWordIn(title, tq)) {
            const double floor = 4 + double(q.size() - 1) * 2 + 0.5;
            if (record.titleScore < floor)
                record.titleScore = floor;
        }
        const bool exactAlternate =
            std::any_of(record.alternates.begin(), record.alternates.end(), [](const Match &m) { return m.exact(); });
        if (exactAlternate) {
            record.titleMatch = TitleMatch::Exact;
        } else {
            for (const Match &m : record.alternates)
                record.titleScore = std::max(record.titleScore, matchScore(m));
        }
    }

    const int len = int(q.size());
    auto passes = [&](const Match &m) { return passesThreshold(m, len, sensitivity); };
    record.textMatched = record.alias != AliasMatch::Unmatched || passes(record.title)
                         || std::any_of(record.alternates.begin(), record.alternates.end(), passes)
                         || (record.subtitle && passes(*record.subtitle))
                         || std::any_of(record.keywords.begin(), record.keywords.end(), passes);
    record.isMatching = c.alwaysMatching || record.textMatched;
    return record;
}

QList<Record> rank(const QList<Candidate> &candidates, const QString &query, const Options &options) {
    const QString q = query.trimmed();
    QList<Record> records;
    records.reserve(candidates.size());
    for (const Candidate &c : candidates)
        records << buildRecord(c, q, options);

    if (q.isEmpty()) {
        QList<Record> pinned, rest;
        for (const Record &r : records)
            (pinOf(r) ? pinned : rest) << r;
        return stableSort(pinned, byPinThen(comparePlain)) + stableSort(rest, comparePlain);
    }

    QList<Record> b1, b2, b3, b4;
    for (const Record &r : records) {
        if (!r.isMatching)
            continue;
        const bool isPinned = pinOf(r).has_value();
        if (isPinned && r.textMatched)
            b1 << r;
        else if (isPinned)
            b2 << r;
        else if (r.textMatched)
            b3 << r;
        else
            b4 << r;
    }
    const Context c1 = bucketContext(b1), c3 = bucketContext(b3);
    return stableSort(b1, byPinThen([&](const Record &a, const Record &b) { return compareMatched(a, b, c1); }))
           + stableSort(b2, byPinThen(comparePlain))
           + stableSort(b3, [&](const Record &a, const Record &b) { return compareMatched(a, b, c3); })
           + stableSort(b4, comparePlain);
}

} // namespace Ranker

namespace Frecency {

namespace {

const double Lambda = std::log(2.0) / 10;
constexpr double Day = 86400;
constexpr double ExpGuard = 709.78;
constexpr double VisitBonus = 100;

} // namespace

double score(std::optional<double> anchorSec, double nowSec) {
    if (!anchorSec || !std::isfinite(*anchorSec) || !std::isfinite(nowSec))
        return 1;
    return std::max(1.0, std::exp(std::min(ExpGuard, Lambda * (*anchorSec - nowSec) / Day)));
}

double visit(std::optional<double> anchorSec, double nowSec) {
    const double t = nowSec;
    const double a = anchorSec && std::isfinite(*anchorSec) ? std::max(*anchorSec, t) : t;
    const double s = std::max(1.0, std::exp(std::min(ExpGuard, Lambda * (a - t) / Day)));
    const double s2 = s + VisitBonus;
    if (!(s2 >= 1))
        return t;
    return t + Day * std::log(std::min(s2, std::numeric_limits<double>::max())) / Lambda;
}

Entry recordVisit(const std::optional<Entry> &prior, qint64 nowMs, const QString &searchTerm) {
    const double nowSec = double(nowMs) / 1000;
    QList<Ranker::SearchTerm> terms = prior ? prior->searchTerms : QList<Ranker::SearchTerm>{};
    const QString term = searchTerm.trimmed().toLower();
    if (!term.isEmpty()) {
        terms.removeIf([&](const Ranker::SearchTerm &t) { return t.term == term; });
        terms << Ranker::SearchTerm{term, nowMs};
        if (terms.size() > MaxSearchTerms)
            terms = terms.mid(terms.size() - MaxSearchTerms);
    }
    Entry entry;
    entry.anchor = visit(prior ? prior->anchor : std::nullopt, nowSec);
    entry.openedAt = nowMs;
    entry.searchTerms = terms;
    return entry;
}

} // namespace Frecency
