#include "flea.h"

#include <QtAlgorithms>
#include <algorithm>
#include <climits>

namespace Flea {

namespace {

constexpr int Dead = INT_MIN / 4;
// State::advance's bonuses for a matched letter that continues a run, starts
// a word, or sits in the basename (a name here is always its own basename).
constexpr int RunBonus = 8;
constexpr int BoundaryBonus = 6;
constexpr int BasenameBonus = 4;

bool separator(char32_t c) { return c == '/' || c == '-' || c == '_' || c == '.' || c == ' '; }
bool upper(char32_t c) { return QChar::isUpper(c); }
char32_t lower(char32_t c) { return QChar::toLower(c); }
bool alphabetic(char32_t c) { return QChar::isLetter(c); }
bool alphanumeric(char32_t c) { return QChar::isLetterOrNumber(c); }
bool asciiAlphabetic(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
// Only letters take an edit; digits and punctuation must match literally.
bool editable(char32_t c) { return alphabetic(c); }

std::vector<char32_t> characters(const QString &text) {
    const QList<uint> ucs4 = text.toUcs4();
    return std::vector<char32_t>(ucs4.begin(), ucs4.end());
}

int editBudget(const std::vector<char32_t> &query) {
    const auto count = std::count_if(query.begin(), query.end(), alphanumeric);
    if (!query.empty() && !alphanumeric(query.front()))
        return 0;
    if (count >= 8)
        return 2;
    if (count >= 4)
        return 1;
    return 0;
}

// The listed distance, else the shadow of an unrestricted one, so the match
// set still only shrinks as the query grows.
std::optional<int> reported(int best, int plain, int budget) {
    if (best <= budget)
        return best;
    if (plain <= budget)
        return Shadow + plain;
    return std::nullopt;
}

int popcount(quint32 bits) { return int(qPopulationCount(bits)); }

} // namespace

Sensitivity sensitivity(const QString &name) {
    if (name == "low")
        return Sensitivity::Low;
    if (name == "high")
        return Sensitivity::High;
    return Sensitivity::Medium;
}

std::vector<Letter> fold(const QString &text) {
    std::vector<Letter> letters;
    const std::vector<char32_t> chars = characters(text);
    letters.reserve(chars.size());
    for (size_t at = 0; at < chars.size(); ++at) {
        const char32_t c = chars[at];
        const bool boundary = at == 0 || separator(chars[at - 1]) || (upper(c) && !upper(chars[at - 1]));
        letters.push_back({lower(c), boundary});
    }
    return letters;
}

Matcher::Matcher(const QString &query) {
    for (const char32_t c : characters(query))
        m_needle.push_back(lower(c));
    m_budget = editBudget(characters(query));

    // Short ASCII queries use the edit automaton packed into bit sets.
    const bool ascii = std::all_of(m_needle.begin(), m_needle.end(), [](char32_t c) { return c < 128; });
    if (m_needle.size() < 64 && ascii) {
        m_plan.goal = quint64(1) << m_needle.size();
        int length = 0;
        quint32 bits = 0;
        for (size_t at = 0; at < m_needle.size(); ++at) {
            const char32_t c = m_needle[at];
            m_plan.equal[c] |= quint64(1) << at;
            if (editable(c)) {
                m_plan.letters |= quint64(1) << at;
                ++length;
                bits |= quint32(1) << (lower(c) - 'a');
            } else {
                m_plan.segments.push_back({length, bits});
                m_plan.literals.push_back(c);
                length = 0;
                bits = 0;
            }
        }
        m_plan.segments.push_back({length, bits});
    }
    m_best.assign(m_needle.size() + 1, Dead);
    m_end.assign(m_needle.size() + 1, Dead);
}

std::optional<int> Matcher::name(const QString &text) {
    if (m_needle.empty())
        return 0;
    const std::vector<Letter> letters = fold(text);
    const size_t n = m_needle.size();
    auto prefix = [&](size_t at) {
        if (at + n > letters.size())
            return false;
        for (size_t i = 0; i < n; ++i)
            if (letters[at + i].lower != m_needle[i])
                return false;
        return true;
    };
    if (prefix(0))
        return letters.size() == n ? Exact : Prefix;
    for (size_t at = 1; at < letters.size(); ++at)
        if (letters[at].boundary && prefix(at))
            return Word;

    size_t at = 0;
    for (const Letter &letter : letters)
        if (at < n && m_needle[at] == letter.lower)
            ++at;
    if (at == n) {
        // Descending query positions keep the previous column in place.
        std::fill(m_best.begin(), m_best.end(), Dead);
        m_best[0] = 0;
        std::fill(m_end.begin(), m_end.end(), Dead);
        int hit = Dead;
        for (const Letter &letter : letters) {
            for (size_t k = n; k >= 1; --k) {
                const int matched = m_needle[k - 1] == letter.lower
                                        ? std::max(m_best[k - 1], m_end[k - 1] + RunBonus)
                                              + (letter.boundary ? BoundaryBonus : 0) + BasenameBonus
                                        : Dead;
                m_best[k] = std::max(m_best[k] - 1, matched);
                m_end[k] = matched;
            }
            hit = std::max(hit, m_end[n]);
        }
        if (hit <= Dead / 2)
            return std::nullopt;
        return Name + std::clamp(hit, -HitSpan, HitSpan);
    }
    if (const auto edits = distance(letters))
        return Typo - *edits * 1000;
    return std::nullopt;
}

std::optional<int> Matcher::distance(const std::vector<Letter> &hay) {
    if (m_budget == 0)
        return std::nullopt;
    if (m_plan.goal == 0)
        return scratchDistance(hay);
    return bitDistance(hay);
}

// An edit cannot cross a literal, so length and missing-letter costs add
// across its segments.
bool Matcher::possible(const std::vector<Letter> &hay) const {
    if (!trailingPossible(hay))
        return false;
    const int size = int(hay.size());
    for (int start = 0; start < size; ++start) {
        if (!hay[start].boundary)
            continue;
        int at = start;
        int spent = 0;
        bool valid = true;
        for (size_t part = 0; part < m_plan.segments.size(); ++part) {
            const auto [wanted, required] = m_plan.segments[part];
            const bool last = part == m_plan.literals.size();
            int length = 0;
            quint32 bits = 0;
            bool over = false;
            while (at < size && alphabetic(hay[at].lower)) {
                if (length == wanted + m_budget) {
                    over = !last;
                    break;
                }
                const char32_t c = hay[at].lower;
                if (asciiAlphabetic(c))
                    bits |= quint32(1) << (lower(c) - 'a');
                ++length;
                ++at;
            }
            const int shortBy = last ? std::max(0, wanted - length) : std::abs(wanted - length);
            spent += std::max(shortBy, popcount(required & ~bits));
            if (over || spent > m_budget) {
                valid = false;
                break;
            }
            if (last)
                return true;
            if (at == size || hay[at].lower != m_plan.literals[part]) {
                valid = false;
                break;
            }
            ++at;
        }
        if (valid)
            return true;
    }
    return false;
}

// The segment before the last literal must fit immediately before one
// occurrence of that literal.
bool Matcher::trailingPossible(const std::vector<Letter> &hay) const {
    if (m_plan.literals.empty())
        return true;
    const char32_t literal = m_plan.literals.back();
    const size_t part = m_plan.literals.size() - 1;
    const auto [wanted, required] = m_plan.segments[part];
    for (int end = int(hay.size()) - 1; end >= 0; --end) {
        if (hay[end].lower != literal)
            continue;
        int at = end;
        int length = 0;
        quint32 bits = 0;
        while (at > 0 && length < wanted + m_budget && alphabetic(hay[at - 1].lower)) {
            --at;
            ++length;
            const char32_t c = hay[at].lower;
            if (asciiAlphabetic(c))
                bits |= quint32(1) << (lower(c) - 'a');
        }
        if (part > 0 && at > 0 && alphabetic(hay[at - 1].lower))
            continue;
        const int shortBy = part == 0 ? std::max(0, wanted - length) : std::abs(wanted - length);
        if (std::max(shortBy, popcount(required & ~bits)) <= m_budget)
            return true;
    }
    return false;
}

std::optional<int> Matcher::bitDistance(const std::vector<Letter> &hay) const {
    if (!possible(hay))
        return std::nullopt;
    const int budget = m_budget;
    const quint64 letters = m_plan.letters;
    const quint64 goal = m_plan.goal;
    // Layer 0 holds states without a dropped query letter, layer 1 states
    // with one, which may only end at a word end.
    quint64 start[2][3] = {{1, 1, 1}, {0, 0, 0}};
    for (int e = 1; e <= budget; ++e)
        start[1][e] = start[1][e - 1] | (((start[0][e - 1] | start[1][e - 1]) & letters) << 1);
    quint64 previous[2][3] = {};
    quint64 older[2][3] = {};
    char32_t last = 0;
    bool lastEditable = false;
    int best = budget + 1;
    int plain = budget + 1;
    auto equalOf = [&](char32_t c) { return c < 128 ? m_plan.equal[c] : quint64(0); };
    const size_t size = hay.size();
    for (size_t at = 0; at < size; ++at) {
        const char32_t c = hay[at].lower;
        const bool isEditable = alphabetic(c);
        if (hay[at].boundary)
            for (int layer = 0; layer < 2; ++layer)
                for (int e = 0; e <= budget; ++e)
                    previous[layer][e] |= start[layer][e];
        const quint64 equal = equalOf(c);
        const quint64 before = lastEditable ? equalOf(last) : 0;
        const bool ends = at + 1 == size || !alphabetic(hay[at + 1].lower) || hay[at + 1].boundary;
        quint64 current[2][3] = {};
        for (int e = 0; e <= budget; ++e) {
            for (int layer = 0; layer < 2; ++layer) {
                current[layer][e] = (previous[layer][e] & equal) << 1;
                if (e > 0) {
                    current[layer][e] |= current[layer][e - 1];
                    if (isEditable) {
                        current[layer][e] |= previous[layer][e - 1] | ((previous[layer][e - 1] & letters) << 1);
                        current[layer][e] |= (older[layer][e - 1] & equal & (before >> 1)) << 2;
                    }
                }
            }
            if (e > 0)
                current[1][e] |= ((current[0][e - 1] | current[1][e - 1]) & letters) << 1;
            if ((current[0][e] & goal) != 0 || (ends && (current[1][e] & goal) != 0))
                best = std::min(best, e);
            if (((current[0][e] | current[1][e]) & goal) != 0)
                plain = std::min(plain, e);
        }
        std::copy(&previous[0][0], &previous[0][0] + 6, &older[0][0]);
        std::copy(&current[0][0], &current[0][0] + 6, &previous[0][0]);
        last = c;
        lastEditable = isEditable;
    }
    return reported(best, plain, budget);
}

// Banded optimal-string-alignment distance at word starts, for queries the
// bit sets can't hold.
std::optional<int> Matcher::scratchDistance(const std::vector<Letter> &hay) {
    const int budget = m_budget;
    const std::vector<char32_t> &query = m_needle;
    const int q = int(query.size());
    const int size = int(hay.size());
    int best = budget + 1;
    int plain = budget + 1;
    auto wordEnd = [&](int at) { return at == size || !editable(hay[at].lower) || hay[at].boundary; };
    for (int start = 0; start < size; ++start) {
        if (!hay[start].boundary || size - start + budget < q)
            continue;
        const int len = std::min(size - start, q + budget);
        for (int layer = 0; layer < 2; ++layer) {
            m_older[layer].resize(len + 1, budget + 1);
            m_previous[layer].resize(len + 1, budget + 1);
            m_current[layer].resize(len + 1, budget + 1);
            std::fill(m_previous[layer].begin(), m_previous[layer].end(), budget + 1);
        }
        m_previous[0][0] = 0;
        for (int j = 1; j <= std::min(len, budget); ++j)
            m_previous[0][j] = editable(hay[start + j - 1].lower) ? m_previous[0][j - 1] + 1 : budget + 1;
        for (int i = 1; i <= q; ++i) {
            for (int layer = 0; layer < 2; ++layer)
                std::fill(m_current[layer].begin(), m_current[layer].end(), budget + 1);
            if (editable(query[i - 1]))
                m_current[1][0] = std::min(m_previous[0][0], m_previous[1][0]) + 1;
            int low = m_current[1][0];
            for (int j = std::max(1, i - budget); j <= std::min(len, i + budget); ++j) {
                const char32_t a = query[i - 1];
                const char32_t b = hay[start + j - 1].lower;
                for (int layer = 0; layer < 2; ++layer) {
                    const std::vector<int> &previous = m_previous[layer];
                    int value = a == b                          ? previous[j - 1]
                                : editable(a) && editable(b) ? previous[j - 1] + 1
                                                              : budget + 1;
                    if (layer == 1 && editable(a))
                        value = std::min(value, std::min(m_previous[0][j], m_previous[1][j]) + 1);
                    if (editable(b))
                        value = std::min(value, m_current[layer][j - 1] + 1);
                    if (i > 1 && j > 1 && a == hay[start + j - 2].lower && query[i - 2] == b && editable(a) && editable(b))
                        value = std::min(value, m_older[layer][j - 2] + 1);
                    m_current[layer][j] = std::min(value, budget + 1);
                    low = std::min(low, value);
                }
            }
            for (int layer = 0; layer < 2; ++layer) {
                std::swap(m_older[layer], m_previous[layer]);
                std::swap(m_previous[layer], m_current[layer]);
            }
            if (low > budget)
                break;
            if (i == q) {
                for (int j = std::max(0, q - budget); j <= len; ++j) {
                    best = std::min(best, m_previous[0][j]);
                    plain = std::min({plain, m_previous[0][j], m_previous[1][j]});
                    if (wordEnd(start + j))
                        best = std::min(best, m_previous[1][j]);
                }
            }
        }
    }
    return reported(best, plain, budget);
}

void Catalog::load(const QList<Entry> &entries) {
    m_entries.clear();
    m_entries.reserve(entries.size());
    for (Entry entry : entries) {
        // The title and subtitle together, both ways round, find "Web Browser
        // Firefox" too; a subtitle that only repeats the title is no channel.
        if (!entry.subtitle.isEmpty()) {
            entry.keywords << entry.title + " " + entry.subtitle << entry.subtitle + " " + entry.title;
            if (entry.subtitle.toLower() == entry.title.toLower())
                entry.subtitle.clear();
        }
        m_entries << entry;
    }
}

QHash<int, Hit> Catalog::search(const QString &query, Sensitivity sensitivity) const {
    QHash<int, Hit> hits;
    if (query.isEmpty())
        return hits;
    Matcher matcher(query);
    auto score = [&](const QString &text) -> std::optional<int> {
        const auto found = matcher.name(text);
        if (!found || *found <= ShadowTypo || (sensitivity == Sensitivity::High && *found < Name - HitSpan))
            return std::nullopt;
        return found;
    };
    auto best = [&](const QStringList &texts) {
        std::optional<int> top;
        for (const QString &text : texts)
            if (const auto found = score(text); found && (!top || *found > *top))
                top = found;
        return top;
    };
    const bool dotted = query.contains('.');
    for (int index = 0; index < m_entries.size(); ++index) {
        const Entry &entry = m_entries.at(index);
        Hit hit;
        hit.title = score(entry.title);
        hit.alternate = best(entry.alternateTitles);
        if (!entry.subtitle.isEmpty())
            hit.subtitle = score(entry.subtitle);
        hit.keyword = best(entry.keywords);
        if (dotted && !entry.bundleId.isEmpty())
            if (const auto found = score(entry.bundleId); found && (!hit.keyword || *found > *hit.keyword))
                hit.keyword = found;
        if (hit.title || hit.alternate || hit.subtitle || hit.keyword)
            hits.insert(index, hit);
    }
    return hits;
}

} // namespace Flea
