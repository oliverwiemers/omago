#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

#include "rootsearch.h"

// `omago pick`: Omago as a chooser for scripts, as dmenu is. The lines come
// on the asker's standard input and over Omago's socket, never in another
// process's arguments, and what is picked goes back the same way, exactly as
// it was given.
namespace Pick {

extern const QString Prefix; // "pick:" and the line's index
// The rows listed at once; more are found by typing.
constexpr int MaxRows = 1000;

struct Request {
    QString prompt;
    bool files = false; // the lines are paths, shown as files
    bool multi = false; // Tab marks several
    QString folder;     // where relative paths are from: the asker's
    QStringList lines;
};

// The request from the words `omago pick` sent (Client::pickWords), or
// nothing when they aren't one.
std::optional<Request> fromWords(const QStringList &words);

// A file line's path: as given when absolute, from the home folder for ~,
// from `folder` otherwise.
QString path(const QString &line, const QString &folder, const QString &home);

// The lines of one pick as rows: ranked for a query, marked with Tab, and
// what ↵ picks.
class List {
public:
    explicit List(Request request, const QString &home);

    const Request &request() const { return m_request; }
    // Every line in its order for no query; the best matches otherwise.
    QList<RootSearch::Section> sections(const QString &query) const;
    std::optional<RootSearch::Candidate> candidate(const QString &id) const;
    QList<RootSearch::Action> actions(const QString &id) const;
    // Marks the line, or unmarks it. False when it isn't one, or the pick
    // takes one line.
    bool toggle(const QString &id);
    int marked() const { return int(m_marked.size()); }
    // What ↵ on `id` picks: the marked lines in their order, or that one.
    QStringList picked(const QString &id) const;

private:
    int index(const QString &id) const;

    Request m_request;
    QList<RootSearch::Candidate> m_rows;
    QList<Ranker::Candidate> m_ranked;
    QSet<int> m_marked;
};

} // namespace Pick
