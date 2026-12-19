#include "matcher.h"

#include <QVarLengthArray>
#include <algorithm>

namespace {

// A name longer than this is matched on its start; nobody types past it.
constexpr int MaxName = 160;
constexpr int MaxWord = 48;

constexpr int Letter = 16;      // every letter that lands
constexpr int Start = 40;       // on the first letter of the name
constexpr int WordStart = 28;   // on the first letter of a word or a camelCase hump
constexpr int Adjacent = 22;    // right after the letter before it
constexpr int GapOpen = 6;      // leaving letters out between two that landed
constexpr int GapMore = 1;      // each further letter left out
constexpr int Exact = 120;      // the query is the whole name
constexpr int Prefix = 60;      // the name starts with the query
constexpr int Unreached = -1000000;

bool isBoundary(QChar before, QChar at) {
    if (!before.isLetterOrNumber())
        return true;
    if (before.isLower() && at.isUpper())
        return true;
    return before.isDigit() != at.isDigit();
}

// The best way to land one word in the name. Each letter either follows the
// one before it or opens a gap, and the table keeps the best score for every
// (letter, position) so the letters end up where they score most rather than
// where they first fit: "ff" lands on the two capitals of FireFox.
Match matchWord(const QString &word, const QString &name) {
    const int m = qMin<int>(word.size(), MaxWord);
    const int n = qMin<int>(name.size(), MaxName);
    if (m == 0 || n < m)
        return {};

    QVarLengthArray<QChar, MaxName> lower(n);
    for (int j = 0; j < n; ++j)
        lower[j] = name[j].toLower();
    QVarLengthArray<QChar, MaxWord> letters(m);
    for (int i = 0; i < m; ++i)
        letters[i] = word[i].toLower();

    // Most names don't fit at all; find that out before filling a table.
    for (int i = 0, j = 0; i < m; ++i, ++j) {
        while (j < n && lower[j] != letters[i])
            ++j;
        if (j == n)
            return {};
    }

    // best[i][j]: the highest score with letter i landed at position j.
    // from[i][j]: where letter i - 1 was for that score.
    QVarLengthArray<int, 2048> best(m * n);
    QVarLengthArray<int, 2048> from(m * n);
    for (int i = 0; i < m; ++i) {
        // The best of the row above reachable by leaving letters out, and where.
        int carried = Unreached, carriedAt = -1;
        for (int j = 0; j < n; ++j) {
            int &cell = best[i * n + j];
            cell = Unreached;
            from[i * n + j] = -1;

            if (i > 0 && j >= 2) {
                const int opened = best[(i - 1) * n + j - 2] - GapOpen;
                const int extended = carried - GapMore;
                if (opened >= extended) {
                    carried = opened;
                    carriedAt = j - 2;
                } else {
                    carried = extended;
                }
            }
            if (lower[j] != letters[i])
                continue;

            int bonus = Letter;
            if (j == 0)
                bonus += Start;
            else if (isBoundary(name[j - 1], name[j]))
                bonus += WordStart;

            if (i == 0) {
                // Letters before the first that landed cost a little, so a
                // fit near the start of the name wins over one further in.
                cell = bonus - qMin(j, 12);
                continue;
            }
            const int follows = j >= 1 ? best[(i - 1) * n + j - 1] : Unreached;
            if (follows > Unreached && follows + Adjacent >= carried) {
                cell = follows + Adjacent + bonus;
                from[i * n + j] = j - 1;
            } else if (carried > Unreached) {
                cell = carried + bonus;
                from[i * n + j] = carriedAt;
            }
        }
    }

    int end = -1;
    for (int j = 0; j < n; ++j)
        if (best[(m - 1) * n + j] > Unreached && (end < 0 || best[(m - 1) * n + j] > best[(m - 1) * n + end]))
            end = j;
    if (end < 0)
        return {};

    Match result;
    result.score = best[(m - 1) * n + end];
    result.positions.resize(m);
    for (int i = m - 1, j = end; i >= 0; --i) {
        result.positions[i] = j;
        j = from[i * n + j];
    }
    if (result.positions.constFirst() == 0 && result.positions.constLast() == m - 1)
        result.score += name.size() == m ? Exact : Prefix;
    // Between two names the query fits equally, the shorter is the closer one.
    result.score -= qMin<int>(name.size() - m, 24) / 2;
    result.score = qMax(result.score, 1);
    return result;
}

} // namespace

Match Matcher::match(const QString &query, const QString &name) {
    const QStringList words = query.split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return {};
    if (words.size() == 1)
        return matchWord(words.constFirst(), name);

    // The query as typed, spaces and all, when it fits that way ("final cut");
    // otherwise each word wherever it fits ("cut final").
    Match whole = matchWord(query.trimmed(), name);
    Match parts;
    for (const QString &word : words) {
        const Match part = matchWord(word, name);
        if (!part.matched())
            return whole;
        parts.score += part.score;
        parts.positions += part.positions;
    }
    parts.score = parts.score * 4 / 5;
    if (whole.score >= parts.score)
        return whole;
    std::sort(parts.positions.begin(), parts.positions.end());
    parts.positions.erase(std::unique(parts.positions.begin(), parts.positions.end()), parts.positions.end());
    return parts;
}

Match Matcher::match(const QString &query, const Item &item) {
    Match best = match(query, item.title);
    for (int k = 0; k < item.keys.size(); ++k) {
        Match hidden = match(query, item.keys[k]);
        hidden.score = hidden.score * 9 / 10;
        if (hidden.score > best.score) {
            best = hidden;
            best.key = k;
        }
    }
    return best;
}
