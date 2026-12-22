#include "emoji.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <limits>

namespace {

// The groups of the bundled data, as Unicode names them, for the catalogs.
[[maybe_unused]] const char *const GroupNames[] = {
    QT_TR_NOOP("Smileys & Emotion"), QT_TR_NOOP("People & Body"), QT_TR_NOOP("Animals & Nature"),
    QT_TR_NOOP("Food & Drink"),      QT_TR_NOOP("Travel & Places"), QT_TR_NOOP("Activities"),
    QT_TR_NOOP("Objects"),           QT_TR_NOOP("Symbols"),       QT_TR_NOOP("Flags"),
};

bool isWordBreak(QChar c) { return c.isSpace() || c == ':' || c == '_' || c == '-'; }

// Whether `word` starts a word of `text` (after its start, a space, a colon,
// an underscore or a hyphen), and with `whole`, also ends one.
bool startsWord(const QString &text, const QString &word, bool whole) {
    if (word.isEmpty())
        return false;
    for (qsizetype at = text.indexOf(word); at >= 0; at = text.indexOf(word, at + 1)) {
        if (at > 0 && !isWordBreak(text.at(at - 1)))
            continue;
        const qsizetype end = at + word.size();
        if (!whole || end == text.size() || isWordBreak(text.at(end)))
            return true;
    }
    return false;
}

} // namespace

const QList<Emoji::Tone> &Emoji::tones() {
    static const QList<Tone> all{
        {"none", QT_TR_NOOP("Default"), QString()},
        {"light", QT_TR_NOOP("Light"), QStringLiteral(u"\U0001F3FB")},
        {"medium-light", QT_TR_NOOP("Medium-Light"), QStringLiteral(u"\U0001F3FC")},
        {"medium", QT_TR_NOOP("Medium"), QStringLiteral(u"\U0001F3FD")},
        {"medium-dark", QT_TR_NOOP("Medium-Dark"), QStringLiteral(u"\U0001F3FE")},
        {"dark", QT_TR_NOOP("Dark"), QStringLiteral(u"\U0001F3FF")},
    };
    return all;
}

bool Emoji::isTone(const QString &id) {
    return std::any_of(tones().cbegin(), tones().cend(), [&](const Tone &tone) { return tone.id == id; });
}

QString Emoji::titleCase(const QString &name) {
    QString out = name;
    for (qsizetype i = 0; i < out.size(); ++i) {
        const bool start = i == 0 || out.at(i - 1).isSpace() || out.at(i - 1) == ':' || out.at(i - 1) == '('
                           || out.at(i - 1) == '-';
        if (start && out.at(i) >= 'a' && out.at(i) <= 'z')
            out[i] = out.at(i).toUpper();
    }
    return out;
}

QStringList Emoji::codePoints(const QString &symbol) {
    QStringList out;
    for (qsizetype i = 0; i < symbol.size(); ++i) {
        const bool pair = symbol.at(i).isHighSurrogate() && i + 1 < symbol.size();
        out << symbol.mid(i, pair ? 2 : 1);
        if (pair)
            ++i;
    }
    return out;
}

QString Emoji::applyTone(const QString &symbol, const QString &tone) {
    const auto found = std::find_if(tones().cbegin(), tones().cend(), [&](const Tone &t) { return t.id == tone; });
    if (found == tones().cend() || found->modifier.isEmpty() || symbol.isEmpty())
        return symbol;
    const QString first = codePoints(symbol).constFirst();
    QString rest = symbol.mid(first.size());
    // The modifier makes the emoji presentation explicit, so a variation
    // selector after the first code point goes.
    if (rest.startsWith(QChar(0xFE0F)))
        rest.remove(0, 1);
    return first + found->modifier + rest;
}

Emoji::Data Emoji::parse(const QByteArray &data, const QByteArray &keywords) {
    Data out;
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    QHash<QString, QString> extra;
    for (const QJsonValue &value : QJsonDocument::fromJson(keywords).array()) {
        const QJsonObject object = value.toObject();
        if (object.value("e").isString() && !object.value("e").toString().isEmpty())
            extra.insert(object.value("e").toString(), object.value("k").toString());
    }
    for (const QJsonValue &group : root.value("groups").toArray())
        out.groups << group.toString();
    const QJsonArray emoji = root.value("emoji").toArray();
    out.list.reserve(emoji.size());
    for (const QJsonValue &value : emoji) {
        const QJsonArray row = value.toArray();
        Item item;
        item.symbol = row.at(0).toString();
        if (item.symbol.isEmpty())
            continue;
        item.name = row.at(1).toString();
        item.title = titleCase(item.name);
        item.group = out.groups.value(row.at(2).toInt());
        item.toneable = row.at(3).toInt() == 1;
        // Omarchy's keywords lack the variation selector on some symbols.
        QString more = extra.value(item.symbol);
        if (more.isEmpty())
            more = extra.value(QString(item.symbol).remove(QChar(0xFE0F)));
        item.words = (item.name + ' ' + more).toLower();
        out.bySymbol.insert(item.symbol, int(out.list.size()));
        out.list << item;
    }
    return out;
}

QStringList Emoji::keywords(const Item &item) {
    return item.words.mid(item.name.size()).split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
}

QString Emoji::groupTitle(const QString &group) {
    return QCoreApplication::translate("Emoji", group.toUtf8().constData());
}

int Emoji::matchScore(const Item &item, const QStringList &words) {
    const QString name = item.name.toLower();
    int score = 0;
    for (const QString &word : words) {
        if (startsWord(name, word, true))
            score += 4;
        else if (startsWord(item.words, word, true))
            score += 3;
        else if (startsWord(name, word, false))
            score += 2;
        else if (startsWord(item.words, word, false))
            score += 1;
        else
            return 0;
    }
    if (name == words.join(' '))
        score += 10;
    return score;
}

QList<Emoji::Section> Emoji::sections(const Data &data, const QString &query, const State &state) {
    const QStringList words = query.toLower().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    const QString filter = state.filter == "all" ? QString() : state.filter;
    QList<Section> out;

    if (!words.isEmpty()) {
        struct Hit {
            const Item *item;
            int score;
            int title;
            int recent;
            int order;
        };
        QHash<QString, int> recentAt;
        for (int i = 0; i < state.recent.size(); ++i)
            recentAt.insert(state.recent[i], i);
        QList<Hit> hits;
        for (int i = 0; i < data.list.size(); ++i) {
            const Item &item = data.list[i];
            if (!filter.isEmpty() && item.group != filter)
                continue;
            const int recent = recentAt.value(item.symbol, std::numeric_limits<int>::max());
            if (state.hits) {
                // Flea's: the best field wins, then the name's match, then
                // recently used, then Unicode's order.
                const auto found = state.hits->constFind(item.symbol);
                if (found == state.hits->constEnd())
                    continue;
                const int title = found->title.value_or(0);
                hits << Hit{&item, std::max(title, found->keyword.value_or(0)), title, recent, i};
            } else if (const int score = matchScore(item, words)) {
                hits << Hit{&item, score, 0, recent, i};
            }
        }
        std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
            if (a.score != b.score)
                return a.score > b.score;
            if (a.title != b.title)
                return a.title > b.title;
            if (a.recent != b.recent)
                return a.recent < b.recent;
            return a.order < b.order;
        });
        if (hits.isEmpty())
            return out;
        Section results{QStringLiteral("results"), QStringLiteral("Results"), {}};
        for (const Hit &hit : hits)
            results.items << hit.item;
        out << results;
        return out;
    }

    auto find = [&](const QString &symbol) -> const Item * {
        const auto at = data.bySymbol.constFind(symbol);
        return at == data.bySymbol.constEnd() ? nullptr : &data.list[*at];
    };
    if (filter.isEmpty()) {
        Section pinned{QStringLiteral("pinned"), QStringLiteral("Pinned"), {}};
        for (const QString &symbol : state.pinned)
            if (const Item *item = find(symbol))
                pinned.items << item;
        Section recent{QStringLiteral("recent"), QStringLiteral("Recently Used"), {}};
        for (const QString &symbol : state.recent) {
            if (recent.items.size() >= RecentLimit)
                break;
            if (state.pinned.contains(symbol))
                continue;
            if (const Item *item = find(symbol))
                recent.items << item;
        }
        if (!pinned.items.isEmpty())
            out << pinned;
        if (!recent.items.isEmpty())
            out << recent;
    }
    QStringList order;
    QHash<QString, Section> byGroup;
    for (const Item &item : data.list) {
        if (!filter.isEmpty() && item.group != filter)
            continue;
        if (!byGroup.contains(item.group)) {
            byGroup.insert(item.group, Section{QStringLiteral("group-%1").arg(order.size()), item.group, {}});
            order << item.group;
        }
        byGroup[item.group].items << &item;
    }
    for (const QString &group : order)
        out << byGroup.value(group);
    return out;
}
