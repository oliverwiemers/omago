#pragma once

#include <QList>
#include <QString>

#include "item.h"

// How well a query fits a name. The letters of the query have to appear in the
// name in order ("sfi" fits Safari, "fcp" fits Final Cut Pro), and a fit scores
// higher the more its letters start words, follow one another, and cover the
// name. The weights are Bonito's own.
struct Match {
    int score = 0;
    // Where in the name the query's letters landed, for highlighting.
    QList<int> positions;
    // Which of an item's hidden keys won, or -1 when it was the title.
    int key = -1;

    bool matched() const { return score > 0; }
};

namespace Matcher {

// One name against one query. A query of several words fits when each word
// does, in any order.
Match match(const QString &query, const QString &name);

// An item's best fit over its title and its hidden keys. Each is scored on its
// own, so a query can't fit by spreading its letters across them, and a key
// counts a little less than the title it hides behind.
Match match(const QString &query, const Item &item);

} // namespace Matcher
