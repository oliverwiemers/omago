#include "launcher.h"

#include <QCoreApplication>
#include <QJsonObject>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <utility>

#include "clipboardhistory.h"
#include "deeplink.h"
#include "emoji.h"
#include "jsonstore.h"
#include "scripts.h"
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
           && a.type == b.type && a.action == b.action && a.glyph == b.glyph && a.glyphFont == b.glyphFont
           && a.accessory == b.accessory && a.checked == b.checked && a.disabled == b.disabled
           && a.calculator == b.calculator && a.questionCaption == b.questionCaption
           && a.answerCaption == b.answerCaption && a.swatch == b.swatch && a.image == b.image && a.cells == b.cells
           && a.cellGlyphs == b.cellGlyphs && a.cellTitles == b.cellTitles;
}

const QString InputRow = QStringLiteral("input:submit");

} // namespace

Row Row::section(const QString &name, const QString &title) {
    Row row;
    row.kind = Section;
    row.id = name;
    row.title = title;
    return row;
}

QVariant RowsModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case KindRole:
        return row.kind == Row::Section ? QStringLiteral("section")
               : row.calculator         ? QStringLiteral("calculator")
               : !row.cells.isEmpty()   ? QStringLiteral("grid")
                                        : QStringLiteral("item");
    case IdRole:
        return row.id;
    case TitleRole:
        return row.kind == Row::Section && row.title.isEmpty() ? sectionTitle(row.id) : row.title;
    case SubtitleRole:
        return row.subtitle;
    case IconRole:
        return row.icon;
    case TypeRole:
        return typeTitle(row.type);
    case GlyphRole:
        return row.glyph;
    case GlyphFontRole:
        return row.glyphFont;
    case AccessoryRole:
        return row.accessory;
    case CheckedRole:
        return row.checked;
    case DisabledRole:
        return row.disabled;
    case QuestionCaptionRole:
        return row.questionCaption;
    case AnswerCaptionRole:
        return row.answerCaption;
    case SwatchRole:
        return row.swatch;
    case CellsRole:
        return row.cellGlyphs;
    default:
        return {};
    }
}

QHash<int, QByteArray> RowsModel::roleNames() const {
    return {{KindRole, "kind"},           {IdRole, "itemId"},       {TitleRole, "title"},
            {SubtitleRole, "subtitle"},   {IconRole, "icon"},       {TypeRole, "typeLabel"},
            {GlyphRole, "glyph"},         {GlyphFontRole, "glyphFont"}, {AccessoryRole, "accessory"},
            {CheckedRole, "checked"},     {DisabledRole, "disabled"}, {QuestionCaptionRole, "questionCaption"},
            {AnswerCaptionRole, "answerCaption"}, {SwatchRole, "swatch"},
            {CellsRole, "cells"}};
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

Launcher::Launcher(QObject *parent) : QObject(parent) {
    m_stack << Frame{};
    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, &Launcher::clearToast);
    connect(this, &Launcher::selectedChanged, this, &Launcher::detailChanged);
    // The ai view asks for a follow-up once it has an answer.
    connect(this, &Launcher::viewChanged, this, &Launcher::placeholderChanged);
    connect(this, &Launcher::aiChanged, this, &Launcher::placeholderChanged);
    connect(this, &Launcher::selectedChanged, this, &Launcher::updateArguments);
}

void Launcher::setSurface(Surface *surface) {
    if (m_surface)
        disconnect(m_surface, nullptr, this, nullptr);
    m_surface = surface;
    if (surface)
        connect(surface, &Surface::clickedElsewhere, this, &Launcher::clickedElsewhere);
}

void Launcher::setBackend(Backend *backend) {
    m_backend = backend;
    if (m_backend) {
        connect(m_backend, &Backend::changed, this, &Launcher::refresh);
        // A picked colour comes back as a search for it.
        connect(m_backend, &Backend::reopen, this, [this](const QString &query) {
            popToRoot();
            show();
            setQuery(query);
            emit querySelected();
        });
        // What went wrong in the background (the exchange rates) is said
        // while the window is there to say it.
        connect(m_backend, &Backend::failed, this, [this](const QString &message) {
            if (!m_shown)
                return;
            Toast toast;
            toast.failure = true;
            toast.title = message;
            toast.actions << Toast::Action{"copy-error", tr("Copy Error Message"), tr("Copied to Clipboard"), {}, message};
            showToast(toast);
        });
        // A script run in the background tells how it went where the user
        // looks: the card while it is up, the OSD once it has gone.
        connect(m_backend, &Backend::notify, this, [this](const Toast &toast) {
            if (m_shown)
                showToast(toast);
            else
                m_backend->hud(toast.title, toast.failure, toast.printed);
        });
        connect(m_backend, &Backend::outputChanged, this, &Launcher::outputChanged);
        connect(m_backend, &Backend::aiChanged, this, &Launcher::aiChanged);
        connect(m_backend, &Backend::picked, this, [this](const QStringList &values) { finishPick(true, values); });
        // A text read in the background (the selection): its view on top
        // of what's open, or on its own.
        connect(m_backend, &Backend::subjectReady, this, [this](const View &view) {
            if (m_shown)
                push(view);
            else
                openSubject(view);
        });
        m_backend->setConfig(m_config);
    }
    refresh();
}

void Launcher::setStateStore(JsonStore *store) {
    m_state = store;
    const QJsonValue zoom = m_state ? m_state->data().value("zoom") : QJsonValue();
    if (zoom.isDouble())
        m_zoom = std::clamp(zoom.toDouble(), 0.8, 1.5);
    else
        m_zoom.reset();
    emit zoomChanged();
}

void Launcher::setQuery(const QString &query) {
    if (query == m_query)
        return;
    // `?` on an empty root shows the shortcuts rather than searching for it.
    if (m_query.isEmpty() && query == "?" && depth() == 0 && !m_settingQuery) {
        toggleHelp();
        emit queryChanged();
        return;
    }
    if (!m_settingQuery) {
        m_historyIndex = -1;
        // Typing picks rows of its own.
        m_stack.last().pendingSelect.clear();
    }
    m_query = query;
    emit queryChanged();
    refresh();
    // A new query starts at the top.
    if (!m_settingQuery || current().view.kind != "input")
        selectFirst();
    updateCompact();
}

void Launcher::setQueryInternally(const QString &query) {
    m_settingQuery = true;
    if (query != m_query) {
        m_query = query;
        emit queryChanged();
    }
    m_settingQuery = false;
}

QString Launcher::selectedId() const {
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return {};
    const Row &row = m_rows.rows().at(m_selected);
    // A grid line stands for its selected cell.
    return row.cells.isEmpty() ? row.id : row.cells.value(selectedColumn());
}

int Launcher::selectedColumn() const {
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return 0;
    const QStringList &cells = m_rows.rows().at(m_selected).cells;
    return cells.isEmpty() ? 0 : std::clamp(m_column, 0, int(cells.size()) - 1);
}

QString Launcher::selectedTitle() const {
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return {};
    const Row &row = m_rows.rows().at(m_selected);
    return row.cells.isEmpty() ? row.title : row.cellTitles.value(selectedColumn());
}

QString Launcher::primaryAction() const {
    if (current().view.kind == "snippet-form")
        return tr("Save Snippet");
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return {};
    const Row &row = m_rows.rows().at(m_selected);
    if (m_backend && row.id != InputRow) {
        const QList<RootSearch::Action> actions = m_backend->actions(selectedId(), m_query);
        return actions.isEmpty() ? QString() : actions.first().title;
    }
    return actionTitle(row.action);
}

double Launcher::zoom() const { return m_zoom.value_or(m_config.zoom); }

QString Launcher::placeholder() const {
    const View &view = current().view;
    if (view.kind == "input")
        return view.placeholder;
    if (view.kind == "snippet-form")
        return tr("Snippet name");
    if (view.kind == "menu")
        return tr("Search %1…").arg(view.title);
    if (view.kind == "script-filter")
        return view.placeholder.isEmpty() ? tr("Search %1…").arg(view.title) : view.placeholder;
    if (view.kind == "pick")
        return tr("Type to filter…");
    if (view.kind == "calculator-history")
        return tr("Search calculations…");
    if (view.kind == "windows")
        return tr("Search windows…");
    if (view.kind == "themes")
        return tr("Search themes…");
    if (view.kind == "clipboard")
        return tr("Type to filter entries…");
    if (view.kind == "emoji" || view.kind == "snippets")
        return tr("Search by name or keyword…");
    if (view.kind == "bookmarks")
        return tr("Search bookmarks…");
    if (view.kind == "files")
        return tr("Search files, or type a path…");
    if (view.kind == "open-with")
        return tr("Search apps…");
    if (view.kind == "text")
        return tr("Search text actions…");
    if (view.kind == "translate")
        return tr("Translate to another language…");
    if (view.kind == "ai") {
        if (m_backend && !m_backend->aiTurns().isEmpty())
            return tr("Ask a follow-up…");
        return m_backend && m_backend->aiHasContext() ? tr("Ask about the text…") : tr("Ask anything…");
    }
    if (view.kind == "audio-outputs" || view.kind == "audio-inputs" || view.kind == "bluetooth")
        return tr("Search devices…");
    if (view.kind == "wifi")
        return tr("Search networks…");
    if (view.kind == "keyboard-layouts")
        return tr("Search layouts…");
    if (view.kind == "reminders")
        return tr("Search reminders…");
    if (view.kind == "processes")
        return tr("Search processes…");
    if (view.kind == "packages")
        return tr("Search packages…");
    if (view.kind == "aur")
        return tr("Search the results…");
    if (view.kind == "ssh-hosts")
        return tr("Search hosts…");
    if (view.kind == "passwords")
        return tr("Search passwords…");
    return tr("Search for apps and commands…");
}

QString Launcher::preview() const {
    if (m_selected < 0 || m_selected >= m_rows.rows().size())
        return QString();
    const QString image = m_rows.rows().at(m_selected).image;
    return image.isEmpty() ? QString() : QUrl::fromLocalFile(image).toString();
}

QString Launcher::previewTitle() const {
    return m_selected >= 0 && m_selected < m_rows.rows().size() ? m_rows.rows().at(m_selected).title : QString();
}

bool Launcher::previewCurrent() const {
    return m_selected >= 0 && m_selected < m_rows.rows().size() && m_rows.rows().at(m_selected).checked;
}

QVariantMap Launcher::detail() const {
    const QString id = selectedId();
    const auto found = m_backend ? m_backend->clipboardDetail(id) : std::nullopt;
    if (!found)
        return {};
    QVariantList info;
    for (const auto &[label, value] : found->info)
        info << QVariantMap{{"label", label}, {"value", value}};
    return {{"category", found->category},
            {"icon", found->icon},
            {"text", found->text},
            {"image", found->image.isEmpty() ? QString() : QUrl::fromLocalFile(found->image).toString()},
            {"color", found->color},
            {"info", info}};
}

QString Launcher::filterTitle() const {
    if (depth() > 0) {
        if (current().view.kind == "clipboard")
            return ClipboardHistory::filterTitle(current().filter);
        if (current().view.kind == "emoji")
            return current().filter == "all" ? tr("All Categories") : Emoji::groupTitle(current().filter);
        if (current().view.kind == "files")
            return Files::filterTitle(current().filter);
        return QString();
    }
    if (m_filter == "applications")
        return tr("Applications");
    if (m_filter == "commands")
        return tr("Commands");
    return tr("All");
}

QString Launcher::panelTitle() const {
    if (m_panel == "toast")
        return m_toast ? m_toast->title : QString();
    if (m_panelFor.isEmpty() || !m_backend)
        return {};
    const auto c = m_backend->candidate(m_panelFor, m_query);
    return c ? c->title : QString();
}

QList<RootSearch::Action> Launcher::panelActions() const {
    QList<RootSearch::Action> out;
    if (m_panel == "toast" && m_toast) {
        for (const Toast::Action &action : m_toast->actions)
            out << RootSearch::Action{action.id, action.title, QString(), "primary", QString()};
        return out;
    }
    if (m_panel != "actions" || !m_backend)
        return out;
    const QString filter = m_panelFilter.trimmed();
    for (const RootSearch::Action &action : m_backend->actions(m_panelFor, m_query))
        if (filter.isEmpty() || action.title.contains(filter, Qt::CaseInsensitive))
            out << action;
    return out;
}

QVariantList Launcher::panelItems() const {
    QVariantList items;
    QString section;
    const QList<RootSearch::Action> actions = panelActions();
    for (int i = 0; i < actions.size(); ++i) {
        const RootSearch::Action &action = actions[i];
        items << QVariantMap{{"id", action.id},
                             {"title", action.title},
                             {"shortcut", action.shortcut},
                             {"icon", action.icon},
                             {"separatorBefore", i > 0 && action.section != section}};
        section = action.section;
    }
    return items;
}

void Launcher::setPanelFilter(const QString &filter) {
    if (filter == m_panelFilter)
        return;
    m_panelFilter = filter;
    m_panelSelected = 0;
    emit panelChanged();
}

void Launcher::setRows(const QList<Row> &rows) {
    m_rows.setRows(rows);
    const int keep = m_selected >= 0 && m_selected < rows.size() && rows[m_selected].kind == Row::Item ? m_selected : -1;
    setSelected(keep >= 0 ? keep : firstSelectable());
    // The action's text may have changed with the row under it.
    emit selectedChanged();
}

void Launcher::setRowsKeepingSelection(const QList<Row> &rows) {
    const QString id = selectedId();
    const int before = m_selected;
    m_rows.setRows(rows);
    int keep = -1;
    int column = 0;
    for (int i = 0; i < rows.size() && !id.isEmpty(); ++i) {
        if (rows[i].kind != Row::Item)
            continue;
        if (rows[i].cells.isEmpty()) {
            if (rows[i].id == id)
                keep = i;
            continue;
        }
        // An emoji can be in Pinned and in its group: it stays on the line
        // it was selected on if it is still there, else the first.
        const int at = int(rows[i].cells.indexOf(id));
        if (at >= 0 && (keep < 0 || i == before)) {
            keep = i;
            column = at;
        }
    }
    m_selected = keep >= 0 ? keep : firstSelectable();
    m_column = column;
    emit selectedChanged();
}

void Launcher::setConfig(const Config &config, const QStringList &problems) {
    m_config = config;
    if (m_backend)
        m_backend->setConfig(m_config);
    emit settingsChanged();
    emit zoomChanged();
    if (!m_config.rootFilter && m_filter != "all") {
        m_filter = "all";
        emit filterChanged();
    }
    if (problems != m_problems) {
        m_problems = problems;
        emit problemChanged();
    }
    updateCompact();
}

Row Launcher::rowFor(const RootSearch::Candidate &c) const {
    Row row;
    row.id = c.id;
    row.title = c.title;
    row.subtitle = c.subtitle.isEmpty() ? c.detail : c.subtitle;
    row.icon = c.icon;
    row.glyph = c.glyph;
    row.glyphFont = c.glyphFont;
    row.type = c.typeLabel;
    row.accessory = c.alias;
    row.checked = c.checked;
    row.disabled = c.disabled;
    // A translation in the root search is shown as the calculator's answer is.
    if (c.kind == "calculator" || c.kind == "translation") {
        row.calculator = true;
        row.subtitle = c.subtitle;
        row.questionCaption = c.questionCaption;
        row.answerCaption = c.answerCaption;
        row.swatch = c.swatch;
    }
    row.image = c.image;
    return row;
}

void Launcher::refresh() {
    if (!m_backend)
        return;
    const View &view = current().view;
    // A script filter is asked again for each query (the backend lets the
    // same one be).
    if (view.kind == "script-filter")
        m_backend->filter(view.commandId, m_query);
    // The files come in the background; the list is made again then.
    m_backend->searchFiles(view, m_query, filter());
    m_backend->setSubject(view);
    m_backend->prepareTranslation(view, m_query);
    QList<Row> rows;
    if (view.kind == "snippet-form") {
        // A form has fields, not rows.
    } else if (view.kind == "input") {
        Row row;
        row.id = InputRow;
        if (view.purpose == "alias") {
            row.title = tr("Save Alias");
            row.subtitle = m_query.trimmed().isEmpty() ? tr("No alias") : m_query.trimmed().toLower();
            row.glyph = QStringLiteral(u"\uf02b");
            row.action = tr("Save Alias");
        } else if (view.purpose == "password") {
            // Never shown, not even here.
            row.title = view.title;
            row.glyph = QStringLiteral(u"\uf023");
            row.action = view.action == "save-key" ? tr("Save Key") : view.action == "unlock" ? tr("Unlock") : tr("Connect");
        } else {
            row.title = view.title;
            row.subtitle = m_query.trimmed();
            row.glyph = QStringLiteral(u"\uf002");
            row.action = view.title;
        }
        rows << row;
    } else {
        for (const RootSearch::Section &section : m_backend->sections(view, m_query, filter())) {
            if (!section.title.isEmpty())
                rows << Row::section(section.id, section.title);
            if (!grid()) {
                for (const RootSearch::Candidate &candidate : section.rows)
                    rows << rowFor(candidate);
                continue;
            }
            // A grid's sections in lines of cells.
            for (int i = 0; i < section.rows.size(); i += Emoji::Columns) {
                Row line;
                line.id = QStringLiteral("line:%1:%2").arg(section.id).arg(i / Emoji::Columns);
                for (int j = i; j < std::min(int(section.rows.size()), i + Emoji::Columns); ++j) {
                    line.cells << section.rows[j].id;
                    line.cellGlyphs << section.rows[j].glyph;
                    line.cellTitles << section.rows[j].title;
                }
                rows << line;
            }
        }
    }
    setRowsKeepingSelection(rows);
    selectPending();
    if (!m_panel.isEmpty())
        emit panelChanged();
    emit detailChanged();
    emit listChanged();
}

QString Launcher::filesStatus() const { return m_backend ? m_backend->filesStatus() : QStringLiteral("off"); }

void Launcher::selectPending() {
    Frame &frame = m_stack.last();
    if (frame.pendingSelect.isEmpty())
        return;
    for (int i = 0; i < m_rows.rows().size(); ++i) {
        if (m_rows.rows()[i].kind == Row::Item && m_rows.rows()[i].id == frame.pendingSelect) {
            frame.pendingSelect.clear();
            setSelected(i);
            return;
        }
    }
}

void Launcher::show(qint64 clientClock) {
    if (m_shown)
        return;
    // Everything a show starts over happens now, before the window takes the
    // keyboard: a key typed right after the hotkey must land in the query,
    // never be wiped by work that comes later. Within the pop-to-root
    // timeout the last query stays, selected, so typing replaces it.
    const bool due = !m_hiddenFor.isValid() || m_config.popToRootTimeout <= 0
                     || m_hiddenFor.elapsed() >= qint64(m_config.popToRootTimeout) * 1000;
    if (due)
        popToRoot();
    else
        setSelected(m_selected >= 0 ? m_selected : firstSelectable());
    if (m_backend) {
        m_backend->refresh();
        m_backend->setShown(true);
    }
    m_shown = true;
    if (m_surface)
        m_surface->show(clientClock);
    emit shownChanged();
    emit querySelected();
}

void Launcher::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_hiddenFor.start();
    if (m_backend)
        m_backend->setShown(false);
    focusArgument(-1);
    m_alert.reset();
    emit alertChanged();
    m_help = false;
    emit helpChanged();
    setPanel(QString());
    clearToast();
    if (m_surface)
        m_surface->hide();
    // A pick is over once the window goes: it isn't there to come back to.
    // Nor is a password, which is kept no longer than it is typed.
    if (pickOpen() || secret())
        popToRoot();
    emit shownChanged();
}

void Launcher::toggle(qint64 clientClock) { m_shown ? hide() : show(clientClock); }

void Launcher::openSubject(const View &view, qint64 clientClock) {
    show(clientClock);
    popToRoot();
    push(view);
}

void Launcher::openSelection(qint64 clientClock, bool copyFallback) {
    if (!m_backend)
        return;
    // The copy shortcut goes to the window in front, which Omago isn't.
    QPointer<Launcher> self(this);
    m_backend->readSelection(copyFallback && !m_shown, [self, clientClock](const Backend::Subject &subject) {
        if (!self)
            return;
        if (subject.text.isEmpty()) {
            self->m_backend->hud(tr("Nothing is selected"), true);
            return;
        }
        self->openSubject(Backend::textView(subject.text, true), clientClock);
    });
}

QString Launcher::run(const QString &id, qint64 clientClock, const QStringList &values) {
    if (!m_backend)
        return tr("Omago isn't ready");
    const auto found = m_backend->candidate(id);
    if (!found) {
        const QString error = tr("There is no command %1").arg(id);
        m_backend->hud(error, true);
        return error;
    }
    if (values.size() > found->arguments.size()) {
        const QString error = tr("%1 takes %n arguments", "", int(found->arguments.size())).arg(found->title);
        m_backend->hud(error, true);
        return error;
    }
    QHash<QString, QString> arguments;
    for (int i = 0; i < values.size(); ++i)
        arguments.insert(found->arguments[i].name, values[i]);
    return runFound(id, clientClock, arguments);
}

QString Launcher::openLink(const QString &url, qint64 clientClock) {
    if (!m_backend)
        return tr("Omago isn't ready");
    QString error;
    const auto link = Deeplink::parse(url, &error);
    if (!link) {
        m_backend->hud(tr("This link can't be opened"), true);
        return error;
    }
    if (link->kind == Deeplink::Link::Kind::Search) {
        show(clientClock);
        popToRoot();
        setQuery(link->query);
        return QString();
    }
    const auto found = m_backend->candidate(link->id);
    if (!found) {
        const QString missing = tr("There is no command %1").arg(link->id);
        m_backend->hud(missing, true);
        return missing;
    }
    for (auto it = link->arguments.constBegin(); it != link->arguments.constEnd(); ++it) {
        const bool known = std::any_of(found->arguments.cbegin(), found->arguments.cend(),
                                       [&](const RootSearch::Argument &argument) { return argument.name == it.key(); });
        if (!known) {
            const QString unknown = tr("%1 has no argument %2").arg(found->title, it.key());
            m_backend->hud(unknown, true);
            return unknown;
        }
    }
    if (Backend::onlyOpens(*found))
        return runFound(link->id, clientClock, link->arguments);
    // Anything else could do what the page that opened the link wants.
    show(clientClock);
    popToRoot();
    RootSearch::Confirmation question{tr("Run %1?").arg(found->title),
                                      tr("A link asks Omago to run it. Run it only if you opened the link yourself."), tr("Run"),
                                      false};
    m_alert = Alert{question, link->id, QStringLiteral("open"), QString(), link->arguments};
    m_alert->fromLink = true;
    emit alertChanged();
    updateCompact();
    return QString();
}

QString Launcher::runFound(const QString &id, qint64 clientClock, const QHash<QString, QString> &arguments) {
    const Outcome outcome = m_backend->perform(id, "open", QString(), arguments);
    if (outcome.toast && outcome.toast->failure) {
        const QString message = outcome.toast->message.isEmpty() ? outcome.toast->title
                                                                 : outcome.toast->title + ": " + outcome.toast->message;
        if (m_shown)
            apply(outcome);
        else
            m_backend->hud(message, true);
        return message;
    }
    if (outcome.close && !outcome.push) {
        apply(outcome);
        return QString();
    }
    // A script running in the background says so in the OSD, and so does
    // its result; the window stays where it is.
    if (outcome.toast && !outcome.push && !outcome.confirm && !m_shown) {
        m_backend->hud(outcome.toast->title);
        return QString();
    }
    // A view, a question or a message needs the window.
    show(clientClock);
    popToRoot();
    if (outcome.confirm) {
        m_alert = Alert{*outcome.confirm, id, "open", QString(), arguments};
        emit alertChanged();
        updateCompact();
        return QString();
    }
    apply(outcome);
    return QString();
}

int Launcher::pick(const Pick::Request &request, qint64 clientClock, Picked done) {
    // Whatever was open goes, a pick still waiting included.
    popToRoot();
    if (!m_backend) {
        done(false, {});
        return 0;
    }
    m_picked = std::move(done);
    m_backend->setPick(request);
    show(clientClock);
    View view;
    view.kind = QStringLiteral("pick");
    view.title = request.prompt.isEmpty() ? tr("Pick") : request.prompt;
    push(view);
    return ++m_pickNumber;
}

void Launcher::cancelPick(int number) {
    if (number != m_pickNumber || !m_picked)
        return;
    m_picked = nullptr;
    m_shown ? hide() : popToRoot();
}

bool Launcher::pickOpen() const {
    return std::any_of(m_stack.cbegin(), m_stack.cend(), [](const Frame &frame) { return frame.view.kind == "pick"; });
}

void Launcher::finishPick(bool picked, const QStringList &values) {
    const Picked done = std::exchange(m_picked, nullptr);
    if (done)
        done(picked, values);
}

void Launcher::move(int delta) {
    if (m_alert || delta == 0)
        return;
    if (m_panel == "actions" || m_panel == "toast") {
        const int count = int(panelActions().size());
        if (count == 0)
            return;
        m_panelSelected = std::clamp(m_panelSelected + delta, 0, count - 1);
        emit panelChanged();
        return;
    }
    const QList<Row> &rows = m_rows.rows();
    if (rows.isEmpty())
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
    m_stack.last().pendingSelect.clear();
    setSelected(target);
}

void Launcher::up() {
    // A dropdown pill steps through its options.
    if (m_argumentFocus >= 0 && m_argumentList.value(m_argumentFocus).type == "dropdown") {
        cycleArgument(-1);
        return;
    }
    // On the first row of an empty root, ↑ walks back through what was searched.
    const bool walking = m_historyIndex >= 0;
    if (m_backend && m_panel.isEmpty() && !m_alert && depth() == 0
        && (walking || (m_query.isEmpty() && (m_selected <= firstSelectable())))) {
        const QStringList history = m_backend->searchHistory();
        if (m_historyIndex + 1 < history.size()) {
            ++m_historyIndex;
            m_settingQuery = true;
            setQuery(history.at(m_historyIndex));
            m_settingQuery = false;
            emit querySelected();
        }
        return;
    }
    move(-1);
}

void Launcher::down() {
    if (m_argumentFocus >= 0 && m_argumentList.value(m_argumentFocus).type == "dropdown") {
        cycleArgument(1);
        return;
    }
    if (m_historyIndex >= 0 && m_panel.isEmpty() && !m_alert) {
        --m_historyIndex;
        const QStringList history = m_backend ? m_backend->searchHistory() : QStringList();
        m_settingQuery = true;
        setQuery(m_historyIndex >= 0 ? history.value(m_historyIndex) : QString());
        m_settingQuery = false;
        return;
    }
    move(1);
}

void Launcher::jumpSection(int direction) {
    if (!m_panel.isEmpty() || m_alert)
        return;
    const QList<Row> &rows = m_rows.rows();
    QList<int> starts; // the first item of each section
    for (int i = 0; i < rows.size(); ++i)
        if (rows[i].kind == Row::Item && (i == 0 || rows[i - 1].kind == Row::Section))
            starts << i;
    if (starts.isEmpty())
        return;
    int currentSection = 0;
    for (int i = 0; i < starts.size(); ++i)
        if (starts[i] <= m_selected)
            currentSection = i;
    const int target = std::clamp(currentSection + (direction > 0 ? 1 : -1), 0, int(starts.size()) - 1);
    // Up from inside a section goes to its start first.
    if (direction < 0 && m_selected > starts[currentSection])
        setSelected(starts[currentSection]);
    else
        setSelected(starts[target]);
}

void Launcher::select(int row) {
    if (row >= 0 && row < m_rows.rows().size() && m_rows.rows().at(row).kind == Row::Item) {
        m_stack.last().pendingSelect.clear();
        setSelected(row);
    }
}

void Launcher::moveColumn(int delta) {
    if (!grid() || !m_panel.isEmpty() || m_alert || delta == 0 || m_selected < 0 || m_selected >= m_rows.rows().size())
        return;
    const QList<Row> &rows = m_rows.rows();
    const int column = selectedColumn() + delta;
    if (column >= 0 && column < rows[m_selected].cells.size()) {
        selectCell(m_selected, column);
        return;
    }
    // Past either end, onto the neighbouring line.
    for (int row = m_selected + (delta > 0 ? 1 : -1); row >= 0 && row < rows.size(); row += delta > 0 ? 1 : -1) {
        if (rows[row].kind == Row::Item && !rows[row].cells.isEmpty()) {
            selectCell(row, delta > 0 ? 0 : int(rows[row].cells.size()) - 1);
            return;
        }
    }
}

void Launcher::selectCell(int row, int column) {
    if (row < 0 || row >= m_rows.rows().size() || m_rows.rows().at(row).cells.isEmpty())
        return;
    m_stack.last().pendingSelect.clear();
    m_column = std::clamp(column, 0, int(m_rows.rows().at(row).cells.size()) - 1);
    m_selected = row;
    emit selectedChanged();
}

void Launcher::activate() {
    if (m_alert) {
        confirmAlert();
        return;
    }
    if (m_help) {
        toggleHelp();
        return;
    }
    if (m_panel == "actions" || m_panel == "toast") {
        runPanelItem();
        return;
    }
    if (m_panel == "about") {
        closePanel();
        return;
    }
    if (!m_backend) {
        if (m_selected < 0 || m_selected >= m_rows.rows().size())
            return;
        const Row row = m_rows.rows().at(m_selected);
        hide();
        emit activated(row.id, row.action);
        return;
    }
    // A command with an empty required argument asks for it in its pill.
    if (!m_argumentsFor.isEmpty() && selectedId() == m_argumentsFor) {
        const int missing = RootSearch::missingArgument(m_argumentList, m_argumentValues);
        if (missing >= 0) {
            focusArgument(missing);
            return;
        }
    }
    runAction(0);
}

void Launcher::runAction(int index) {
    if (!m_backend || m_alert || !m_panel.isEmpty())
        return;
    const QString id = selectedId();
    if (id.isEmpty())
        return;
    if (id == InputRow) {
        if (index == 0)
            submitInput();
        return;
    }
    const QList<RootSearch::Action> actions = m_backend->actions(id, m_query);
    if (index >= 0 && index < actions.size())
        perform(id, actions[index].id);
}

bool Launcher::runShortcut(const QString &action) {
    if (!m_backend || m_alert || !m_panel.isEmpty())
        return false;
    const QString id = selectedId();
    if (id.isEmpty() || id == InputRow)
        return false;
    const QList<RootSearch::Action> actions = m_backend->actions(id, m_query);
    // Ctrl+Shift+C is the copy that says so, else the row's first copy;
    // a deeplink is copied only when asked for.
    if (action == "copy") {
        for (const RootSearch::Action &candidate : actions)
            if (candidate.shortcut == "Ctrl Shift C") {
                perform(id, candidate.id);
                return true;
            }
    }
    for (const RootSearch::Action &candidate : actions) {
        const bool matches = action == "copy" ? candidate.id.startsWith("copy-") && candidate.id != "copy-deeplink"
                             : action == "favorite-toggle" ? candidate.id == "favorite-add" || candidate.id == "favorite-remove"
                                                           : candidate.id == action;
        if (matches) {
            perform(id, candidate.id);
            return true;
        }
    }
    return false;
}

void Launcher::runKeys(const QString &keys) {
    if (!m_backend || m_alert || !m_panel.isEmpty())
        return;
    const QString id = selectedId();
    if (id.isEmpty() || id == InputRow)
        return;
    for (const RootSearch::Action &candidate : m_backend->actions(id, m_query)) {
        if (candidate.shortcut == keys) {
            perform(id, candidate.id);
            return;
        }
    }
}

void Launcher::openNth(int n) {
    if (!m_panel.isEmpty() || m_alert)
        return;
    int seen = 0;
    const QList<Row> &rows = m_rows.rows();
    for (int i = 0; i < rows.size(); ++i) {
        if (rows[i].kind != Row::Item)
            continue;
        if (++seen == n) {
            setSelected(i);
            activate();
            return;
        }
    }
}

void Launcher::toggleActions() {
    if (m_panel == "actions") {
        closePanel();
        return;
    }
    const QString id = selectedId();
    if (!m_backend || m_alert || id.isEmpty() || id == InputRow)
        return;
    m_panelFor = id;
    m_panelFilter.clear();
    m_panelSelected = 0;
    setPanel("actions");
}

void Launcher::toggleAbout() {
    if (m_panel == "about") {
        closePanel();
        return;
    }
    const QString id = selectedId();
    if (!m_backend || m_alert || id.isEmpty() || id == InputRow)
        return;
    m_panelFor = id;
    m_about.clear();
    for (const auto &line : m_backend->about(id, m_query))
        m_about << QVariantMap{{"label", line.first}, {"value", line.second}};
    setPanel("about");
}

void Launcher::openToastActions() {
    if (!toastHasActions() || m_alert)
        return;
    m_toastTimer.stop();
    m_panelSelected = 0;
    m_panelFilter.clear();
    setPanel("toast");
}

void Launcher::selectPanelItem(int index) {
    if (index < 0 || index >= panelActions().size() || index == m_panelSelected)
        return;
    m_panelSelected = index;
    emit panelChanged();
}

void Launcher::closePanel() {
    const bool wasToast = m_panel == "toast";
    setPanel(QString());
    // The toast whose actions were open goes the usual way.
    if (wasToast && m_toast)
        m_toastTimer.start(toastMs);
}

void Launcher::setPanel(const QString &panel) {
    if (panel == m_panel)
        return;
    m_panel = panel;
    if (panel.isEmpty()) {
        m_panelFor.clear();
        m_panelFilter.clear();
        m_about.clear();
    }
    emit panelChanged();
    updateCompact();
}

void Launcher::runPanelItem() {
    const QList<RootSearch::Action> actions = panelActions();
    if (m_panelSelected < 0 || m_panelSelected >= actions.size())
        return;
    const RootSearch::Action chosen = actions[m_panelSelected];
    if (m_panel == "toast") {
        if (!m_toast)
            return;
        Toast::Action action;
        for (const Toast::Action &candidate : m_toast->actions)
            if (candidate.id == chosen.id)
                action = candidate;
        setPanel(QString());
        if (action.run)
            action.run();
        if (!action.copy.isEmpty() && m_backend)
            m_backend->copy(action.copy);
        Toast done;
        done.title = action.done.isEmpty() ? action.title : action.done;
        showToast(done);
        return;
    }
    const QString id = m_panelFor;
    setPanel(QString());
    perform(id, chosen.id);
}

void Launcher::perform(const QString &id, const QString &action) {
    const QHash<QString, QString> arguments = argumentsFor(id);
    const Outcome outcome = m_backend->perform(id, action, m_query, arguments);
    if (outcome.confirm) {
        m_alert = Alert{*outcome.confirm, id, action, m_query, arguments};
        emit alertChanged();
        updateCompact();
        return;
    }
    apply(outcome);
}

void Launcher::apply(const Outcome &outcome) {
    // What was typed into the pills was for this run.
    if ((outcome.close || outcome.push) && !m_argumentValues.isEmpty()) {
        m_argumentValues.clear();
        emit argumentValuesChanged();
    }
    if (outcome.close || outcome.push)
        focusArgument(-1);
    if (outcome.query) {
        // The root search again, with the new text to go on from.
        popToRoot();
        setQuery(*outcome.query);
    }
    if (outcome.clear)
        setQuery(QString());
    if (outcome.back && depth() > 0) {
        // Done with: what it held is saved, so no draft stays.
        m_drafts.remove(current().view.commandId);
        dropView(false);
        if (!outcome.select.isEmpty()) {
            // Listed once the folder has been read again, if not yet.
            m_stack.last().pendingSelect = outcome.select;
            selectPending();
        }
    }
    if (outcome.push)
        push(*outcome.push);
    if (outcome.toast)
        showToast(*outcome.toast);
    if (outcome.close) {
        hide();
        // What ran is done with: the next show starts at the root.
        popToRoot();
        if (!outcome.hud.isEmpty() && m_backend)
            m_backend->hud(outcome.hud);
    }
}

void Launcher::confirmAlert() {
    if (!m_alert || !m_backend)
        return;
    const Alert alert = *m_alert;
    m_alert.reset();
    emit alertChanged();
    updateCompact();
    if (alert.discard) {
        if (current().view.kind == "snippet-form")
            dropView(false);
        return;
    }
    if (alert.fromLink) {
        const Outcome outcome = m_backend->perform(alert.id, alert.action, alert.query, alert.arguments);
        if (outcome.confirm) {
            m_alert = Alert{*outcome.confirm, alert.id, alert.action, alert.query, alert.arguments};
            emit alertChanged();
            updateCompact();
            return;
        }
        apply(outcome);
        return;
    }
    apply(m_backend->perform(alert.id, alert.action, alert.query, alert.arguments, true));
}

void Launcher::cancelAlert() {
    if (!m_alert)
        return;
    m_alert.reset();
    emit alertChanged();
    updateCompact();
}

void Launcher::push(const View &view) {
    m_stack.last().query = m_query;
    m_stack.last().selectedId = selectedId();
    Frame frame{view, view.value, {}, view.select};
    frame.form = view.fields;
    // A form left unfinished comes back as it was left.
    if (view.kind == "snippet-form" && m_drafts.contains(view.commandId)) {
        const Draft draft = m_drafts.take(view.commandId);
        frame.query = draft.name;
        frame.form = draft.fields;
    }
    m_stack << frame;
    setQueryInternally(frame.query);
    emit viewChanged();
    emit filterChanged();
    // Opens on the row asked for when it is listed already; later otherwise.
    refresh();
    if (view.select.isEmpty() || selectedId() != view.select)
        selectFirst();
    updateCompact();
    emit querySelected();
}

void Launcher::popView() {
    if (depth() == 0 || !m_panel.isEmpty() || m_alert)
        return;
    // A pick has nothing behind it to go back to: the window closes.
    if (current().view.kind == "pick") {
        hide();
        return;
    }
    if (current().view.kind == "snippet-form") {
        closeForm();
        return;
    }
    dropView();
}

void Launcher::closeForm() {
    if (!formEdited()) {
        dropView();
        return;
    }
    RootSearch::Confirmation question;
    question.title = tr("Discard Changes?");
    question.message = tr("What you wrote here isn't saved yet.");
    question.primary = tr("Discard");
    question.destructive = true;
    Alert alert{question, current().view.commandId, QString(), QString()};
    alert.discard = true;
    m_alert = alert;
    emit alertChanged();
    updateCompact();
}

void Launcher::keepDraft(const Frame &frame, const QString &name) {
    if (frame.view.kind != "snippet-form")
        return;
    const bool edited = name != frame.view.value || frame.form != frame.view.fields;
    if (edited)
        m_drafts.insert(frame.view.commandId, Draft{name, frame.form});
}

QVariantMap Launcher::form() const {
    const Frame &frame = current();
    if (frame.view.kind != "snippet-form")
        return {};
    QVariantMap out;
    for (auto it = frame.form.constBegin(); it != frame.form.constEnd(); ++it)
        out.insert(it.key(), it.value());
    out.insert(QStringLiteral("focus"), frame.view.focus);
    return out;
}

bool Launcher::formEdited() const {
    const Frame &frame = current();
    return frame.view.kind == "snippet-form" && (m_query != frame.view.value || frame.form != frame.view.fields);
}

void Launcher::setFormField(const QString &field, const QString &value) {
    if (current().view.kind == "snippet-form")
        m_stack.last().form.insert(field, value);
}

void Launcher::saveForm() {
    const Frame &frame = current();
    if (!m_backend || frame.view.kind != "snippet-form" || m_alert || !m_panel.isEmpty())
        return;
    apply(m_backend->saveSnippet(frame.view.commandId, m_query, frame.form.value(QStringLiteral("keyword")),
                                 frame.form.value(QStringLiteral("text"))));
}

void Launcher::dropView(bool keep) {
    if (depth() == 0)
        return;
    if (keep)
        keepDraft(current(), m_query);
    leave(current().view);
    m_stack.removeLast();
    const Frame frame = current();
    setQueryInternally(frame.query);
    emit viewChanged();
    emit filterChanged();
    refresh();
    for (int i = 0; i < m_rows.rows().size(); ++i)
        if (m_rows.rows()[i].kind == Row::Item && m_rows.rows()[i].id == frame.selectedId)
            setSelected(i);
    updateCompact();
}

void Launcher::leave(const View &view) {
    // A script's output, or a filter's asking, goes with its view.
    if (!m_backend)
        return;
    if (view.kind == "script-output")
        m_backend->stopOutput();
    if (view.kind == "script-filter")
        m_backend->stopFilter();
    // An answer still being written stops with its view.
    if (view.kind == "ai")
        m_backend->stopAi();
    if (view.kind == "pick") {
        m_backend->clearPick();
        finishPick(false, {});
    }
}

void Launcher::popToRoot() {
    const bool changedView = depth() > 0;
    for (int i = 0; i < m_stack.size(); ++i) {
        keepDraft(m_stack[i], i == m_stack.size() - 1 ? m_query : m_stack[i].query);
        leave(m_stack[i].view);
    }
    m_stack = {Frame{}};
    m_historyIndex = -1;
    setQueryInternally(QString());
    if (m_filter != "all" || changedView) {
        m_filter = "all";
        emit filterChanged();
    }
    setPanel(QString());
    if (changedView)
        emit viewChanged();
    refresh();
    selectFirst();
    updateCompact();
}

void Launcher::submitInput() {
    const View view = current().view;
    if (view.purpose == "alias") {
        const Outcome outcome = m_backend->saveAlias(view.commandId, m_query);
        popView();
        apply(outcome);
        return;
    }
    const QString text = m_query.trimmed();
    if (text.isEmpty()) {
        Toast toast;
        toast.failure = true;
        toast.title = tr("Type something first");
        showToast(toast);
        return;
    }
    const QString rootQuery = m_stack.value(m_stack.size() - 2).query;
    apply(m_backend->perform(view.commandId, view.action.isEmpty() ? QStringLiteral("open") : view.action, rootQuery,
                             {{view.argument, text}}));
}

void Launcher::showToast(const Toast &toast) {
    m_toast = toast;
    m_toastTimer.start(toast.actions.isEmpty() ? toastMs : toastWithActionsMs);
    emit toastChanged();
    updateCompact();
}

void Launcher::clearToast() {
    if (!m_toast)
        return;
    // A toast whose actions are open stays until they close.
    if (m_panel == "toast" && m_shown)
        return;
    m_toastTimer.stop();
    m_toast.reset();
    emit toastChanged();
    updateCompact();
}

void Launcher::cycleFilter() {
    if (!m_panel.isEmpty() || m_alert)
        return;
    if (current().view.kind == "clipboard" || current().view.kind == "files" || grid()) {
        const QStringList filters = grid() && m_backend               ? QStringList{"all"} + m_backend->emojiGroups()
                                    : current().view.kind == "files" ? Files::filters()
                                                                     : ClipboardHistory::filters();
        Frame &frame = m_stack.last();
        frame.filter = filters.value((filters.indexOf(frame.filter) + 1) % filters.size());
        emit filterChanged();
        refresh();
        selectFirst();
        return;
    }
    if (!m_config.rootFilter || depth() > 0)
        return;
    m_filter = m_filter == "all" ? QStringLiteral("applications")
               : m_filter == "applications" ? QStringLiteral("commands")
                                            : QStringLiteral("all");
    emit filterChanged();
    refresh();
    selectFirst();
}

void Launcher::toggleHelp() {
    m_help = !m_help;
    emit helpChanged();
    updateCompact();
}

void Launcher::escape() {
    if (m_alert) {
        cancelAlert();
        return;
    }
    if (m_help) {
        toggleHelp();
        return;
    }
    if (!m_panel.isEmpty()) {
        closePanel();
        return;
    }
    if (m_argumentFocus >= 0) {
        focusArgument(-1);
        return;
    }
    if (m_config.escape == "close-and-pop-to-root") {
        hide();
        popToRoot();
        return;
    }
    // A form's name isn't a search to clear.
    if (current().view.kind == "snippet-form") {
        closeForm();
        return;
    }
    // A view that opened on its text (a folder listed with Tab) goes back
    // at once while that text is as it was.
    const bool opening = depth() > 0 && !current().view.value.isEmpty() && m_query == current().view.value;
    if (!m_query.isEmpty() && current().view.kind != "input" && !opening) {
        setQuery(QString());
        return;
    }
    if (depth() > 0) {
        popView();
        return;
    }
    hide();
}

void Launcher::clickedOutside() {
    if (!m_config.keepVisibleOnFocusLoss)
        hide();
}

void Launcher::clickedElsewhere() {
    if (m_config.keepVisibleOnFocusLoss || !m_shown)
        return;
    const QString monitor = m_surface ? m_surface->monitor() : QString();
    hide();
    // Hyprland gives the keyboard back to the window last focused on the
    // launcher's monitor, not to the one clicked on the other.
    if (m_backend)
        m_backend->focusUnderCursor(monitor);
}

void Launcher::zoomBy(int steps) {
    const double next = std::clamp(std::round((zoom() + 0.1 * steps) * 10) / 10, 0.8, 1.5);
    if (m_zoom && qFuzzyCompare(*m_zoom, next))
        return;
    m_zoom = next;
    if (m_state) {
        QJsonObject data = m_state->data();
        data.insert("zoom", next);
        m_state->setData(data);
    }
    emit zoomChanged();
}

void Launcher::zoomReset() {
    m_zoom.reset();
    if (m_state) {
        QJsonObject data = m_state->data();
        data.remove("zoom");
        m_state->setData(data);
    }
    emit zoomChanged();
}

void Launcher::retranslate() {
    m_rows.retranslate();
    emit selectedChanged();
    emit filterChanged();
    emit viewChanged();
    if (!m_panel.isEmpty())
        emit panelChanged();
}

int Launcher::firstSelectable() const {
    const QList<Row> &rows = m_rows.rows();
    for (int i = 0; i < rows.size(); ++i)
        if (rows[i].kind == Row::Item)
            return i;
    return -1;
}

void Launcher::setSelected(int row) {
    // A grid keeps the column, as far as the new line reaches.
    const int column = row >= 0 && row < m_rows.rows().size() && !m_rows.rows().at(row).cells.isEmpty()
                           ? std::clamp(m_column, 0, int(m_rows.rows().at(row).cells.size()) - 1)
                           : m_column;
    if (row == m_selected && column == m_column)
        return;
    m_selected = row;
    m_column = column;
    emit selectedChanged();
}

void Launcher::selectFirst() {
    m_column = 0;
    m_selected = -1;
    setSelected(firstSelectable());
    if (m_selected < 0)
        emit selectedChanged();
}

void Launcher::updateCompact() {
    const bool compact = m_config.mode == "compact" && m_query.isEmpty() && depth() == 0 && m_panel.isEmpty()
                         && !m_alert && !m_help && !m_toast;
    if (compact == m_compact)
        return;
    m_compact = compact;
    emit compactChanged();
}

QVariantList Launcher::arguments() const {
    QVariantList list;
    for (const RootSearch::Argument &argument : m_argumentList) {
        QVariantList options;
        for (const RootSearch::Argument::Option &option : argument.options)
            options << QVariantMap{{"title", option.title}, {"value", option.value}};
        list << QVariantMap{{"name", argument.name},         {"type", argument.type}, {"placeholder", argument.placeholder},
                            {"required", argument.required}, {"options", options}};
    }
    return list;
}

QVariantMap Launcher::argumentValues() const {
    QVariantMap values;
    for (auto it = m_argumentValues.constBegin(); it != m_argumentValues.constEnd(); ++it)
        values.insert(it.key(), it.value());
    return values;
}

QHash<QString, QString> Launcher::argumentsFor(const QString &id) const {
    return id == m_argumentsFor ? m_argumentValues : QHash<QString, QString>();
}

void Launcher::updateArguments() {
    const QString id = selectedId();
    QList<RootSearch::Argument> list;
    if (m_backend && !id.isEmpty() && id != InputRow)
        if (const auto c = m_backend->candidate(id, m_query))
            list = c->arguments;
    const bool another = id != m_argumentsFor;
    m_argumentsFor = list.isEmpty() ? QString() : id;
    bool same = list.size() == m_argumentList.size();
    for (int i = 0; same && i < list.size(); ++i)
        same = list[i].name == m_argumentList[i].name && list[i].type == m_argumentList[i].type
               && list[i].placeholder == m_argumentList[i].placeholder && list[i].required == m_argumentList[i].required
               && list[i].options.size() == m_argumentList[i].options.size();
    if (!same) {
        m_argumentList = list;
        emit argumentsChanged();
    }
    if (another) {
        // Another command starts empty, but for a dropdown with a default
        // (a snippet's first option), which shows it chosen.
        QHash<QString, QString> fresh;
        for (const RootSearch::Argument &argument : std::as_const(m_argumentList))
            if (argument.type == "dropdown" && !argument.defaultValue.isEmpty())
                fresh.insert(argument.name, argument.defaultValue);
        if (fresh != m_argumentValues) {
            m_argumentValues = fresh;
            emit argumentValuesChanged();
        }
    }
    if (another || m_argumentFocus >= m_argumentList.size())
        focusArgument(-1);
}

void Launcher::setArgument(const QString &name, const QString &value) {
    if (m_argumentValues.value(name) == value)
        return;
    if (value.isEmpty())
        m_argumentValues.remove(name);
    else
        m_argumentValues.insert(name, value);
    emit argumentValuesChanged();
}

void Launcher::focusArgument(int index) {
    const int next = index >= 0 && index < m_argumentList.size() ? index : -1;
    if (next == m_argumentFocus)
        return;
    m_argumentFocus = next;
    emit argumentFocusChanged();
}

void Launcher::cycleArgument(int step) {
    if (m_argumentFocus < 0)
        return;
    const RootSearch::Argument &argument = m_argumentList.at(m_argumentFocus);
    if (argument.type != "dropdown")
        return;
    setArgument(argument.name, Scripts::cycleOption(argument, m_argumentValues.value(argument.name), step));
}

void Launcher::tab(bool back) {
    if (!m_panel.isEmpty() || m_alert || m_help)
        return;
    // A pick of several marks the line and goes on to the next.
    if (current().view.kind == "pick") {
        if (runShortcut("pick-mark"))
            move(back ? -1 : 1);
        return;
    }
    if (m_argumentList.isEmpty() || selectedId() != m_argumentsFor) {
        // Keep calculating with an answer, list a folder, or complete a
        // program's name.
        if (!back && !runShortcut("keep-calculating") && !runShortcut("browse") && !runShortcut("text-actions"))
            runShortcut("complete");
        return;
    }
    // From the field into the first pill, then round the pills; back out
    // of the first into the field.
    const int count = int(m_argumentList.size());
    if (back)
        focusArgument(m_argumentFocus <= 0 ? -1 : m_argumentFocus - 1);
    else
        focusArgument(m_argumentFocus + 1 >= count ? 0 : m_argumentFocus + 1);
}

void Launcher::argumentBack() {
    if (m_argumentFocus < 0)
        return;
    const RootSearch::Argument &argument = m_argumentList.at(m_argumentFocus);
    // A dropdown with a choice lets it go first.
    if (argument.type == "dropdown" && m_argumentValues.contains(argument.name)) {
        setArgument(argument.name, QString());
        return;
    }
    focusArgument(m_argumentFocus - 1);
}

QObject *Launcher::output() const { return m_backend ? m_backend->output() : nullptr; }

QString Launcher::outputStatus() const { return m_backend ? m_backend->outputStatus() : QString(); }

QVariantList Launcher::aiTurns() const {
    QVariantList turns;
    if (!m_backend)
        return turns;
    for (const Backend::AiTurn &turn : m_backend->aiTurns())
        // A text meant to replace the selection is shown as it will be
        // pasted; an answer as Markdown, made safe.
        turns << QVariantMap{{"question", turn.shown},
                             {"answer", m_backend->aiReplaces() ? turn.answer.trimmed() : Ai::safeMarkdown(turn.answer)},
                             {"plain", m_backend->aiReplaces()},
                             {"error", turn.failed ? turn.error : QString()},
                             {"note", turn.note},
                             {"done", turn.done}};
    return turns;
}

bool Launcher::aiRunning() const { return m_backend && m_backend->aiRunning(); }

bool Launcher::aiSetup() const { return m_backend && m_backend->aiSetup(); }

QString Launcher::aiStatus() const {
    if (!m_backend)
        return QString();
    const QString who = m_backend->aiProviderName();
    const QString model = m_backend->aiModel();
    if (m_backend->aiRunning())
        return who.isEmpty() ? tr("Asking…") : tr("%1 is writing…").arg(who);
    if (who.isEmpty())
        return QString();
    return model.isEmpty() || model == who ? who : tr("%1 · %2").arg(who, model);
}

bool Launcher::outputRunning() const {
    if (!m_backend)
        return false;
    return current().view.kind == "script-filter" ? m_backend->filterRunning() : m_backend->outputRunning();
}
