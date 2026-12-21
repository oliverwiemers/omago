#include "launcher.h"

#include <QCoreApplication>

#include "surface.h"

namespace {

// Texts the rows carry as ids and show translated, read each time they are
// shown so a language switch reaches them.
QString sectionTitle(const QString &name) {
    if (name == "applications")
        return Launcher::tr("Applications");
    return name;
}

QString typeTitle(const QString &type) {
    if (type == "application")
        return Launcher::tr("Application");
    return type;
}

QString actionTitle(const QString &action) {
    if (action == "open-application")
        return Launcher::tr("Open Application");
    return action;
}

bool same(const Row &a, const Row &b) {
    return a.kind == b.kind && a.id == b.id && a.title == b.title && a.subtitle == b.subtitle && a.icon == b.icon
           && a.type == b.type && a.action == b.action;
}

} // namespace

Row Row::section(const QString &name) {
    Row row;
    row.kind = Section;
    row.id = name;
    return row;
}

QVariant RowsModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case KindRole:
        return row.kind == Row::Section ? QStringLiteral("section") : QStringLiteral("item");
    case IdRole:
        return row.id;
    case TitleRole:
        return row.kind == Row::Section ? sectionTitle(row.id) : row.title;
    case SubtitleRole:
        return row.subtitle;
    case IconRole:
        return row.icon;
    case TypeRole:
        return typeTitle(row.type);
    default:
        return {};
    }
}

QHash<int, QByteArray> RowsModel::roleNames() const {
    return {{KindRole, "kind"}, {IdRole, "itemId"},   {TitleRole, "title"},
            {SubtitleRole, "subtitle"}, {IconRole, "icon"}, {TypeRole, "typeLabel"}};
}

void RowsModel::setRows(const QList<Row> &rows) {
    // Rows that stay where they are keep their delegates; only what changed
    // is told, then the tail grows or shrinks.
    const int common = int(std::min(m_rows.size(), rows.size()));
    for (int i = 0; i < common; ++i) {
        if (!same(m_rows[i], rows[i])) {
            m_rows[i] = rows[i];
            emit dataChanged(index(i), index(i));
        }
    }
    if (rows.size() > m_rows.size()) {
        beginInsertRows({}, int(m_rows.size()), int(rows.size()) - 1);
        m_rows = rows;
        endInsertRows();
    } else if (rows.size() < m_rows.size()) {
        beginRemoveRows({}, int(rows.size()), int(m_rows.size()) - 1);
        m_rows = rows;
        endRemoveRows();
    }
}

void RowsModel::retranslate() {
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(int(m_rows.size()) - 1), {TitleRole, TypeRole});
}

Launcher::Launcher(QObject *parent) : QObject(parent) {}

void Launcher::setQuery(const QString &query) {
    if (query == m_query)
        return;
    const bool wasCompact = compact();
    m_query = query;
    emit queryChanged();
    if (compact() != wasCompact)
        emit compactChanged();
}

QString Launcher::primaryAction() const {
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return {};
    return actionTitle(m_rows.rows().at(m_selected).action);
}

void Launcher::setRows(const QList<Row> &rows) {
    m_rows.setRows(rows);
    const int keep = m_selected >= 0 && m_selected < rows.size() && rows[m_selected].kind == Row::Item ? m_selected : -1;
    setSelected(keep >= 0 ? keep : firstSelectable());
    // The action's text may have changed with the row under it.
    emit selectedChanged();
}

void Launcher::setConfig(const Config &config, const QStringList &problems) {
    const bool wasCompact = compact();
    m_config = config;
    emit settingsChanged();
    if (compact() != wasCompact)
        emit compactChanged();
    if (problems != m_problems) {
        m_problems = problems;
        emit problemChanged();
    }
}

void Launcher::show(qint64 clientClock) {
    if (m_shown)
        return;
    // Everything a show starts over happens now, before the window takes the
    // keyboard: a key typed right after the hotkey must find the query empty
    // and stay in it, never be wiped by work that comes later.
    setQuery(QString());
    setSelected(firstSelectable());
    m_shown = true;
    if (m_surface)
        m_surface->show(clientClock);
    emit shownChanged();
}

void Launcher::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    if (m_surface)
        m_surface->hide();
    emit shownChanged();
}

void Launcher::toggle(qint64 clientClock) { m_shown ? hide() : show(clientClock); }

void Launcher::move(int delta) {
    const QList<Row> &rows = m_rows.rows();
    if (rows.isEmpty() || delta == 0)
        return;
    const int step = delta > 0 ? 1 : -1;
    int row = m_selected;
    int remaining = std::abs(delta);
    int target = m_selected;
    while (remaining > 0) {
        row += step;
        if (row < 0 || row >= rows.size())
            break;
        if (rows[row].kind == Row::Item) {
            target = row;
            --remaining;
        }
    }
    setSelected(target);
}

void Launcher::select(int row) {
    if (row >= 0 && row < m_rows.rows().size() && m_rows.rows().at(row).kind == Row::Item)
        setSelected(row);
}

void Launcher::activate() {
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return;
    const Row row = m_rows.rows().at(m_selected);
    hide();
    emit activated(row.id, row.action);
}

void Launcher::escape() {
    if (!m_query.isEmpty())
        setQuery(QString());
    else
        hide();
}

void Launcher::clickedOutside() {
    if (!m_config.keepVisibleOnFocusLoss)
        hide();
}

void Launcher::retranslate() {
    m_rows.retranslate();
    emit selectedChanged();
}

int Launcher::firstSelectable() const {
    const QList<Row> &rows = m_rows.rows();
    for (int i = 0; i < rows.size(); ++i)
        if (rows[i].kind == Row::Item)
            return i;
    return -1;
}

void Launcher::setSelected(int row) {
    if (row == m_selected)
        return;
    m_selected = row;
    emit selectedChanged();
}
