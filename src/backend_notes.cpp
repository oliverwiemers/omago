// The daily note: "note buy milk" in the search, Add to Daily Note, or the
// text view's row add a line to today's Markdown file in the notes folder.
#include "backend.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLocale>

#include "config.h"
#include "dailynote.h"
#include "files.h"
#include "quicklinks.h"

const QString Backend::NoteId = QStringLiteral("note");

namespace {
const QString NoteGlyph = QStringLiteral(u"\uf249");
} // namespace

QString Backend::notePath() const {
    const QDate today = QDateTime::fromMSecsSinceEpoch(m_clock()).date();
    return DailyNote::path(DailyNote::Settings{m_config.notesFolder, m_config.notesFile}, today, fileHome());
}

std::optional<RootSearch::Candidate> Backend::noteCandidate(const QString &query) const {
    if (!m_config.notes)
        return std::nullopt;
    const auto text = DailyNote::parse(query);
    if (!text)
        return std::nullopt;
    RootSearch::Candidate c;
    c.id = NoteId;
    c.kind = QStringLiteral("note");
    c.type = QStringLiteral("command");
    c.glyph = NoteGlyph;
    c.title = *text;
    c.subtitle = tr("Add to %1").arg(Files::shortPath(notePath(), fileHome()));
    return c;
}

Outcome Backend::addToNote(const QString &text) {
    if (!m_config.notes)
        return failure(tr("The daily note is turned off"), tr("[notes] enabled is false in config.toml"));
    if (text.trimmed().isEmpty())
        return failure(tr("There is nothing to add"));
    const QDateTime now = QDateTime::fromMSecsSinceEpoch(m_clock());
    const QString path = notePath();
    QString error;
    if (!DailyNote::add(path, DailyNote::entry(text, now.time(), QLocale()), QLocale().toString(now.date(), QLocale::LongFormat),
                        &error))
        return failure(tr("The daily note could not be written"), error);
    Outcome done;
    done.close = true;
    done.hud = tr("Added to Daily Note");
    return done;
}

Outcome Backend::openNote() {
    if (!m_config.notes)
        return failure(tr("The daily note is turned off"), tr("[notes] enabled is false in config.toml"));
    const QString path = notePath();
    // A day's note is made with its heading, so the editor opens on a file.
    if (!QFileInfo::exists(path)) {
        const QDate today = QDateTime::fromMSecsSinceEpoch(m_clock()).date();
        QString error;
        if (!DailyNote::add(path, QString(), QLocale().toString(today, QLocale::LongFormat), &error))
            return failure(tr("The daily note could not be written"), error);
    }
    if (!start({"omarchy-launch-editor", path}))
        return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
    Outcome done;
    done.close = true;
    return done;
}

QString Backend::configFile() const {
    const QString folder = m_sources.quicklinks ? QFileInfo(m_sources.quicklinks->path()).absolutePath()
                                                : QDir::homePath() + "/.config/omago";
    return folder + "/config.toml";
}

Outcome Backend::openConfig() {
    const QString path = configFile();
    QString error;
    if (!QFileInfo::exists(path) && !Config::writeExample(path, &error))
        return failure(tr("config.toml could not be written"), error);
    if (!start({"omarchy-launch-editor", path}))
        return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
    Outcome done;
    done.close = true;
    return done;
}
