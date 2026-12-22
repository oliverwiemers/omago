#include "pick.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <algorithm>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Pick)
};

// The folder with the home folder as ~, as a terminal shows it.
QString shown(const QString &folder, const QString &home) {
    if (!home.isEmpty() && (folder == home || folder.startsWith(home + "/")))
        return "~" + folder.mid(home.size());
    return folder;
}

} // namespace

const QString Pick::Prefix = QStringLiteral("pick:");

std::optional<Pick::Request> Pick::fromWords(const QStringList &words) {
    if (words.value(0) != "pick" || words.size() < 6)
        return std::nullopt;
    Request request;
    request.prompt = words[1];
    request.files = words[2] == "files";
    request.multi = words[3] == "multi";
    request.folder = words[4];
    request.lines = words.mid(5);
    return request;
}

QString Pick::path(const QString &line, const QString &folder, const QString &home) {
    if (line == "~" || line.startsWith("~/"))
        return QDir::cleanPath(home + line.mid(1));
    if (QDir::isAbsolutePath(line))
        return QDir::cleanPath(line);
    return QDir::cleanPath(QDir(folder.isEmpty() ? home : folder).absoluteFilePath(line));
}

Pick::List::List(Request request, const QString &home) : m_request(std::move(request)) {
    QMimeDatabase mimes;
    m_rows.reserve(m_request.lines.size());
    m_ranked.reserve(m_request.lines.size());
    for (int i = 0; i < m_request.lines.size(); ++i) {
        const QString &line = m_request.lines[i];
        RootSearch::Candidate c;
        c.id = Prefix + QString::number(i);
        c.kind = QStringLiteral("pick");
        c.type = QStringLiteral("command");
        c.title = line;
        if (m_request.files) {
            const QString file = path(line, m_request.folder, home);
            const QFileInfo info(file);
            const bool folder = line.endsWith('/') || info.isDir();
            c.title = info.fileName().isEmpty() ? file : info.fileName();
            c.subtitle = file == "/" ? QString() : shown(info.absolutePath(), home);
            c.keywords << line;
            c.target = file;
            c.icon = folder ? QStringLiteral("folder") : mimes.mimeTypeForFile(file, QMimeDatabase::MatchExtension).iconName();
            c.glyph = folder ? QStringLiteral(u"\uf07b") : QStringLiteral(u"\uf15b");
            c.typeLabel = folder ? Text::tr("Folder") : Text::tr("File");
        } else {
            c.glyph = QStringLiteral(u"\uf105");
        }
        m_rows << c;
        m_ranked << static_cast<const Ranker::Candidate &>(c);
    }
}

int Pick::List::index(const QString &id) const {
    if (!id.startsWith(Prefix))
        return -1;
    bool number = false;
    const int i = id.mid(Prefix.size()).toInt(&number);
    return number && i >= 0 && i < m_rows.size() ? i : -1;
}

QList<RootSearch::Section> Pick::List::sections(const QString &query) const {
    RootSearch::Section section;
    section.id = QStringLiteral("pick");
    auto add = [&](int i) {
        RootSearch::Candidate row = m_rows[i];
        row.checked = m_marked.contains(i);
        section.rows << row;
    };
    if (query.trimmed().isEmpty()) {
        for (int i = 0; i < std::min(int(m_rows.size()), MaxRows); ++i)
            add(i);
    } else {
        for (const Ranker::Record &record : Ranker::rank(m_ranked, query)) {
            if (section.rows.size() >= MaxRows)
                break;
            add(index(record.candidate->id));
        }
    }
    return {section};
}

std::optional<RootSearch::Candidate> Pick::List::candidate(const QString &id) const {
    const int i = index(id);
    if (i < 0)
        return std::nullopt;
    RootSearch::Candidate row = m_rows[i];
    row.checked = m_marked.contains(i);
    return row;
}

QList<RootSearch::Action> Pick::List::actions(const QString &id) const {
    const int i = index(id);
    if (i < 0)
        return {};
    const int count = marked();
    QList<RootSearch::Action> list{
        {"pick", m_request.multi && count > 0 ? Text::tr("Pick %n Marked", "", count) : Text::tr("Pick"), "↵", "primary",
         QStringLiteral(u"\uf00c")},
    };
    if (m_request.multi) {
        const bool on = m_marked.contains(i);
        list << RootSearch::Action{"pick-mark", on ? Text::tr("Unmark") : Text::tr("Mark"), "Tab", "primary",
                                   on ? QStringLiteral(u"\uf096") : QStringLiteral(u"\uf14a")};
    }
    return list;
}

bool Pick::List::toggle(const QString &id) {
    const int i = index(id);
    if (i < 0 || !m_request.multi)
        return false;
    if (!m_marked.remove(i))
        m_marked.insert(i);
    return true;
}

QStringList Pick::List::picked(const QString &id) const {
    if (!m_marked.isEmpty()) {
        QList<int> marked(m_marked.cbegin(), m_marked.cend());
        std::sort(marked.begin(), marked.end());
        QStringList lines;
        for (int i : marked)
            lines << m_request.lines[i];
        return lines;
    }
    const int i = index(id);
    return i < 0 ? QStringList() : QStringList{m_request.lines[i]};
}
