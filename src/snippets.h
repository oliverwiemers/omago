#pragma once

#include <QFileSystemWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <optional>

#include "clipboardhistory.h"
#include "placeholders.h"
#include "rootsearch.h"

// Snippets: text to paste, one Markdown file each in ~/.config/omago/snippets,
// with a small header for its name and keyword:
//
//   ---
//   name: Home address
//   keyword: ;addr
//   ---
//   Ada Lovelace
//   12 St James's Square
//
// A file without the header is a snippet named after the file. The text may
// hold the placeholders in placeholders.h.
namespace Snippets {

struct Snippet {
    QString file; // its name in the folder: home-address.md
    QString path;
    QString name;
    QString keyword;
    QString text;
};

extern const QString Prefix; // snippet:<file>
extern const QString Extension;

Snippet parse(const QString &content, const QString &path);
QString serialize(const Snippet &snippet);
// A file name for a new snippet called `name` that no file in `directory`
// has yet: home-address.md, home-address-2.md…
QString fileNameFor(const QString &name, const QString &directory);

RootSearch::Candidate candidate(const Snippet &snippet, const Placeholders::SnippetLookup &lookup = {});
// What the detail pane shows: the text as written, and where it lives.
ClipboardHistory::Detail detail(const Snippet &snippet);

} // namespace Snippets

// The snippets folder, followed live.
class SnippetSource : public QObject {
    Q_OBJECT

public:
    explicit SnippetSource(const QString &directory, QObject *parent = nullptr);

    QString directory() const { return m_directory; }
    const QList<Snippets::Snippet> &snippets() const { return m_snippets; }
    const Snippets::Snippet *snippet(const QString &file) const;
    // The first snippet called `name`, for {snippet name=…}.
    std::optional<QString> textOf(const QString &name) const;
    Placeholders::SnippetLookup lookup() const;

    // Writes a new snippet, private to the user, and gives its file name;
    // empty, with the reason, when it can't.
    QString create(const QString &name, const QString &text, QString *error, const QString &keyword = QString());
    // Writes an existing snippet's file again, in place; false, with the
    // reason, when it can't.
    bool update(const QString &file, const QString &name, const QString &keyword, const QString &text, QString *error);
    bool remove(const QString &file, QString *error);
    // Another snippet with this keyword, if any: a keyword finds one snippet.
    const Snippets::Snippet *withKeyword(const QString &keyword, const QString &except = QString()) const;
    void rescan();

    static constexpr int settleMs = 100;

signals:
    void changed();

private:
    void watch();

    QString m_directory;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
    QList<Snippets::Snippet> m_snippets;
};
