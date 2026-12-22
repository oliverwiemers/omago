#pragma once

#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <optional>

#include "config.h"
#include "jsonstore.h"
#include "rootsearch.h"

// Quicklinks: a name for a link to open, with the placeholders in
// placeholders.h where arguments go, in ~/.config/omago/quicklinks.json:
//
//   {"quicklinks": [
//     {"name": "Google", "link": "https://www.google.com/search?q={query}", "fallback": true},
//     {"name": "Notes", "link": "obsidian://open?vault=notes&file={argument name=\"Note\"}"},
//     {"name": "HEY", "link": "https://app.hey.com", "openWith": "webapp"}
//   ]}
//
// `openWith` is "browser" (the default), "private" for a private window,
// "webapp" for an Omarchy web app, or an app's desktop id. `fallback` offers
// the link with whatever was typed, below the results. Until the file is
// written, the links the Tuna-style Omago had are there.
namespace Quicklinks {

struct Link {
    QString id;   // a slug of its name: google, google-2
    QString name;
    QString link;
    QString openWith = {};
    QString icon = {};
    bool fallback = false;
    bool fromConfig = false; // a [[links]] table in config.toml: edited there
    QJsonObject raw = {};    // as written, so keys Omago doesn't know survive
};

extern const QString Prefix;         // quicklink:<id>
extern const QString FallbackPrefix; // fallback:<id>
extern const QString UrlId;          // the row for a URL typed into the search

QList<Link> defaults();
QList<Link> fromJson(const QJsonArray &array);
QJsonObject toJson(const Link &link);
// Ids for links in order, unique: the second "Google" is google-2.
void assignIds(QList<Link> *links);
QString slug(const QString &name);

RootSearch::Candidate candidate(const Link &link);
// The link as a fallback for `query`: its first argument is the query.
RootSearch::Candidate fallbackCandidate(const Link &link, const QString &query);
// The open actions for how a link opens, its own way first.
QList<RootSearch::Action> openActions(const QString &openWith);

// What was typed, when it is a URL to open as it is: with a scheme
// (https://…, obsidian://…), or a host such as omarchy.org/manual or
// localhost:8080, made https:// (http:// for localhost and addresses).
std::optional<QString> typedUrl(const QString &query);
RootSearch::Candidate urlCandidate(const QString &url, const QString &query);

} // namespace Quicklinks

// The quicklinks file, read again when it changes on disk.
class QuicklinkStore : public QObject {
    Q_OBJECT

public:
    // `root` is ~/.config/omago.
    explicit QuicklinkStore(const QString &root, QObject *parent = nullptr);

    // The links in the file (or the defaults until there is one), then those
    // in config.toml whose names the file doesn't have.
    QList<Quicklinks::Link> links() const;
    std::optional<Quicklinks::Link> link(const QString &id) const;
    void setConfigLinks(const QList<Config::Link> &links);

    // Each writes the whole list, the defaults included the first time.
    // False when the file can't be written (`problem` says why).
    bool add(const Quicklinks::Link &link);
    bool remove(const QString &id);
    bool setFallback(const QString &id, bool fallback);
    // Writes the file as it is now, so it can be opened in an editor.
    bool materialize();
    // Adds links from elsewhere (an import) whose names aren't here yet;
    // how many were added.
    int merge(const QList<Quicklinks::Link> &links);

    QString path() const { return m_store.path(); }
    QString problem() const { return m_store.problem(); }
    bool readOnly() const { return m_store.readOnly(); }
    bool flush() { return m_store.flush(); }

signals:
    void changed();

private:
    void read();
    bool write(const QList<Quicklinks::Link> &links);
    void watch();

    JsonStore m_store;
    QFileSystemWatcher m_watcher;
    QList<Quicklinks::Link> m_links;
    QList<Quicklinks::Link> m_config;
};
