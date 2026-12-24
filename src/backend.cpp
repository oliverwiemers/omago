#include "backend.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeDatabase>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTextBoundaryFinder>
#include <QUrl>
#include <QUuid>

#include "apps.h"
#include "clipboardstore.h"
#include "deeplink.h"
#include "emojistore.h"
#include "exchangerates.h"
#include "files.h"
#include "hyprland.h"
#include "omarchymenu.h"
#include "paths.h"
#include "media.h"
#include "platform.h"
#include "quicklinks.h"
#include "scriptsource.h"
#include "snippets.h"
#include "bookmarks.h"
#include "stores.h"
#include "themes.h"
#include "windowmanager.h"

namespace {

// A value inside a Lua string literal.
QString luaString(const QString &value) {
    return "\"" + QString(value).replace("\\", "\\\\").replace("\"", "\\\"") + "\"";
}

QString htmlEscaped(const QString &text) { return text.toHtmlEscaped(); }

// Terminals take Ctrl+Shift+V: most of them map Shift+Insert to the primary
// selection, and Herdr hands it to the pane's program (omacast's list).
bool isTerminal(const QString &windowClass) {
    const QString c = windowClass.toLower();
    for (const char *name : {"alacritty", "kitty", "wezterm", "ghostty", "konsole", "gnome-terminal", "gnome.terminal",
                             "ptyxis", "herdr"})
        if (c.contains(QLatin1String(name)))
            return true;
    return c == "foot" || c == "footclient";
}

// A calculation is asked for again within this long with the same query
// and the same rates, it is the same.
constexpr qint64 CalculationReuseMs = 1000;

} // namespace

const QString Backend::OutputPrefix = QStringLiteral("script-output:");

Backend::Backend(const Sources &sources, Platform *platform, Hyprland *hyprland, const QString &runtimeDirectory,
                 QObject *parent)
    : QObject(parent), m_sources(sources), m_platform(platform), m_hyprland(hyprland), m_runtime(runtimeDirectory),
      m_clock([] { return QDateTime::currentMSecsSinceEpoch(); }),
      m_release([](std::function<void()> then) { then(); }) {
    // Sources change in bursts (a package install, the menu's guards and
    // providers answering one after another); the list is rebuilt once.
    m_rebuild.setSingleShot(true);
    m_rebuild.setInterval(30);
    connect(&m_rebuild, &QTimer::timeout, this, &Backend::rebuild);
    if (m_sources.apps)
        connect(m_sources.apps, &AppSource::changed, &m_rebuild, qOverload<>(&QTimer::start));
    if (m_sources.menu)
        connect(m_sources.menu, &MenuSource::changed, &m_rebuild, qOverload<>(&QTimer::start));
    if (m_sources.commands) {
        connect(m_sources.commands, &CommandStore::changed, this, [this] {
            // A file given an alias or a favourite place joins the commands.
            if (keptFiles() != m_keptFiles)
                m_rebuild.start();
            emit changed();
        });
    }
    if (m_sources.frecency)
        connect(m_sources.frecency, &FrecencyStore::changed, this, &Backend::changed);
    if (m_sources.calculator)
        connect(m_sources.calculator, &CalculatorStore::changed, this, &Backend::changed);
    if (m_sources.rates) {
        connect(m_sources.rates, &ExchangeRates::changed, this, [this] {
            ++m_calculatorRevision;
            emit changed();
        });
        connect(m_sources.rates, &ExchangeRates::failed, this, &Backend::failed);
    }
    if (m_sources.windows) {
        connect(m_sources.windows, &WindowManager::clientsChanged, this, &Backend::changed);
        // A command runs with the launcher gone, so what went wrong is said
        // in the OSD, as omacast does.
        connect(m_sources.windows, &WindowManager::failed, this, [this](const QString &message) { hud(message, true); });
    }
    if (m_sources.themes) {
        connect(m_sources.themes, &ThemeSource::changed, this, &Backend::changed);
        connect(m_sources.themes, &ThemeSource::failed, this, &Backend::failed);
    }
    if (m_sources.clipboard)
        connect(m_sources.clipboard, &ClipboardStore::changed, this, &Backend::changed);
    if (m_sources.emoji)
        connect(m_sources.emoji, &EmojiStore::changed, this, &Backend::changed);
    if (m_sources.scripts)
        connect(m_sources.scripts, &ScriptSource::changed, &m_rebuild, qOverload<>(&QTimer::start));
    if (m_sources.snippets)
        connect(m_sources.snippets, &SnippetSource::changed, &m_rebuild, qOverload<>(&QTimer::start));
    if (m_sources.quicklinks)
        connect(m_sources.quicklinks, &QuicklinkStore::changed, &m_rebuild, qOverload<>(&QTimer::start));
    if (m_sources.bookmarks)
        connect(m_sources.bookmarks, &BookmarkSource::changed, &m_rebuild, qOverload<>(&QTimer::start));
    if (m_sources.files) {
        // A new index brings its projects; recent files are read as asked.
        connect(m_sources.files, &FileIndex::changed, &m_rebuild, qOverload<>(&QTimer::start));
        connect(m_sources.files, &FileIndex::found, this,
                [this](const QString &query, const QString &filter, const QList<Files::Hit> &hits) {
                    if (!m_fileAsk || m_fileAsk->query != query || m_fileAsk->filter != filter)
                        return;
                    m_fileHits = hits;
                    emit changed();
                });
    }
    if (m_sources.thumbnails)
        connect(m_sources.thumbnails, &Thumbnailer::ready, this, &Backend::changed);
    m_programPath = qEnvironmentVariable("PATH");
    // Inline scripts are asked again while the window is up, never behind it.
    m_inlineTimer.setInterval(inlineCheckMs);
    connect(&m_inlineTimer, &QTimer::timeout, this, &Backend::refreshInline);
    // What is playing shows in the media commands' rows.
    if (m_sources.media)
        connect(m_sources.media, &MediaPlayers::changed, this, &Backend::changed);
    m_translationTimer.setSingleShot(true);
    connect(&m_translationTimer, &QTimer::timeout, this, [this] {
        if (const auto ask = m_translationAsk) {
            m_translationAsk.reset();
            fetchTranslation(*ask);
        }
    });
    m_sequenceTimer.setSingleShot(true);
    m_sequenceTimer.setInterval(PasteSequenceMs);
    connect(&m_sequenceTimer, &QTimer::timeout, this, [this] {
        m_sequence.clear();
        m_sequenceNext = 0;
    });
    rebuild();
}

void Backend::setConfig(const Config &config) {
    m_config = config;
    if (m_sources.rates)
        m_sources.rates->setEnabled(m_config.exchangeRates);
    if (m_sources.windows)
        m_sources.windows->setGaps(m_config.screenGap, m_config.windowGap);
    if (m_sources.clipboard)
        m_sources.clipboard->setRetention(m_config.clipboardKeep);
    if (m_sources.quicklinks)
        m_sources.quicklinks->setConfigLinks(m_config.links);
    if (m_sources.bookmarks)
        m_sources.bookmarks->setEnabled(m_config.bookmarks);
    if (m_sources.files) {
        Files::Settings files;
        files.enabled = m_config.filesIndex;
        files.hidden = m_config.filesHidden;
        files.ignore = m_config.filesIgnore;
        m_sources.files->setSettings(files);
    }
    // Projects come and go with root_search, AI commands with [ai].
    m_rebuild.start();
    ++m_calculatorRevision;
    emit changed();
}

void Backend::rebuild() {
    m_rebuild.stop();
    QList<RootSearch::Candidate> next;
    if (m_sources.apps) {
        for (const Apps::Entry &entry : m_sources.apps->entries()) {
            next << RootSearch::appCandidate(entry);
            next += RootSearch::appActionCandidates(entry);
        }
    }
    if (m_sources.menu)
        next += RootSearch::menuCandidates(m_sources.menu->tree(), m_sources.menu->guards(), m_sources.menu->providerRows());
    const QList<RootSearch::Candidate> builtins = RootSearch::builtins();
    next += builtins;
    next += RootSearch::windowCommandCandidates();
    // AI commands work on the selection from the search, too.
    if (m_config.ai)
        for (const Ai::Command &command : aiCommands())
            next << aiCommandCandidate(command);
    if (m_sources.scripts)
        for (const Scripts::Command &command : m_sources.scripts->commands())
            next << scriptCandidate(command);
    if (m_sources.snippets) {
        const Placeholders::SnippetLookup lookup = m_sources.snippets->lookup();
        for (const Snippets::Snippet &snippet : m_sources.snippets->snippets())
            next << Snippets::candidate(snippet, lookup);
    }
    if (m_sources.quicklinks) {
        QSet<QString> hosts;
        for (const Quicklinks::Link &link : m_sources.quicklinks->links()) {
            next << withIcon(Quicklinks::candidate(link));
            hosts << Bookmarks::hostOf(link.link);
        }
        hosts.remove(QString());
        // Their sites' icons come from the browsers' caches.
        if (m_sources.bookmarks)
            m_sources.bookmarks->setExtraHosts(hosts);
    }
    if (m_sources.bookmarks && m_sources.bookmarks->enabled())
        for (const Bookmarks::Bookmark &bookmark : m_sources.bookmarks->bookmarks())
            next << Bookmarks::candidate(bookmark, m_sources.bookmarks->icon(bookmark.url));
    if (m_sources.files) {
        const QString home = fileHome();
        if (m_config.filesIndex && m_config.filesInRoot)
            for (const QString &path : m_sources.files->projects())
                next << Files::projectCandidate(path, home);
        // Files with an alias or a favourite place, as long as they are there.
        m_keptFiles = keptFiles();
        for (const QString &id : std::as_const(m_keptFiles)) {
            const QString path = id.mid(Files::Prefix.size());
            const QFileInfo info(path);
            if (info.isAbsolute() && info.exists())
                next << Files::candidate(path, info.isDir(), home);
        }
    }
    // Omago's own picker stands in for the menu row it replaces.
    QSet<QString> superseded;
    for (const RootSearch::Candidate &builtin : builtins)
        for (const QString &id : builtin.supersedes)
            superseded << id;
    next.removeIf([&superseded](const RootSearch::Candidate &c) { return superseded.contains(c.id); });
    m_candidates = next;
    m_byId.clear();
    for (int i = 0; i < m_candidates.size(); ++i)
        m_byId.insert(m_candidates[i].id, i);
    m_index.load(m_candidates);
    emit changed();
}

void Backend::refresh() {
    if (m_sources.menu)
        m_sources.menu->refresh();
    // Read again in the background if a browser changed its bookmarks.
    if (m_sources.bookmarks)
        m_sources.bookmarks->refresh();
    // Cheap, and Switch Windows then opens on the windows as they are.
    if (m_sources.windows)
        m_sources.windows->refreshClients();
    // Programs installed since are found by the next `>`.
    m_executables.reset();
    if (m_sources.clipboard)
        m_sources.clipboard->prune(m_clock());
    // The window behind Omago, which a paste goes to.
    if (m_hyprland && m_hyprland->available()) {
        QPointer<Backend> self(this);
        m_hyprland->request("j/activewindow", [self](bool ok, const QByteArray &reply) {
            if (!self)
                return;
            const QString active = ok ? QJsonDocument::fromJson(reply).object().value("class").toString() : QString();
            // The answer comes after the window has shown; "Paste to …" names the app once it is known.
            if (active != self->m_activeClass) {
                self->m_activeClass = active;
                emit self->changed();
            }
        });
    }
}

const QList<Apps::Entry> &Backend::appEntries() const {
    static const QList<Apps::Entry> none;
    return m_sources.apps ? m_sources.apps->entries() : none;
}

RootSearch::Context Backend::context() const {
    RootSearch::Context context;
    if (m_sources.commands)
        context.commands = m_sources.commands->commands();
    // config.toml's [aliases] count where commands.json sets none.
    for (auto it = m_config.aliases.constBegin(); it != m_config.aliases.constEnd(); ++it) {
        RootSearch::Settings &settings = context.commands[it.value()];
        if (settings.alias.isEmpty())
            settings.alias = it.key().toLower();
    }
    if (m_sources.frecency)
        context.frecency = m_sources.frecency->items();
    context.nowMs = m_clock();
    context.sensitivity = m_config.sensitivity;
    return context;
}

Calculator::Env Backend::calculatorEnv() const {
    Calculator::Env env;
    env.nowMs = m_clock();
    const QString &clock = m_config.clock;
    env.hour12 = clock == "auto" ? QLocale().timeFormat(QLocale::ShortFormat).contains("ap", Qt::CaseInsensitive)
                                 : clock == "12h";
    if (m_sources.rates)
        env.rates = m_sources.rates->rates();
    env.remToPx = m_config.remToPx;
    env.workHoursPerDay = m_config.workHoursPerDay;
    return env;
}

std::optional<Calculator::Result> Backend::calculate(const QString &query) const {
    const QString q = query.trimmed();
    if (q.isEmpty())
        return std::nullopt;
    const qint64 now = m_clock();
    if (m_calculation.query == q && m_calculation.revision == m_calculatorRevision
        && std::abs(now - m_calculation.at) < CalculationReuseMs)
        return m_calculation.result;
    bool wantsRates = false;
    m_calculation = {q, now, m_calculatorRevision, Calculator::evaluate(q, calculatorEnv(), &wantsRates)};
    // Fetched in the background; the row appears once the rates are in.
    if (wantsRates && m_sources.rates)
        m_sources.rates->want(now);
    return m_calculation.result;
}

QList<RootSearch::Section> Backend::sections(const View &view, const QString &query, const QString &filter) const {
    RootSearch::Context ctx = context();
    ctx.filter = m_config.rootFilter ? filter : QStringLiteral("all");
    if (view.kind == "menu")
        return RootSearch::submenuSections(m_candidates, view.menuId, query, ctx);
    if (view.kind == "calculator-history")
        return RootSearch::historySections(m_sources.calculator ? m_sources.calculator->history()
                                                                : QList<Calculator::HistoryEntry>(),
                                           query, ctx.nowMs);
    if (view.kind == "windows")
        return m_sources.windows ? RootSearch::windowSections(m_sources.windows->clients(), appEntries(), query,
                                                              m_sources.windows->blocks())
                                 : QList<RootSearch::Section>();
    if (view.kind == "themes")
        return m_sources.themes ? RootSearch::themeSections(m_sources.themes->themes(), m_sources.themes->current(), query)
                                : QList<RootSearch::Section>();
    if (view.kind == "clipboard")
        return m_sources.clipboard ? RootSearch::clipboardSections(m_sources.clipboard->entries(), query, filter, ctx.nowMs)
                                   : QList<RootSearch::Section>();
    if (view.kind == "emoji") {
        if (!m_sources.emoji)
            return {};
        Emoji::State state = m_sources.emoji->state(ctx.nowMs, filter);
        QHash<QString, Flea::Hit> found;
        if (RootSearch::Index::usable(query)) {
            found = m_sources.emoji->hits(query);
            state.hits = &found;
        }
        return RootSearch::emojiSections(m_sources.emoji->data(), query, state);
    }
    if (view.kind == "pick")
        return m_pick ? m_pick->sections(query) : QList<RootSearch::Section>();
    if (view.kind == "snippets")
        return RootSearch::kindSections(m_candidates, QStringLiteral("snippet"), QStringLiteral("snippets"), query, ctx);
    if (view.kind == "bookmarks")
        return RootSearch::kindSections(m_candidates, QStringLiteral("bookmark"), QStringLiteral("bookmarks"), query, ctx);
    if (view.kind == "files")
        return fileSections(query, filter, ctx);
    if (view.kind == "open-with")
        return view.commandId == m_openWith ? openWithSections(query) : QList<RootSearch::Section>();
    if (view.kind == "text")
        return textSections(query, ctx);
    if (view.kind == "translate")
        return translateSections(query);
    if (view.kind == "ai")
        return aiSections(query);
    if (view.kind == "audio-outputs" || view.kind == "audio-inputs")
        return audioSections(view.kind == "audio-inputs", query, ctx);
    if (view.kind == "bluetooth" || view.kind == "wifi" || view.kind == "keyboard-layouts")
        return deviceSections(view.kind, query, ctx);
    if (view.kind == "reminders")
        return reminderSections(query, ctx);
    if (view.kind == "processes")
        return processSections(query, ctx);
    if (view.kind == "packages")
        return packageSections(query, ctx);
    if (view.kind == "aur")
        return aurSections(view, query, ctx);
    if (view.kind == "ssh-hosts")
        return sshSections(query, ctx);
    if (view.kind == "passwords")
        return passwordSections(query, ctx);
    if (view.kind == "script-filter") {
        const Scripts::Command *command = m_sources.scripts ? m_sources.scripts->command(m_filter.path) : nullptr;
        if (!command || view.commandId != m_filter.path)
            return {};
        RootSearch::Section section;
        section.id = QStringLiteral("items");
        if (const auto error = itemCandidate(Scripts::ItemPrefix + "error")) {
            section.rows << *error;
        } else if (m_filter.items.lines && !query.trimmed().isEmpty()) {
            // Plain lines are ranked here, as any list is.
            QList<Ranker::Candidate> lines;
            for (int i = 0; i < m_filter.items.items.size(); ++i) {
                Ranker::Candidate line;
                line.id = QString::number(i);
                line.type = QStringLiteral("command");
                line.title = m_filter.items.items[i].title;
                lines << line;
            }
            for (const Ranker::Record &record : Ranker::rank(lines, query))
                section.rows << Scripts::itemCandidate(m_filter.items.items[record.candidate->id.toInt()],
                                                       record.candidate->id.toInt(), *command);
        } else {
            for (int i = 0; i < m_filter.items.items.size(); ++i)
                section.rows << Scripts::itemCandidate(m_filter.items.items[i], i, *command);
        }
        return {section};
    }
    if (view.kind == "script-output") {
        // One row, for the output's actions; the view shows the output.
        QList<RootSearch::Section> sections;
        if (const auto row = outputCandidate()) {
            RootSearch::Section section;
            section.id = QStringLiteral("output");
            section.rows << *row;
            sections << section;
        }
        return sections;
    }
    if (view.kind != "root")
        return {};
    if (const auto shell = Shell::command(query)) {
        if (!m_executables)
            m_executables = Shell::executables(m_programPath);
        return Shell::sections(*shell, *m_executables);
    }
    QHash<QString, Flea::Hit> hits;
    if (RootSearch::Index::usable(query)) {
        hits = m_index.hits(query, ctx.sensitivity);
        ctx.fleaHits = &hits;
    }
    std::optional<Calculator::Result> calculation;
    if (ctx.filter == "all")
        calculation = calculate(query);
    if (calculation)
        ctx.calculation = &*calculation;
    const QList<RootSearch::Candidate> offered = fallbackRows(query.trimmed());
    if (m_sources.quicklinks)
        ctx.fallbacks = &offered;
    std::optional<RootSearch::Candidate> link;
    if (const auto url = Quicklinks::typedUrl(query))
        link = withIcon(Quicklinks::urlCandidate(*url, query));
    if (link)
        ctx.link = &*link;
    QList<RootSearch::Section> sections = RootSearch::rootSections(m_candidates, query, ctx);
    // A query that names a language: its translation first, as the
    // calculator's answer would be.
    if (const auto request = rootTranslation(query))
        sections.prepend(RootSearch::Section{QStringLiteral("translation"), tr("Translation"), {translationCard(*request)}});
    if (const auto volume = volumeCandidate(query))
        sections.prepend(RootSearch::Section{QStringLiteral("volume"), tr("Volume"), {*volume}});
    if (const auto reminder = reminderCandidate(ReminderId, query))
        sections.prepend(RootSearch::Section{QStringLiteral("reminder"), tr("Reminder"), {*reminder}});
    if (const auto note = noteCandidate(query))
        sections.prepend(RootSearch::Section{QStringLiteral("note"), tr("Daily Note"), {*note}});
    for (RootSearch::Section &section : sections)
        for (RootSearch::Candidate &row : section.rows)
            decorateSystem(&row);
    // Up to five files below the results, from the index; a project is
    // listed among the results already.
    if (m_fileAsk && m_fileAsk->limit > RootFiles && !query.trimmed().isEmpty()) {
        QSet<QString> listed;
        for (const RootSearch::Section &section : std::as_const(sections))
            for (const RootSearch::Candidate &row : section.rows)
                listed << row.id;
        const QString home = fileHome();
        RootSearch::Section files{QStringLiteral("files"), tr("Files"), {}};
        for (const Files::Hit &hit : std::as_const(m_fileHits)) {
            if (files.rows.size() >= RootFiles)
                break;
            if ((hit.project && m_config.filesInRoot) || listed.contains(Files::Prefix + hit.path) || !QFileInfo::exists(hit.path))
                continue;
            files.rows << RootSearch::decorate(Files::candidate(hit.path, hit.folder, home), ctx);
        }
        if (!files.rows.isEmpty()) {
            qsizetype at = sections.size();
            for (qsizetype i = 0; i < sections.size(); ++i)
                if (sections[i].id == "fallback-commands")
                    at = i;
            sections.insert(at, files);
        }
    }
    // Last of the fallbacks: what can be done with the text itself. Asking
    // AI comes after the searches, so ↵ on a query nothing matched still
    // searches the web.
    for (RootSearch::Section &section : sections) {
        if (section.id != "fallback-commands")
            continue;
        if (m_config.aiFallback)
            if (const auto ask = aiCandidate(AiPrefix + "new", query))
                section.rows << *ask;
        if (const auto typed = candidate(TypedTextId, query))
            section.rows << *typed;
    }
    return sections;
}

std::optional<RootSearch::Candidate> Backend::candidate(const QString &id, const QString &query) const {
    if (id == RootSearch::CalculatorId) {
        const auto result = calculate(query);
        return result ? std::optional(RootSearch::calculatorCandidate(*result)) : std::nullopt;
    }
    if (id.startsWith(RootSearch::HistoryPrefix)) {
        const auto entry = m_sources.calculator ? m_sources.calculator->entry(id.mid(RootSearch::HistoryPrefix.size()))
                                                : std::nullopt;
        return entry ? std::optional(RootSearch::historyCandidate(*entry, m_clock())) : std::nullopt;
    }
    if (id.startsWith(RootSearch::WindowPrefix))
        return m_sources.windows ? RootSearch::windowCandidate(m_sources.windows->clients(), appEntries(),
                                                               id.mid(RootSearch::WindowPrefix.size()), m_sources.windows->blocks())
                                 : std::nullopt;
    if (id.startsWith(RootSearch::ThemePrefix)) {
        const Themes::Theme *theme = m_sources.themes ? m_sources.themes->theme(id.mid(RootSearch::ThemePrefix.size())) : nullptr;
        return theme ? std::optional(RootSearch::themeCandidate(*theme, m_sources.themes->current())) : std::nullopt;
    }
    if (id.startsWith(RootSearch::ClipboardPrefix)) {
        const auto entry = m_sources.clipboard ? m_sources.clipboard->entry(id.mid(RootSearch::ClipboardPrefix.size()))
                                               : std::nullopt;
        return entry ? std::optional(RootSearch::clipboardCandidate(*entry, m_clock())) : std::nullopt;
    }
    if (id.startsWith(RootSearch::EmojiPrefix)) {
        const Emoji::Item *item = m_sources.emoji ? m_sources.emoji->item(id.mid(RootSearch::EmojiPrefix.size())) : nullptr;
        return item ? std::optional(RootSearch::emojiCandidate(*item, m_sources.emoji->state(m_clock()))) : std::nullopt;
    }
    if (id.startsWith(OutputPrefix))
        return id == outputId() ? outputCandidate() : std::nullopt;
    if (id.startsWith(TextPrefix))
        return textCandidate(id);
    if (id == TranslationId) {
        const auto request = rootTranslation(query);
        return request ? std::optional(translationCard(*request)) : std::nullopt;
    }
    if (id.startsWith(TranslatePrefix))
        return translateCandidate(id);
    if (id.startsWith(AiPrefix))
        return aiCandidate(id, query);
    if (id == VolumeId)
        return volumeCandidate(query);
    if (id.startsWith(AudioOutputPrefix) || id.startsWith(AudioInputPrefix))
        return audioCandidate(id);
    if (id.startsWith(BluetoothPrefix) || id.startsWith(NetworkPrefix) || id.startsWith(LayoutPrefix) || id == "bluetooth-scan"
        || id == "wifi-rescan")
        return deviceCandidate(id);
    if (id == ReminderId || id.startsWith(ReminderPrefix))
        return reminderCandidate(id, query);
    if (id == NoteId)
        return noteCandidate(query);
    if (id.startsWith(PasswordPrefix) || id.startsWith(PasswordStatusPrefix))
        return passwordCandidate(id);
    if (id.startsWith(Processes::Prefix))
        return processCandidate(id);
    if (id.startsWith(PackagePrefix) || id.startsWith(AurPrefix) || id == AurSearchId)
        return packageCandidate(id, query);
    if (id.startsWith(SshPrefix))
        return sshCandidate(id);
    if (id == TypedTextId) {
        if (query.trimmed().isEmpty())
            return std::nullopt;
        RootSearch::Candidate c;
        c.id = TypedTextId;
        c.type = QStringLiteral("command");
        c.kind = QStringLiteral("typed-text");
        c.title = tr("Text Actions");
        c.subtitle = query.trimmed();
        c.typeLabel = tr("Fallback");
        c.glyph = QStringLiteral(u"\uf246");
        c.when = RootSearch::When::Searching;
        return c;
    }
    if (id == Shell::RunId) {
        const auto shell = Shell::command(query);
        if (!shell)
            return std::nullopt;
        if (!m_executables)
            m_executables = Shell::executables(m_programPath);
        return Shell::runCandidate(*shell, *m_executables);
    }
    if (id.startsWith(Shell::ExecPrefix)) {
        const QString name = id.mid(Shell::ExecPrefix.size());
        if (!m_executables)
            m_executables = Shell::executables(m_programPath);
        for (const Shell::Executable &executable : *m_executables)
            if (executable.name == name)
                return Shell::executableCandidate(executable);
        return std::nullopt;
    }
    if (id.startsWith(Scripts::ItemPrefix))
        return itemCandidate(id);
    if (id.startsWith(Pick::Prefix))
        return m_pick ? m_pick->candidate(id) : std::nullopt;
    if (id == Quicklinks::UrlId) {
        const auto url = Quicklinks::typedUrl(query);
        return url ? std::optional(withIcon(Quicklinks::urlCandidate(*url, query))) : std::nullopt;
    }
    if (id.startsWith(Quicklinks::FallbackPrefix)) {
        const QList<RootSearch::Candidate> rows =
            m_sources.quicklinks ? fallbackRows(query.trimmed()) : RootSearch::fallbacks(query.trimmed());
        for (const RootSearch::Candidate &fallback : rows)
            if (fallback.id == id)
                return fallback;
        return std::nullopt;
    }
    if (id.startsWith(OpenWithPrefix))
        return openWithCandidate(id);
    const auto at = m_byId.constFind(id);
    if (at == m_byId.constEnd()) {
        if (id.startsWith(Files::Prefix) || id.startsWith(Files::ProjectPrefix))
            return fileCandidate(id);
        return std::nullopt;
    }
    RootSearch::Candidate c = RootSearch::decorate(m_candidates.at(*at), context());
    decorateSystem(&c);
    return c;
}

QList<RootSearch::Action> Backend::actions(const QString &id, const QString &query) const {
    if (id.startsWith(RootSearch::ClipboardPrefix)) {
        const auto entry = m_sources.clipboard ? m_sources.clipboard->entry(id.mid(RootSearch::ClipboardPrefix.size()))
                                               : std::nullopt;
        return entry ? RootSearch::clipboardActions(*entry, RootSearch::appName(appEntries(), m_activeClass))
                     : QList<RootSearch::Action>();
    }
    if (id.startsWith(RootSearch::EmojiPrefix)) {
        const Emoji::Item *item = m_sources.emoji ? m_sources.emoji->item(id.mid(RootSearch::EmojiPrefix.size())) : nullptr;
        return item ? RootSearch::emojiActions(*item, m_sources.emoji->state(m_clock()),
                                               RootSearch::appName(appEntries(), m_activeClass))
                    : QList<RootSearch::Action>();
    }
    if (id.startsWith(OutputPrefix)) {
        const Scripts::Command *command = m_sources.scripts ? m_sources.scripts->command(m_outputRun.path) : nullptr;
        if ((!command && m_outputRun.shell.isEmpty()) || id != outputId())
            return {};
        const QString app = RootSearch::appName(appEntries(), m_activeClass);
        const RootSearch::Action copy{"copy-output", tr("Copy Output"), "", "primary", QStringLiteral(u"\uf0c5")};
        const RootSearch::Action paste{"paste-output", app.isEmpty() ? tr("Paste to Active App") : tr("Paste to %1").arg(app), "",
                                       "primary", QStringLiteral(u"\uf0ea")};
        // Text to use pastes first; a report is copied first.
        QList<RootSearch::Action> list = command && command->output == "text" ? QList<RootSearch::Action>{paste, copy}
                                                                               : QList<RootSearch::Action>{copy, paste};
        list[0].shortcut = QStringLiteral("↵");
        list[1].shortcut = QStringLiteral("Ctrl ↵");
        if (m_outputRun.running)
            list << RootSearch::Action{"stop", tr("Stop Script"), "Ctrl .", "primary", QStringLiteral(u"\uf04d")};
        else
            list << RootSearch::Action{"run-again", tr("Run Again"), "Ctrl R", "primary", QStringLiteral(u"\uf01e")};
        if (command)
            list << RootSearch::Action{"edit-script", tr("Edit Script"), "", "configure", QStringLiteral(u"\uf044")};
        return list;
    }
    if (id.startsWith(Scripts::ItemPrefix)) {
        const auto c = itemCandidate(id);
        return c ? itemActions(*c) : QList<RootSearch::Action>();
    }
    if (id == Shell::RunId || id.startsWith(Shell::ExecPrefix)) {
        const auto c = candidate(id, query);
        return c ? Shell::actions(*c) : QList<RootSearch::Action>();
    }
    if (id.startsWith(Pick::Prefix))
        return m_pick ? m_pick->actions(id) : QList<RootSearch::Action>();
    if (id.startsWith(TextPrefix)) {
        const auto c = textCandidate(id);
        return c ? textActions(*c) : QList<RootSearch::Action>();
    }
    if (id == TypedTextId)
        return {RootSearch::Action{"open", tr("Text Actions"), "↵", "primary", QStringLiteral(u"\uf246")}};
    if (id == VolumeId || id.startsWith(AudioOutputPrefix) || id.startsWith(AudioInputPrefix)) {
        const auto c = candidate(id, query);
        if (!c)
            return {};
        const QString title = id == VolumeId ? c->title : tr("Switch to %1").arg(c->title);
        return {RootSearch::Action{"open", title, "↵", "primary", c->glyph}};
    }
    if (id.startsWith(BluetoothPrefix) || id.startsWith(NetworkPrefix) || id.startsWith(LayoutPrefix) || id == "bluetooth-scan"
        || id == "wifi-rescan") {
        const auto c = deviceCandidate(id);
        return c ? deviceActions(*c) : QList<RootSearch::Action>();
    }
    if (id == ReminderId || id.startsWith(ReminderPrefix)) {
        const auto c = reminderCandidate(id, query);
        return c ? reminderActions(*c) : QList<RootSearch::Action>();
    }
    if (id.startsWith(PasswordPrefix) || id.startsWith(PasswordStatusPrefix)) {
        const auto c = passwordCandidate(id);
        return c ? passwordActions(*c) : QList<RootSearch::Action>();
    }
    if (id == NoteId) {
        if (!noteCandidate(query))
            return {};
        return {RootSearch::Action{"open", tr("Add to Daily Note"), "↵", "primary", QStringLiteral(u"\uf249")},
                RootSearch::Action{"open-note", tr("Add and Open Daily Note"), "Ctrl ↵", "primary", QStringLiteral(u"\uf02d")}};
    }
    if (id.startsWith(Processes::Prefix)) {
        const auto c = processCandidate(id);
        return c ? processActions(*c) : QList<RootSearch::Action>();
    }
    if (id.startsWith(PackagePrefix) || id.startsWith(AurPrefix) || id == AurSearchId) {
        const auto c = packageCandidate(id, query);
        return c ? packageActions(*c) : QList<RootSearch::Action>();
    }
    if (id.startsWith(SshPrefix)) {
        const auto c = sshCandidate(id);
        return c ? sshActions(*c) : QList<RootSearch::Action>();
    }
    if (id == TranslationId || id.startsWith(TranslatePrefix)) {
        const auto c = candidate(id, query);
        return c ? translationActions(*c) : QList<RootSearch::Action>();
    }
    if (id.startsWith(AiPrefix)) {
        const auto c = aiCandidate(id, query);
        return c ? aiActions(*c) : QList<RootSearch::Action>();
    }
    const auto c = candidate(id, query);
    if (!c)
        return {};
    QList<RootSearch::Action> list = RootSearch::actionsFor(*c);
    // An AI command says what it does on ↵.
    if (c->kind == "ai-command" && !list.isEmpty()) {
        list[0].title = c->title;
        list[0].icon = c->glyph;
    }
    if (c->kind == "snippet" && !list.isEmpty()) {
        // Pasted where the keyboard goes back to, named as Clipboard History names it.
        const QString app = RootSearch::appName(appEntries(), m_activeClass);
        list[0].title = app.isEmpty() ? tr("Paste to Active App") : tr("Paste to %1").arg(app);
    }
    return list;
}

QStringList Backend::emojiGroups() const { return m_sources.emoji ? m_sources.emoji->data().groups : QStringList(); }

QList<QPair<QString, QString>> Backend::about(const QString &id, const QString &query) const {
    if (const auto detail = clipboardDetail(id))
        return detail->info;
    if (id.startsWith(RootSearch::EmojiPrefix)) {
        const Emoji::Item *item = m_sources.emoji ? m_sources.emoji->item(id.mid(RootSearch::EmojiPrefix.size())) : nullptr;
        return item ? RootSearch::emojiAbout(*item, m_sources.emoji->tone()) : QList<QPair<QString, QString>>();
    }
    const auto c = candidate(id, query);
    return c ? RootSearch::aboutFor(*c, m_clock()) : QList<QPair<QString, QString>>();
}

std::optional<ClipboardHistory::Detail> Backend::clipboardDetail(const QString &id) const {
    if (id.startsWith(Files::Prefix) || id.startsWith(Files::ProjectPrefix)) {
        const QString path = id.mid(id.indexOf(':') + 1);
        const QFileInfo info(path);
        if (!info.isAbsolute() || !info.exists())
            return std::nullopt;
        static const QMimeDatabase mimes;
        // A picture is shown as it is; a PDF or a video by a picture of it.
        QString thumbnail;
        if (info.isFile() && m_sources.thumbnails
            && !mimes.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name().startsWith("image/"))
            thumbnail = m_sources.thumbnails->thumbnail(path);
        return Files::detail(path, thumbnail, fileHome());
    }
    if (id.startsWith(TextPrefix))
        return textDetail(id);
    if (id.startsWith(TranslatePrefix))
        return translateDetail(id);
    if (id.startsWith(Snippets::Prefix)) {
        const Snippets::Snippet *snippet = m_sources.snippets ? m_sources.snippets->snippet(id.mid(Snippets::Prefix.size())) : nullptr;
        return snippet ? std::optional(Snippets::detail(*snippet)) : std::nullopt;
    }
    if (!id.startsWith(RootSearch::ClipboardPrefix) || !m_sources.clipboard)
        return std::nullopt;
    const auto entry = m_sources.clipboard->entry(id.mid(RootSearch::ClipboardPrefix.size()));
    return entry ? std::optional(ClipboardHistory::detail(*entry)) : std::nullopt;
}

QStringList Backend::searchHistory() const {
    return m_sources.frecency ? m_sources.frecency->searchHistory() : QStringList();
}

Outcome Backend::failure(const QString &title, const QString &message) const {
    Toast toast;
    toast.failure = true;
    toast.title = title;
    toast.message = message;
    // Every failure can be copied, to paste into a bug report.
    toast.actions << Toast::Action{"copy-error", tr("Copy Error Message"), tr("Copied to Clipboard"), {},
                                   message.isEmpty() ? title : title + ": " + message};
    Outcome outcome;
    outcome.toast = toast;
    return outcome;
}

Outcome Backend::perform(const QString &id, const QString &action, const QString &query,
                         const QHash<QString, QString> &arguments, bool confirmed) {
    const QString q = query.trimmed();
    const std::optional<RootSearch::Candidate> found = candidate(id, q);
    if (!found && (id.startsWith(Files::Prefix) || id.startsWith(Files::ProjectPrefix)))
        return failure(tr("%1 no longer exists").arg(id.mid(id.indexOf(':') + 1)));
    if (!found)
        return failure(tr("Unknown command %1").arg(id));
    const RootSearch::Candidate &c = *found;
    auto visit = [&] {
        if (m_sources.frecency)
            m_sources.frecency->recordVisit(id, q, m_clock());
    };
    Outcome done;
    done.close = true;

    if (!confirmed) {
        if (const auto confirmation = RootSearch::confirmationFor(id, action)) {
            Outcome ask;
            ask.confirm = confirmation;
            return ask;
        }
    }

    if (c.kind == "calculator" || c.kind == "calculator-history")
        return calculatorAction(c, action);
    // Favourites, aliases, ranking and disabling work alike on every row.
    const bool shared = action.startsWith("favorite-") || action == "set-alias" || action == "remove-alias"
                        || action == "reset-ranking" || action == "disable" || action == "copy-deeplink";
    if (c.kind == "snippet" && !shared)
        return snippetAction(c, action, q, arguments);
    if (c.kind == "text")
        return textAction(c, action);
    if (c.kind == "translation" || c.kind == "translation-result" || c.kind == "translate-language")
        return translationAction(c, action, query);
    if (c.kind.startsWith(QLatin1String("ai-")) && !shared)
        return aiAction(c, action, query, arguments);
    if ((id == "builtin:ai-key-anthropic" || id == "builtin:ai-key-openai") && action == "open") {
        // Asked in a masked field; it goes to the keyring on secret-tool's
        // standard input, and Omago keeps it nowhere.
        View ask;
        ask.kind = QStringLiteral("input");
        ask.title = id.endsWith("anthropic") ? tr("Anthropic API Key") : tr("OpenAI API Key");
        ask.commandId = id;
        ask.purpose = QStringLiteral("password");
        ask.argument = QStringLiteral("key");
        ask.action = QStringLiteral("save-key");
        ask.placeholder = tr("Paste the key");
        Outcome next;
        next.push = ask;
        return next;
    }
    if ((id == "builtin:ai-key-anthropic" || id == "builtin:ai-key-openai") && action == "save-key")
        return storeAiKey(id.endsWith("anthropic") ? QStringLiteral("anthropic") : QStringLiteral("openai"),
                          arguments.value(QStringLiteral("key")));
    if (id == "builtin:ai-forget-keys" && action == "open") {
        for (const char *provider : {"anthropic", "openai"})
            if (m_platform)
                m_platform->run("secret-tool", QStringList{QStringLiteral("clear")} + Ai::keyAttributes(provider), QByteArray(),
                                [](int, const QByteArray &, const QByteArray &) {});
        Outcome done;
        done.close = true;
        done.hud = tr("Omago's AI keys are gone from your keyring");
        return done;
    }
    if (c.kind == "volume")
        return volumeAction(query);
    if (c.kind == "audio-output" || c.kind == "audio-input")
        return audioAction(c, action);
    if (c.kind == "bluetooth" || c.kind == "wifi" || c.kind == "layout" || c.kind == "device-scan")
        return deviceAction(c, action, arguments);
    if (c.kind == "reminder" || c.kind == "pending-reminder")
        return reminderAction(c, action, query);
    if (c.kind == "password" || c.kind == "password-status")
        return passwordAction(c, action, arguments);
    if (c.kind == "note") {
        if (action != "open" && action != "open-note")
            return failure(tr("Unknown action %1").arg(action));
        Outcome added = addToNote(c.title);
        return action == "open-note" && !added.toast ? openNote() : added;
    }
    if (id == "builtin:daily-note-add" && action == "open") {
        if (!m_config.notes)
            return failure(tr("The daily note is turned off"), tr("[notes] enabled is false in config.toml"));
        visit();
        Outcome next;
        next.query = QStringLiteral("note ");
        return next;
    }
    if (id == "builtin:daily-note-open" && action == "open") {
        visit();
        return openNote();
    }
    if (c.kind == "process")
        return processAction(c, action, confirmed);
    if (c.kind == "package" || c.kind == "aur-package" || c.kind == "aur-search" || c.kind == "aur-status")
        return packageAction(c, action, query, confirmed);
    if (c.kind == "ssh-host")
        return sshAction(c, action);
    if (c.kind == "app" && action == "uninstall")
        return uninstallApp(c, confirmed);
    if (id == "builtin:clear-reminders" && action == "open") {
        visit();
        if (!start({"omarchy-reminder", "clear"}))
            return failure(tr("%1 could not be started").arg("omarchy-reminder"));
        return done;
    }
    if ((id == "builtin:toggle-bluetooth" || id == "builtin:toggle-wifi" || id == "builtin:next-keyboard-layout")
        && action == "open") {
        visit();
        return toggleRadio(id);
    }
    if (id.startsWith("builtin:media-") && action == "open") {
        visit();
        return mediaAction(id);
    }
    if ((id == "builtin:toggle-mute" || id == "builtin:toggle-microphone") && action == "open") {
        visit();
        const QStringList command = id == "builtin:toggle-mute" ? QStringList{"omarchy-audio-output-volume", "mute-toggle"}
                                                                : QStringList{"omarchy-audio-input-mute"};
        if (!start(command))
            return failure(tr("%1 could not be started").arg(command.first()));
        return done;
    }
    if (id == "builtin:set-reminder" && action == "open") {
        visit();
        Outcome next;
        next.query = QStringLiteral("timer ");
        return next;
    }
    if (id == "builtin:translate" && action == "open") {
        if (!m_config.translate)
            return failure(tr("Translation is turned off"), tr("[translate] enabled is false in config.toml"));
        visit();
        Outcome next;
        next.query = QStringLiteral("translate ");
        return next;
    }
    if (c.kind == "typed-text") {
        Outcome next;
        next.push = textView(query, false);
        return next;
    }
    if (id == "builtin:selection-actions" && action == "open") {
        visit();
        return openSelection();
    }
    if (id == "builtin:clipboard-text-actions" && action == "open") {
        visit();
        return openClipboardText();
    }
    if ((c.kind == "file" || c.kind == "folder" || c.kind == "project") && !shared)
        return fileAction(c, action, q);
    if (c.kind == "open-with")
        return openWithAction(c, action);
    if ((c.kind == "quicklink" || c.kind == "url" || c.kind == "bookmark" || (c.kind == "fallback" && !c.target.isEmpty()))
        && !shared)
        return quicklinkAction(c, action, q, arguments);
    if (id == "builtin:create-quicklink") {
        if (action != "open")
            return failure(tr("Unknown action %1").arg(action));
        visit();
        return createQuicklink(arguments);
    }
    if (c.kind == "clipboard" && action == "save-as-snippet")
        return saveAsSnippet(c, arguments.value(QStringLiteral("snippet-name")));
    if (id == "builtin:create-snippet" || id == "builtin:save-selection-as-snippet") {
        if (action != "open")
            return failure(tr("Unknown action %1").arg(action));
        visit();
        return createSnippet(arguments, id == "builtin:save-selection-as-snippet");
    }
    if (c.kind == "window")
        return windowAction(c, action);
    if (c.kind == "clipboard")
        return clipboardAction(c, action);
    if (c.kind == "emoji")
        return emojiAction(c, action, query);
    if (c.kind == "script" && !shared)
        return scriptAction(c, action, q, arguments, confirmed);
    if (c.kind == "script-output")
        return outputAction(action);
    if (c.kind == "script-item")
        return itemAction(c, action);
    if (c.kind == "shell")
        return shellAction(c, action);
    if (c.kind == "pick")
        return pickAction(c, action);
    if (c.kind == "theme") {
        if (action != "open")
            return failure(tr("Unknown action %1").arg(action));
        if (!m_sources.themes || !m_sources.themes->apply(c.id.mid(RootSearch::ThemePrefix.size())))
            return failure(tr("omarchy-theme-set could not be started"));
        return done;
    }

    if (action == "open") {
        if (c.kind == "app") {
            visit();
            focusOrLaunch(c);
            return done;
        }
        if (c.kind == "app-action") {
            const Apps::Entry *entry = m_sources.apps ? m_sources.apps->entry(c.appId) : nullptr;
            if (!entry)
                return failure(tr("%1 is no longer installed").arg(c.subtitle));
            for (const Apps::Action &desktopAction : entry->actions) {
                if (desktopAction.id != c.appAction)
                    continue;
                if (!start(Apps::launch(*entry, desktopAction)))
                    return failure(tr("%1 could not be started").arg(c.title));
                visit();
                return done;
            }
            return failure(tr("%1 is no longer installed").arg(c.title));
        }
        if (c.kind == "omarchy-action") {
            if (c.disabled)
                return failure(tr("%1 is already set up").arg(c.title));
            visit();
            runShell(c.action);
            return done;
        }
        if (c.kind == "omarchy-menu") {
            visit();
            return openMenu(c.menuId);
        }
        if (c.kind == "omarchy-link") {
            visit();
            if (!m_sources.menu || !m_sources.menu->tree().items.contains(c.target))
                return failure(tr("Menu %1 not found").arg(c.target));
            return openMenu(c.target);
        }
        if (c.kind == "builtin") {
            if (!c.windowCommand.isEmpty()) {
                visit();
                if (!m_sources.windows)
                    return failure(tr("Window Management isn't available"));
                m_sources.windows->run(c.windowCommand);
                return done;
            }
            if (!c.view.isEmpty()) {
                visit();
                return openView(c);
            }
            if (id == "builtin:paste-plain-text") {
                visit();
                return pastePlainText();
            }
            if (id == "builtin:paste-next")
                return pasteNext();
            if (id == "builtin:pick-color") {
                visit();
                return pickColor();
            }
            if (!c.url.isEmpty()) {
                const int missing = RootSearch::missingArgument(c.arguments, arguments);
                if (missing >= 0) {
                    // Asked for in a field of its own, then run with it.
                    View input;
                    input.kind = "input";
                    input.purpose = "argument";
                    input.commandId = id;
                    input.argument = c.arguments[missing].name;
                    input.placeholder = c.arguments[missing].placeholder;
                    input.title = c.title;
                    Outcome ask;
                    ask.push = input;
                    return ask;
                }
                QString error;
                if (!openPrivately(RootSearch::fillArguments(c.url, arguments), &error))
                    return failure(tr("The browser could not be opened"), error);
                visit();
                return done;
            }
            visit();
            if (!c.summon.isEmpty())
                summon(c.summon, c.payload.isEmpty() ? QStringLiteral("{}") : c.payload);
            return done;
        }
        if (c.kind == "fallback") {
            QString error;
            if (!openPrivately(RootSearch::fallbackUrl(c.url, q), &error))
                return failure(tr("The browser could not be opened"), error);
            return done;
        }
        return failure(tr("%1 can't be opened").arg(c.title));
    }

    if (action == "open-new") {
        if (c.kind != "app")
            return failure(tr("%1 can't open a new window").arg(c.title));
        visit();
        launch(c);
        return done;
    }
    if (action == "open-in-omarchy-menu") {
        QString route = c.menuId;
        if (c.kind == "omarchy-action") {
            const QString parent = m_sources.menu ? m_sources.menu->tree().items.value(c.menuId).parent : QString();
            route = parent.isEmpty() ? QStringLiteral("root") : parent;
        } else if (c.kind == "omarchy-link") {
            route = c.target;
        }
        summon("omarchy.menu", QString::fromUtf8(QJsonDocument(QJsonObject{{"menu", route}}).toJson(QJsonDocument::Compact)));
        return done;
    }
    if (action == "copy-deeplink") {
        copy(Deeplink::forCommand(id));
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "copy-id" || action == "copy-command") {
        copy(action == "copy-id" ? c.appId + ".desktop" : c.action);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "show-in-file-manager") {
        const Apps::Entry *entry = m_sources.apps ? m_sources.apps->entry(c.appId) : nullptr;
        if (!entry)
            return failure(tr("%1 is no longer installed").arg(c.title));
        if (!showInFileManager(entry->path))
            return failure(tr("The file manager could not be opened"));
        return done;
    }
    if (action.startsWith("favorite-")) {
        if (!m_sources.commands)
            return failure(tr("Favorites can't be saved"));
        m_sources.commands->setFavoriteOrders(RootSearch::reorderFavorites(m_sources.commands->commands(), id, action));
        Outcome toast;
        Toast message;
        message.title = action == "favorite-add"      ? tr("Added to Favorites")
                        : action == "favorite-remove" ? tr("Removed from Favorites")
                        : action == "favorite-up"     ? tr("Moved Up")
                                                      : tr("Moved Down");
        toast.toast = message;
        return toast;
    }
    if (action == "set-alias") {
        View input;
        input.kind = "input";
        input.purpose = "alias";
        input.commandId = id;
        input.title = tr("Alias for %1").arg(c.title);
        input.placeholder = tr("Alias");
        input.value = c.alias;
        Outcome push;
        push.push = input;
        return push;
    }
    if (action == "remove-alias") {
        if (m_sources.commands)
            m_sources.commands->update(id, [](RootSearch::Settings &s) { s.alias.clear(); });
        Outcome toast;
        toast.toast = Toast{false, tr("Alias removed"), {}, {}};
        return toast;
    }
    if (action == "reset-ranking") {
        if (m_sources.frecency)
            m_sources.frecency->reset(id);
        Outcome toast;
        toast.toast = Toast{false, tr("Ranking reset"), {}, {}};
        return toast;
    }
    if (action == "disable") {
        if (!m_sources.commands)
            return failure(tr("%1 can't be disabled").arg(c.title));
        m_sources.commands->update(id, [](RootSearch::Settings &s) { s.enabled = false; });
        QPointer<CommandStore> commands(m_sources.commands);
        Toast message;
        message.title = tr("%1 disabled").arg(c.title);
        message.actions << Toast::Action{"undo", tr("Undo"), tr("%1 enabled").arg(c.title),
                                         [commands, id] {
                                             if (commands)
                                                 commands->update(id, [](RootSearch::Settings &s) { s.enabled = true; });
                                         },
                                         {}};
        Outcome toast;
        toast.toast = message;
        return toast;
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::calculatorAction(const RootSearch::Candidate &c, const QString &action) {
    // Using an answer keeps it in Calculator History; one from there is kept.
    auto save = [&] {
        if (c.kind == "calculator" && m_sources.calculator)
            m_sources.calculator->save({QString(), c.subtitle, c.title, c.copy, c.calcKind, 0}, m_clock());
    };
    Outcome done;
    done.close = true;
    if (action == "open" || action == "copy-answer") {
        save();
        copy(c.copy);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "paste-answer") {
        save();
        paste(c.copy);
        return done;
    }
    if (action == "copy-question-answer") {
        save();
        copy(c.subtitle + " = " + c.title);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "keep-calculating") {
        Outcome next;
        next.query = c.copy;
        return next;
    }
    if (action == "open-history") {
        View view;
        view.kind = "calculator-history";
        view.title = tr("Calculator History");
        Outcome push;
        push.push = view;
        return push;
    }
    if (action == "delete-entry" || action == "delete-all-entries") {
        if (!m_sources.calculator || m_sources.calculator->readOnly())
            return failure(tr("Calculator History can't be changed"),
                           m_sources.calculator ? m_sources.calculator->problem() : QString());
        Outcome toast;
        if (action == "delete-entry") {
            m_sources.calculator->remove(c.historyId);
            toast.toast = Toast{false, tr("Entry deleted"), {}, {}};
        } else {
            m_sources.calculator->clear();
            toast.toast = Toast{false, tr("History cleared"), {}, {}};
        }
        return toast;
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::openView(const RootSearch::Candidate &c) {
    View view;
    view.kind = c.view;
    view.title = c.title;
    // Both lists are asked for again as they open; what was there shows
    // meanwhile, and the view opens on the current theme.
    if (view.kind == "windows" && m_sources.windows)
        m_sources.windows->refreshClients();
    if (view.kind == "audio-outputs" || view.kind == "audio-inputs")
        readAudio(view.kind == "audio-inputs");
    if (view.kind == "bluetooth")
        readBluetooth(false);
    if (view.kind == "wifi")
        readNetworks(false);
    if (view.kind == "keyboard-layouts")
        readLayouts();
    if (view.kind == "reminders")
        readReminders();
    if (view.kind == "processes")
        readProcesses();
    if (view.kind == "packages")
        readPackages();
    if (view.kind == "ssh-hosts")
        readSshHosts();
    if (view.kind == "passwords") {
        if (!m_config.passwords)
            return failure(tr("Search Passwords is turned off"), tr("[passwords] enabled is false in config.toml"));
        readVault();
    }
    if (view.kind == "ai") {
        if (!m_config.ai)
            return failure(tr("AI is turned off"), tr("[ai] enabled is false in config.toml"));
        // A new chat, empty until a question is asked.
        stopAi();
        m_ai = AiChat();
        emit aiChanged();
    }
    if (view.kind == "themes" && m_sources.themes) {
        m_sources.themes->refresh();
        if (!m_sources.themes->current().isEmpty())
            view.select = RootSearch::ThemePrefix + m_sources.themes->current();
    }
    Outcome push;
    push.push = view;
    return push;
}

Outcome Backend::windowAction(const RootSearch::Candidate &c, const QString &action) {
    if (!m_sources.windows)
        return failure(tr("Window Management isn't available"));
    Outcome done;
    done.close = true;
    if (action == "open") {
        // Once Omago's layer has let go of the keyboard; before, Hyprland
        // gives it straight back to the layer.
        QPointer<Backend> self(this);
        const QString address = c.address, workspace = c.workspace;
        m_release([self, address, workspace] {
            if (self)
                self->focus(address, workspace);
        });
        return done;
    }
    if (action == "close-window") {
        // The list follows by itself: Hyprland tells of the closed window.
        m_sources.windows->close(c.address);
        Outcome toast;
        toast.toast = Toast{false, tr("Closing %1").arg(c.title), {}, {}};
        return toast;
    }
    if (action.startsWith("window:")) {
        const QString name = action.mid(QStringLiteral("window:").size());
        if (!WindowManagement::command(name))
            return failure(tr("Unknown action %1").arg(action));
        QPointer<Backend> self(this);
        const QString address = c.address;
        // Placed where it goes, then brought to the front, unless it went
        // out of sight.
        const bool raise = name != "minimize";
        m_sources.windows->run(name, address, [self, address, raise](const QString &error) {
            if (self && error.isEmpty() && raise)
                self->m_release([self, address] {
                    if (self)
                        self->focus(address, QString());
                });
        });
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}

void Backend::runWindowCommand(const QString &name, std::function<void(const QString &error)> done) {
    if (!m_sources.windows) {
        const QString error = tr("Window Management isn't available");
        hud(error, true);
        if (done)
            done(error);
        return;
    }
    // A failure reaches the OSD through WindowManager::failed.
    m_sources.windows->run(name, QString(), std::move(done));
}

Outcome Backend::saveAlias(const QString &id, const QString &alias) {
    const QString value = alias.trimmed().toLower();
    if (!m_sources.commands)
        return failure(tr("The alias can't be saved"));
    m_sources.commands->update(id, [value](RootSearch::Settings &s) { s.alias = value; });
    Outcome toast;
    toast.toast = Toast{false, value.isEmpty() ? tr("Alias removed") : tr("Alias saved"), {}, {}};
    return toast;
}

Outcome Backend::openMenu(const QString &menuId) {
    const OmarchyMenu::Item item = m_sources.menu ? m_sources.menu->tree().items.value(menuId) : OmarchyMenu::Item{};
    // A provider Omago doesn't fill (apps, themes…) is Omarchy's own to show.
    if (!item.provider.isEmpty() && !OmarchyMenu::provider(item.provider)) {
        summon("omarchy.menu", QString::fromUtf8(QJsonDocument(QJsonObject{{"menu", menuId}}).toJson(QJsonDocument::Compact)));
        Outcome done;
        done.close = true;
        return done;
    }
    View view;
    view.kind = "menu";
    view.menuId = menuId;
    view.title = item.label.isEmpty() ? menuId : item.label;
    Outcome push;
    push.push = view;
    return push;
}

bool Backend::start(const QStringList &command) {
    if (command.isEmpty() || !m_platform)
        return false;
    return m_platform->start(command.first(), command.mid(1));
}

void Backend::launch(const RootSearch::Candidate &candidate) {
    const Apps::Entry *entry = m_sources.apps ? m_sources.apps->entry(candidate.appId) : nullptr;
    const QStringList command = entry ? Apps::launch(*entry)
                                      : QStringList{"uwsm-app", "--", "gtk-launch", "--", candidate.appId + ".desktop"};
    if (!start(command))
        emit failed(tr("%1 could not be started").arg(candidate.title));
}

void Backend::focusOrLaunch(const RootSearch::Candidate &candidate) {
    if (!m_hyprland || !m_hyprland->available() || candidate.windowKeys.isEmpty()) {
        launch(candidate);
        return;
    }
    QPointer<Backend> self(this);
    m_hyprland->request("j/clients", [self, candidate](bool ok, const QByteArray &reply) {
        if (!self)
            return;
        const QJsonArray clients = ok ? QJsonDocument::fromJson(reply).array() : QJsonArray();
        const QString address = Apps::findWindow(clients, candidate.windowKeys);
        if (address.isEmpty()) {
            self->launch(candidate);
            return;
        }
        QString workspace;
        for (const QJsonValue &client : clients)
            if (client.toObject().value("address").toString() == address)
                workspace = client.toObject().value("workspace").toObject().value("name").toString();
        // Focus goes to the window only once Omago's layer has let go of the
        // keyboard; before, Hyprland gives it straight back to the layer.
        self->m_release([self, address, workspace] {
            if (self)
                self->focus(address, workspace);
        });
    });
}

void Backend::focus(const QString &address, const QString &workspace) {
    const QString window = "address:" + address;
    QPointer<Backend> self(this);
    auto raise = [self, window] {
        if (!self || !self->m_hyprland)
            return;
        self->m_hyprland->dispatch("hl.dsp.focus({ window = " + luaString(window) + " })", "focuswindow " + window,
                                   [self, window](bool) {
                                       if (self && self->m_hyprland)
                                           self->m_hyprland->dispatch(
                                               "hl.dsp.window.alter_zorder({ mode = \"top\", window = " + luaString(window) + " })",
                                               "alterzorder top," + window);
                                   });
    };
    // A minimized window waits on a special workspace; it comes to the one
    // in front first.
    if (!workspace.startsWith("special:minimized")) {
        raise();
        return;
    }
    m_hyprland->request("j/activeworkspace", [self, window, raise](bool ok, const QByteArray &reply) {
        if (!self || !self->m_hyprland)
            return;
        const QJsonObject active = QJsonDocument::fromJson(reply).object();
        const QString target = ok ? active.value("name").toString() : QString();
        if (target.isEmpty()) {
            raise();
            return;
        }
        self->m_hyprland->dispatch("hl.dsp.window.move({ workspace = " + luaString(target) + ", window = " + luaString(window) + " })",
                                   "movetoworkspacesilent " + target + "," + window, [raise](bool) { raise(); });
    });
}

void Backend::focusUnderCursor(const QString &launcherMonitor) {
    if (!m_hyprland)
        return;
    QPointer<Backend> self(this);
    auto ask = [self](const QByteArray &command, std::function<void(const QByteArray &)> then) {
        if (!self || !self->m_hyprland)
            return;
        self->m_hyprland->request(command, [self, then](bool ok, const QByteArray &reply) {
            if (ok && self && self->m_hyprland)
                then(reply);
        });
    };
    m_release([self, ask, launcherMonitor] {
        ask("j/cursorpos", [self, ask, launcherMonitor](const QByteArray &cursor) {
            ask("j/monitors", [self, ask, launcherMonitor, cursor](const QByteArray &monitors) {
                ask("j/clients", [self, launcherMonitor, cursor, monitors](const QByteArray &clients) {
                    const QJsonObject point = QJsonDocument::fromJson(cursor).object();
                    const int x = point.value("x").toInt(), y = point.value("y").toInt();
                    const WindowManagement::Spot spot = WindowManagement::spotAt(
                        QJsonDocument::fromJson(clients).array(), QJsonDocument::fromJson(monitors).array(), x, y);
                    // On the launcher's own monitor the keyboard went back
                    // where it was, which is right there.
                    if (spot.address.isEmpty() || spot.monitor == launcherMonitor)
                        return;
                    const QString window = "address:" + spot.address;
                    self->m_hyprland->dispatch("hl.dsp.focus({ window = " + luaString(window) + " })", "focuswindow " + window,
                                               [self, x, y](bool) {
                                                   // Focusing moves the pointer to the window's middle; it
                                                   // goes back to where the user clicked.
                                                   if (self && self->m_hyprland)
                                                       self->m_hyprland->dispatch(
                                                           QStringLiteral("hl.dsp.cursor.move({ x = %1, y = %2 })").arg(x).arg(y),
                                                           QStringLiteral("movecursor %1 %2").arg(x).arg(y));
                                               });
                });
            });
        });
    });
}

void Backend::runShell(const QString &command) {
    if (const auto plugin = OmarchyMenu::summonAction(command)) {
        summon(plugin->id, plugin->payload);
        return;
    }
    // The menu's commands are shell, written by Omarchy or the user's own
    // menu file, and run as Omarchy runs them.
    if (!start({"bash", "-lc", command}))
        emit failed(tr("bash could not be started"));
}

void Backend::summon(const QString &plugin, const QString &payload) {
    if (!start({"omarchy-shell", "shell", "summon", plugin, payload}))
        emit failed(tr("omarchy-shell could not be started"));
}

void Backend::copy(const QString &text) { copyData(text.toUtf8(), QString(), false); }

void Backend::paste(const QString &text) { copyData(text.toUtf8(), QString(), true); }

void Backend::copyData(const QByteArray &data, const QString &mime, bool paste, int left) {
    if (!m_platform)
        return;
    // Omago's own copy comes back through the clipboard watcher; it moves
    // the entry up without counting as one.
    if (m_sources.clipboard)
        m_sources.clipboard->markSelf(QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex()),
                                      m_clock());
    QStringList arguments;
    if (!mime.isEmpty())
        arguments << "--type" << mime;
    QPointer<Backend> self(this);
    m_platform->run("wl-copy", arguments, data, [self, paste, left](int code, const QByteArray &, const QByteArray &errors) {
        if (!self)
            return;
        if (code != 0) {
            emit self->failed(tr("Copying failed: %1").arg(QString::fromUtf8(errors).trimmed()));
            return;
        }
        if (paste)
            self->pressPaste(left);
    });
}

void Backend::pressPaste(int left) {
    // The keystroke goes to the window that has the keyboard once Omago's
    // layer has let go of it.
    QPointer<Backend> self(this);
    m_release([self, left] {
        if (!self)
            return;
        auto press = [self, left](const QString &windowClass) {
            if (!self)
                return;
            QStringList keys = isTerminal(windowClass)
                                   ? QStringList{"wtype", "-M", "ctrl", "-M", "shift", "-k", "v", "-m", "shift", "-m", "ctrl"}
                                   : QStringList{"wtype", "-M", "shift", "-k", "Insert", "-m", "shift"};
            // Then back to a snippet's {cursor}, in the same wtype so the
            // keys can't overtake the paste.
            for (int i = 0; i < left; ++i)
                keys << "-k" << "Left";
            if (!self->start(keys))
                emit self->failed(tr("wtype could not be started"));
        };
        if (!self->m_hyprland || !self->m_hyprland->available()) {
            press(QString());
            return;
        }
        self->m_hyprland->request("j/activewindow", [press](bool ok, const QByteArray &reply) {
            press(ok ? QJsonDocument::fromJson(reply).object().value("class").toString() : QString());
        });
    });
}

void Backend::recordClipboard(const ClipboardHistory::Observation &observation) {
    // The copy shortcut's copy of the selection is no copy of the user's.
    if (takeAwaitedCopy(observation))
        return;
    if (!m_sources.clipboard || !m_config.clipboardHistory)
        return;
    QPointer<Backend> self(this);
    // The app in front made the copy; Omago's own window never takes that
    // place, so a copy made while it is up counts for the window behind.
    auto record = [self, observation](const QString &windowClass) {
        if (!self || !self->m_sources.clipboard)
            return;
        ClipboardHistory::Observation seen = observation;
        if (!windowClass.isEmpty())
            seen.source = ClipboardHistory::Source{windowClass, RootSearch::appName(self->appEntries(), windowClass)};
        self->m_sources.clipboard->record(seen, self->m_clock(), self->m_config.clipboardIgnore);
    };
    if (!m_hyprland || !m_hyprland->available()) {
        record(QString());
        return;
    }
    m_hyprland->request("j/activewindow", [record](bool ok, const QByteArray &reply) {
        record(ok ? QJsonDocument::fromJson(reply).object().value("class").toString() : QString());
    });
}

bool Backend::writeEntry(const ClipboardHistory::Entry &entry, bool paste, bool plain) {
    const QStringList files = ClipboardHistory::filePaths(entry.text);
    QByteArray data;
    QString mime;
    if (plain) {
        data = (files.isEmpty() ? entry.text : files.join('\n')).toUtf8();
        mime = QStringLiteral("text/plain");
    } else if (!entry.path.isEmpty()) {
        // Only a file of the history's own, whatever the store says.
        QFile file(entry.path);
        if (!m_sources.clipboard || !m_sources.clipboard->owns(entry.path) || !file.open(QIODevice::ReadOnly))
            return false;
        data = file.readAll();
        mime = entry.mime;
    } else {
        data = entry.text.toUtf8();
        if (entry.mime == "text/uri-list")
            mime = entry.mime;
    }
    copyData(data, mime, paste);
    return true;
}

Outcome Backend::emojiAction(const RootSearch::Candidate &c, const QString &action, const QString &query) {
    EmojiStore *store = m_sources.emoji;
    const QString symbol = c.id.mid(RootSearch::EmojiPrefix.size());
    if (!store || !store->item(symbol))
        return failure(tr("Unknown emoji"));
    Outcome done;
    done.close = true;
    auto toast = [](const QString &title) {
        Outcome outcome;
        outcome.toast = Toast{false, title, {}, {}};
        return outcome;
    };
    if (action == "open" || action == "paste" || action == "copy") {
        // `copy` is the emoji with the skin tone in use.
        store->recordVisit(symbol, query, m_clock());
        if (action == "copy") {
            copy(c.copy);
            done.hud = tr("Copied to Clipboard");
        } else {
            paste(c.copy);
        }
        return done;
    }
    if (action == "copy-name") {
        copy(c.title);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "pin" || action == "unpin") {
        store->setPinned(symbol, action == "pin");
        return toast(action == "pin" ? tr("Pinned") : tr("Unpinned"));
    }
    if (action == "remove-recent") {
        store->removeRecent(symbol);
        return toast(tr("Removed from Recently Used"));
    }
    if (action == "clear-recent") {
        store->clearRecent();
        return toast(tr("Recently Used cleared"));
    }
    if (action.startsWith("tone:") && Emoji::isTone(action.mid(5))) {
        store->setTone(action.mid(5));
        return toast(tr("Skin tone set"));
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::clipboardAction(const RootSearch::Candidate &c, const QString &action) {
    ClipboardStore *store = m_sources.clipboard;
    if (!store)
        return failure(tr("Clipboard History isn't available"));
    const qint64 now = m_clock();
    if (action == "delete-all-entries") {
        store->clearUnpinned(now);
        Outcome cleared;
        cleared.toast = Toast{false, tr("History cleared"), {}, {}};
        return cleared;
    }
    const auto entry = store->entry(c.id.mid(RootSearch::ClipboardPrefix.size()));
    if (!entry)
        return failure(tr("This entry is no longer in Clipboard History"));
    Outcome done;
    done.close = true;
    if (action == "open" || action == "paste" || action == "copy" || action == "paste-plain") {
        if (!writeEntry(*entry, action != "copy", action == "paste-plain"))
            return failure(tr("The entry's file is missing"));
        if (action == "copy")
            done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "text-actions") {
        QString text = entry->text;
        // A long copy's whole text is in its file.
        if (!entry->path.isEmpty() && store->owns(entry->path)) {
            QFile file(entry->path);
            if (file.open(QIODevice::ReadOnly))
                text = QString::fromUtf8(file.readAll());
        }
        Outcome next;
        next.push = textView(text, false);
        return next;
    }
    if (action == "open-link") {
        QString error;
        if (!openLink(*entry, &error))
            return failure(tr("%1 could not be opened").arg(c.title), error);
        return done;
    }
    if (action == "paste-sequence") {
        // This entry and every one copied after it, oldest first.
        const QList<ClipboardHistory::Entry> entries = store->entries();
        m_sequence.clear();
        for (qsizetype i = 0; i < entries.size(); ++i) {
            m_sequence.prepend(entries[i].id);
            if (entries[i].id == entry->id)
                break;
        }
        m_sequenceNext = 0;
        Outcome first = pasteNext();
        if (first.close && m_sequenceNext < m_sequence.size())
            first.hud = tr("%n more to paste with Paste Next", "", int(m_sequence.size() - m_sequenceNext));
        return first;
    }
    if (action == "copy-image-text" || action == "copy-qr-code") {
        if (ClipboardHistory::primaryCategory(*entry) != "image")
            return failure(tr("%1 is not an image").arg(c.title));
        copyFromImage(*entry, action == "copy-qr-code");
        return done;
    }
    if (action == "pin" || action == "unpin") {
        store->setPinned(entry->id, action == "pin", now);
        Outcome toast;
        toast.toast = Toast{false, action == "pin" ? tr("Pinned") : tr("Unpinned"), {}, {}};
        return toast;
    }
    if (action == "delete-entry") {
        store->remove(entry->id, now);
        Outcome toast;
        toast.toast = Toast{false, tr("Entry deleted"), {}, {}};
        return toast;
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::pasteNext() {
    ClipboardStore *store = m_sources.clipboard;
    while (store && m_sequenceNext < m_sequence.size()) {
        const auto entry = store->entry(m_sequence[m_sequenceNext++]);
        if (!entry || !writeEntry(*entry, true))
            continue; // deleted since
        Outcome done;
        done.close = true;
        if (m_sequenceNext >= m_sequence.size()) {
            m_sequence.clear();
            m_sequenceNext = 0;
            m_sequenceTimer.stop();
        } else {
            m_sequenceTimer.start();
        }
        return done;
    }
    m_sequence.clear();
    m_sequenceNext = 0;
    return failure(tr("Nothing to paste next"), tr("Start a sequence with Paste Sequentially from Here in Clipboard History"));
}

Outcome Backend::pastePlainText() {
    Outcome done;
    done.close = true;
    if (!m_platform)
        return done;
    QPointer<Backend> self(this);
    m_platform->run("wl-paste", {"--no-newline", "--type", "text"}, QByteArray(),
                    [self](int code, const QByteArray &output, const QByteArray &) {
                        if (!self)
                            return;
                        if (code < 0)
                            self->hud(tr("%1 could not be started").arg("wl-paste"), true);
                        else if (code != 0 || output.isEmpty())
                            self->hud(tr("There is no text on the clipboard"), true);
                        else
                            self->copyData(output, QStringLiteral("text/plain"), true);
                    });
    return done;
}

Outcome Backend::pickColor() {
    Outcome done;
    done.close = true;
    if (!m_platform)
        return done;
    QPointer<Backend> self(this);
    // Asked for once Omago is off the screen, or it would be in the picture.
    m_release([self] {
        if (!self)
            return;
        self->m_platform->later(250, [self] {
            if (!self)
                return;
            self->m_platform->run("hyprpicker", {"--format=hex", "--no-fancy", "--quiet"}, QByteArray(),
                                  [self](int code, const QByteArray &output, const QByteArray &) {
                                      if (!self)
                                          return;
                                      if (code < 0) {
                                          self->hud(tr("%1 could not be started").arg("hyprpicker"), true);
                                          return;
                                      }
                                      // Escape in hyprpicker picks nothing.
                                      static const QRegularExpression hex("#[0-9A-Fa-f]{6}");
                                      const QRegularExpressionMatch found = hex.match(QString::fromUtf8(output));
                                      if (found.hasMatch())
                                          emit self->reopen(found.captured(0).toLower());
                                  });
        });
    });
    return done;
}

void Backend::copyFromImage(const ClipboardHistory::Entry &entry, bool qr) {
    // A picture of the history's own, or a copied image file.
    const QString path = entry.type == "image" ? entry.path : ClipboardHistory::filePaths(entry.text).value(0);
    if (path.isEmpty() || (entry.type == "image" && !(m_sources.clipboard && m_sources.clipboard->owns(path)))
        || !QFileInfo(path).isFile()) {
        hud(tr("The image is missing"), true);
        return;
    }
    const QString program = qr ? QStringLiteral("zbarimg") : QStringLiteral("tesseract");
    const QStringList arguments = qr ? QStringList{"--raw", "-q", path} : QStringList{path, "stdout"};
    QPointer<Backend> self(this);
    m_platform->run(program, arguments, QByteArray(), [self, program, qr](int code, const QByteArray &output, const QByteArray &) {
        if (!self)
            return;
        if (code < 0) {
            self->hud(tr("%1 could not be started").arg(program), true);
            return;
        }
        const QString text = QString::fromUtf8(output).trimmed();
        if (text.isEmpty()) {
            self->hud(qr ? tr("No QR code found") : tr("No text found in the image"), true);
            return;
        }
        self->copy(text);
        self->hud(tr("Copied to Clipboard"));
    });
}

bool Backend::openLink(const ClipboardHistory::Entry &entry, QString *error) {
    const QStringList files = ClipboardHistory::filePaths(entry.text);
    if (files.isEmpty())
        return openPrivately(entry.text.trimmed(), error);
    // A copied file's path is the one piece of the clipboard that reaches
    // another program's arguments: opening a file names it to its app
    // whatever Omago does. It has to be there first.
    if (!QFileInfo::exists(files.first())) {
        if (error)
            *error = tr("%1 no longer exists").arg(files.first());
        return false;
    }
    if (!start({"xdg-open", files.first()})) {
        if (error)
            *error = tr("%1 could not be started").arg("xdg-open");
        return false;
    }
    return true;
}

void Backend::hud(const QString &message, bool failure, bool printed) {
    const auto osd = [failure](const QString &text) {
        const QJsonObject osd{{"icon", failure ? QStringLiteral(u"\uf071") : QStringLiteral(u"\uf00c")},
                              {"message", text},
                              {"duration", failure ? 2500 : 1500}};
        return QString::fromUtf8(QJsonDocument(osd).toJson(QJsonDocument::Compact));
    };
    if (m_platform->shell({"osd", "show", osd(message)}))
        return;
    const QString said = !printed ? message : failure ? tr("The script failed") : tr("The script finished");
    start({"omarchy-shell", "osd", "show", osd(said)});
}

bool Backend::openPrivately(const QString &url, QString *error) {
    const QString page = redirectPage(url, error);
    if (page.isEmpty())
        return false;
    if (!start({"omarchy-launch-browser", page})) {
        if (error)
            *error = tr("omarchy-launch-browser could not be started");
        QFile::remove(QUrl(page).toLocalFile());
        return false;
    }
    return true;
}

QString Backend::redirectPage(const QString &url, QString *error) {
    // The page lives where only the user can read it, and goes after a minute.
    const QString folder = m_runtime + "/omago";
    if (!Private::makeDirectory(m_runtime, folder, error))
        return QString();
    const QString path = folder + "/open-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".html";
    if (!Private::makeFile(path, error))
        return QString();
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    const QString script = QString::fromUtf8(QJsonDocument(QJsonArray{url}).toJson(QJsonDocument::Compact));
    const QByteArray page = ("<!doctype html><meta charset=\"utf-8\"><meta name=\"referrer\" content=\"no-referrer\">"
                             "<meta http-equiv=\"refresh\" content=\"0;url=" + htmlEscaped(url) + "\">"
                             "<script>location.replace(" + script.mid(1, script.size() - 2) + ")</script>\n").toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(page) != page.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return QString();
    }
    Private::tighten(path);
    if (m_platform)
        m_platform->later(redirectLifetimeMs, [path] { QFile::remove(path); });
    return QUrl::fromLocalFile(path).toString();
}

bool Backend::showInFileManager(const QString &path) {
    // Through the file manager's D-Bus interface, which selects the file.
    const QString uri = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded).replace(",", "%2C");
    return start({"dbus-send", "--session", "--type=method_call", "--dest=org.freedesktop.FileManager1",
                  "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1.ShowItems", "array:string:" + uri, "string:"});
}

RootSearch::Candidate Backend::scriptCandidate(const Scripts::Command &command) const {
    RootSearch::Candidate c = Scripts::candidate(command);
    if (command.mode == "inline") {
        const InlineLine line = m_inline.value(command.path);
        if (!line.text.isEmpty())
            c.subtitle = line.text;
    }
    return c;
}

Outcome Backend::scriptAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                              const QHash<QString, QString> &arguments, bool confirmed) {
    const Scripts::Command *found = m_sources.scripts ? m_sources.scripts->command(c.target) : nullptr;
    if (!found)
        return failure(tr("The script %1 is gone").arg(c.title));
    const Scripts::Command command = *found;
    Outcome done;
    done.close = true;
    if (action == "edit-script") {
        if (!start({"omarchy-launch-editor", command.path}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
        return done;
    }
    if (action == "show-in-file-manager") {
        if (!showInFileManager(command.path))
            return failure(tr("The file manager could not be opened"));
        return done;
    }
    if (action != "open")
        return failure(tr("Unknown action %1").arg(action));

    const Scripts::Run run = Scripts::prepare(command, arguments);
    if (!run.error.isEmpty())
        return failure(run.error);
    if (command.needsConfirmation && !confirmed) {
        Outcome ask;
        ask.confirm = RootSearch::Confirmation{tr("Run %1?").arg(command.title), tr("Are you sure you want to run this script?"),
                                               tr("Run"), false};
        return ask;
    }
    if (m_sources.frecency)
        m_sources.frecency->recordVisit(c.id, query, m_clock());

    // A filter's rows, in a view of its own that asks it with each query.
    if (command.output == "items") {
        View view;
        view.kind = QStringLiteral("script-filter");
        view.title = command.title;
        view.commandId = command.path;
        view.placeholder = command.placeholder;
        Outcome push;
        push.push = view;
        return push;
    }
    // Its output, as it comes, in a view of its own.
    if (command.mode == "fullOutput" || command.output == "text") {
        startOutput(command, run);
        View view;
        view.kind = QStringLiteral("script-output");
        view.title = command.title;
        view.commandId = OutputPrefix + command.path;
        Outcome push;
        push.push = view;
        return push;
    }
    if (command.mode == "silent") {
        runScript(command, run, true);
        return done;
    }
    runScript(command, run, false);
    Outcome running;
    running.toast = Toast{false, tr("Running %1…").arg(command.title), {}, {}};
    return running;
}

void Backend::runScript(const Scripts::Command &command, const Scripts::Run &run, bool silent) {
    const QStringList line = Scripts::commandLine(command, run.arguments);
    QPointer<Backend> self(this);
    m_platform->run(line.first(), line.mid(1), run.input,
                    [self, command, silent](int code, const QByteArray &output, const QByteArray &errors) {
                        if (!self)
                            return;
                        const Scripts::Result result = Scripts::outcome(command, code, QString::fromUtf8(output + errors));
                        if (silent) {
                            self->hud(result.title, result.failure, true);
                            return;
                        }
                        Toast toast;
                        toast.failure = result.failure;
                        toast.title = result.title;
                        toast.printed = true;
                        if (result.failure)
                            toast.actions << Toast::Action{"copy-error", tr("Copy Error Message"), tr("Copied to Clipboard"), {},
                                                           result.title};
                        emit self->notify(toast);
                    });
}

void Backend::startOutput(const Scripts::Command &command, const Scripts::Run &run) {
    beginOutput(OutputRun{command.path, QString(), run, 0, false, 0, 0}, Scripts::commandLine(command, run.arguments),
                run.input);
}

void Backend::beginOutput(OutputRun next, const QStringList &line, const QByteArray &input) {
    stopOutput();
    m_output.clear();
    const int generation = m_outputRun.generation + 1;
    next.running = true;
    next.generation = generation;
    m_outputRun = next;
    QPointer<Backend> self(this);
    const int job = m_platform->stream(
        line.first(), line.mid(1), input,
        [self, generation](const QByteArray &data) {
            if (self && self->m_outputRun.generation == generation)
                self->m_output.append(data);
        },
        [self, generation](int code) {
            if (!self || self->m_outputRun.generation != generation)
                return;
            self->m_outputRun.running = false;
            self->m_outputRun.exitCode = code;
            emit self->outputChanged();
            emit self->changed();
        });
    if (m_outputRun.generation == generation)
        m_outputRun.job = job;
    emit outputChanged();
}

void Backend::stopOutput() {
    if (m_outputRun.running)
        m_platform->stop(m_outputRun.job);
}

QString Backend::outputStatus() const {
    if (m_outputRun.path.isEmpty() && m_outputRun.shell.isEmpty())
        return QString();
    if (m_outputRun.running)
        return tr("Running…");
    if (m_outputRun.exitCode == 0)
        return tr("Finished");
    if (m_outputRun.exitCode < 0)
        return tr("Could not be started");
    return tr("Failed with exit code %1").arg(m_outputRun.exitCode);
}

QString Backend::outputId() const { return OutputPrefix + (m_outputRun.shell.isEmpty() ? m_outputRun.path : "shell"); }

std::optional<RootSearch::Candidate> Backend::outputCandidate() const {
    if (!m_outputRun.shell.isEmpty()) {
        RootSearch::Candidate c;
        c.id = outputId();
        c.kind = QStringLiteral("script-output");
        c.title = m_outputRun.shell;
        c.subtitle = outputStatus();
        c.glyph = QStringLiteral(u"\uf120");
        return c;
    }
    const Scripts::Command *command = m_sources.scripts ? m_sources.scripts->command(m_outputRun.path) : nullptr;
    if (!command)
        return std::nullopt;
    RootSearch::Candidate c;
    c.id = outputId();
    c.kind = QStringLiteral("script-output");
    c.title = command->title;
    c.subtitle = outputStatus();
    c.target = command->path;
    c.glyph = Scripts::glyphFor(command->icon);
    return c;
}

Outcome Backend::outputAction(const QString &action) {
    const Scripts::Command *command = m_sources.scripts ? m_sources.scripts->command(m_outputRun.path) : nullptr;
    if (!command && m_outputRun.shell.isEmpty())
        return failure(tr("The script is gone"));
    Outcome done;
    done.close = true;
    if (action == "copy-output" || action == "paste-output") {
        const QString text = m_output.text();
        if (text.isEmpty())
            return failure(tr("There is no output yet"));
        if (action == "copy-output") {
            copy(text);
            done.hud = tr("Copied to Clipboard");
        } else {
            paste(text);
        }
        return done;
    }
    if (action == "run-again") {
        QString error;
        if (!command) {
            if (!startShell(m_outputRun.shell, &error))
                return failure(error);
            return Outcome();
        }
        startOutput(*command, m_outputRun.run);
        return Outcome();
    }
    if (action == "stop") {
        stopOutput();
        return Outcome();
    }
    if (action == "edit-script" && command) {
        if (!start({"omarchy-launch-editor", command->path}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}

void Backend::setShown(bool shown) {
    m_shown = shown;
    m_inlineTimer.stop();
    // An old index is built again in the background, never on a timer.
    if (shown && m_sources.files)
        m_sources.files->refreshIfOlder(FileIndex::staleMs);
    if (!shown || !m_sources.scripts)
        return;
    // Only while there is an inline script to ask.
    const QList<Scripts::Command> &commands = m_sources.scripts->commands();
    if (std::none_of(commands.begin(), commands.end(), [](const Scripts::Command &c) { return c.mode == "inline"; }))
        return;
    refreshInline();
    m_inlineTimer.start();
}

void Backend::refreshInline() {
    if (!m_sources.scripts)
        return;
    const qint64 now = m_clock();
    for (const Scripts::Command &command : m_sources.scripts->commands()) {
        if (command.mode != "inline")
            continue;
        InlineLine &line = m_inline[command.path];
        if (line.running || (line.at > 0 && now - line.at < qint64(command.refreshSeconds) * 1000))
            continue;
        line.running = true;
        const QStringList program = Scripts::commandLine(command, {});
        QPointer<Backend> self(this);
        m_platform->run(program.first(), program.mid(1), QByteArray(),
                        [self, command](int code, const QByteArray &output, const QByteArray &errors) {
                            if (!self)
                                return;
                            const Scripts::Result result =
                                Scripts::outcome(command, code, QString::fromUtf8(output + errors));
                            InlineLine &line = self->m_inline[command.path];
                            line = InlineLine{result.title, result.failure, self->m_clock(), false};
                            // The row shows it where it is listed.
                            const auto at = self->m_byId.constFind(Scripts::Prefix + command.path);
                            if (at != self->m_byId.constEnd()) {
                                self->m_candidates[*at] = self->scriptCandidate(command);
                                emit self->changed();
                            }
                        });
    }
}

void Backend::filter(const QString &path, const QString &query) {
    const bool first = path != m_filter.path;
    if (!first && query == m_filter.query)
        return;
    // A run for an older query is let go of before it is stopped, so how
    // it ends is not taken for an answer.
    const int generation = ++m_filter.generation;
    if (m_filter.running)
        m_platform->stop(m_filter.job);
    if (first)
        m_filter = FilterRun{path, QString(), 0, false, generation, QByteArray(), Scripts::Items()};
    m_filter.query = query;
    m_filter.running = false;
    // The view opens on the script's first rows at once; later queries
    // wait for typing to pause.
    if (first) {
        startFilter(generation);
        return;
    }
    QPointer<Backend> self(this);
    m_platform->later(FilterDebounceMs, [self, generation] {
        if (self && self->m_filter.generation == generation)
            self->startFilter(generation);
    });
}

void Backend::startFilter(int generation) {
    const Scripts::Command *found = m_sources.scripts ? m_sources.scripts->command(m_filter.path) : nullptr;
    if (!found)
        return;
    const Scripts::Command command = *found;
    const QStringList line = Scripts::commandLine(command, {});
    m_filter.output.clear();
    m_filter.running = true;
    emit outputChanged();
    QPointer<Backend> self(this);
    // The query goes on its standard input, never into its arguments.
    const int job = m_platform->stream(
        line.first(), line.mid(1), m_filter.query.toUtf8(),
        [self, generation](const QByteArray &data) {
            if (!self || self->m_filter.generation != generation)
                return;
            self->m_filter.output += data;
            if (self->m_filter.output.size() > Scripts::MaxBytes)
                self->m_platform->stop(self->m_filter.job);
        },
        [self, generation, command](int code) {
            if (!self || self->m_filter.generation != generation)
                return;
            FilterRun &run = self->m_filter;
            run.running = false;
            if (code == 0 && run.output.size() <= Scripts::MaxBytes) {
                run.items = Scripts::parseItems(run.output, QFileInfo(command.path).absolutePath());
            } else {
                run.items = Scripts::Items();
                const QString last = Scripts::lastLine(QString::fromUtf8(run.output));
                run.items.error = code < 0 ? tr("%1 could not be started").arg(command.title)
                                  : run.output.size() > Scripts::MaxBytes ? tr("The script printed more than 2 MB")
                                  : !last.isEmpty() ? last
                                                    : tr("%1 failed (exit %2)").arg(command.title).arg(code);
            }
            run.output.clear();
            emit self->outputChanged();
            emit self->changed();
        });
    if (m_filter.generation == generation)
        m_filter.job = job;
}

void Backend::stopFilter() {
    const FilterRun stopped = m_filter;
    m_filter = FilterRun{QString(), QString(), 0, false, m_filter.generation + 1, QByteArray(), Scripts::Items()};
    if (stopped.running)
        m_platform->stop(stopped.job);
    emit outputChanged();
}

std::optional<RootSearch::Candidate> Backend::itemCandidate(const QString &id) const {
    const Scripts::Command *command = m_sources.scripts ? m_sources.scripts->command(m_filter.path) : nullptr;
    if (!command)
        return std::nullopt;
    const QString key = id.mid(Scripts::ItemPrefix.size());
    if (key == "error") {
        if (m_filter.items.error.isEmpty())
            return std::nullopt;
        RootSearch::Candidate c;
        c.id = id;
        c.kind = QStringLiteral("script-item");
        c.title = tr("The script failed");
        c.subtitle = m_filter.items.error;
        c.glyph = QStringLiteral(u"\uf071");
        c.target = command->path;
        c.copy = m_filter.items.error;
        return c;
    }
    bool number = false;
    const int index = key.toInt(&number);
    if (!number || index < 0 || index >= m_filter.items.items.size())
        return std::nullopt;
    return Scripts::itemCandidate(m_filter.items.items[index], index, *command);
}

QList<RootSearch::Action> Backend::itemActions(const RootSearch::Candidate &c) const {
    const QString app = RootSearch::appName(appEntries(), m_activeClass);
    QList<RootSearch::Action> list;
    if (!c.url.isEmpty())
        list << RootSearch::Action{"open-url", tr("Open in Browser"), "", "primary", QStringLiteral(u"\uf0ac")};
    else if (!c.payload.isEmpty())
        list << RootSearch::Action{"run-item", tr("Run Script"), "", "primary", QStringLiteral(u"\uf04b")};
    list << RootSearch::Action{"copy-text", tr("Copy to Clipboard"), "", "primary", QStringLiteral(u"\uf0c5")};
    list << RootSearch::Action{"paste-text", app.isEmpty() ? tr("Paste to Active App") : tr("Paste to %1").arg(app), "",
                               "primary", QStringLiteral(u"\uf0ea")};
    const QStringList keys{QStringLiteral("↵"), QStringLiteral("Ctrl ↵"), QStringLiteral("Ctrl Shift ↵")};
    for (int i = 0; i < list.size() && i < keys.size(); ++i)
        list[i].shortcut = keys[i];
    list << RootSearch::Action{"edit-script", tr("Edit Script"), "", "configure", QStringLiteral(u"\uf044")};
    return list;
}

Outcome Backend::itemAction(const RootSearch::Candidate &c, const QString &action) {
    const Scripts::Command *found = m_sources.scripts ? m_sources.scripts->command(c.target) : nullptr;
    if (!found)
        return failure(tr("The script is gone"));
    const Scripts::Command command = *found;
    Outcome done;
    done.close = true;
    if (action == "open-url") {
        QString error;
        if (c.url.isEmpty() || !openPrivately(c.url, &error))
            return failure(error.isEmpty() ? tr("There is nothing to open") : error);
        return done;
    }
    if (action == "run-item") {
        if (c.payload.isEmpty())
            return failure(tr("There is nothing to run"));
        // The row's arg is the script's own argument, $1.
        Scripts::Run run;
        run.arguments << c.payload;
        runScript(command, run, true);
        return done;
    }
    if (action == "copy-text") {
        copy(c.copy);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "paste-text") {
        paste(c.copy);
        return done;
    }
    if (action == "edit-script") {
        if (!start({"omarchy-launch-editor", command.path}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}

void Backend::setProgramPath(const QString &path) {
    m_programPath = path;
    m_executables.reset();
}

QString Backend::shellFile(const QString &command, bool terminal, QString *error) {
    // Where only the user can read it; bash removes it as it starts, and
    // Omago after a minute if bash never came.
    const QString folder = m_runtime + "/omago";
    if (!Private::makeDirectory(m_runtime, folder, error))
        return QString();
    const QString path = folder + "/shell-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".sh";
    if (!Private::makeFile(path, error))
        return QString();
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    const QByteArray script = terminal ? Shell::terminalScript(path, command) : Shell::backgroundScript(path, command);
    if (!file.open(QIODevice::WriteOnly) || file.write(script) != script.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        QFile::remove(path);
        return QString();
    }
    Private::tighten(path);
    if (m_platform)
        m_platform->later(redirectLifetimeMs, [path] { QFile::remove(path); });
    return path;
}

bool Backend::startShell(const QString &command, QString *error) {
    const QString file = shellFile(command, false, error);
    if (file.isEmpty())
        return false;
    beginOutput(OutputRun{QString(), command, {}, 0, false, 0, 0}, Shell::backgroundLine(file), QByteArray());
    return true;
}

Outcome Backend::shellAction(const RootSearch::Candidate &c, const QString &action) {
    const QString command = c.target;
    if (command.isEmpty())
        return failure(tr("Type a command after >"));
    Outcome done;
    done.close = true;
    if (action == "complete") {
        Outcome completed;
        completed.query = Shell::Prefix + " " + (c.payload.isEmpty() ? command : c.payload) + " ";
        return completed;
    }
    if (action == "copy-command") {
        copy(command);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    // What ran comes back with ↑ in an empty search.
    if ((action == "run-terminal" || action == "run-background") && m_sources.frecency)
        m_sources.frecency->recordVisit(Shell::RunId, Shell::Prefix + " " + command, m_clock());
    QString error;
    if (action == "run-terminal") {
        const QString file = shellFile(command, true, &error);
        if (file.isEmpty())
            return failure(error);
        if (!start(Shell::terminalLine(file, QDir::homePath()))) {
            QFile::remove(file);
            return failure(tr("%1 could not be started").arg("omarchy-launch-terminal"));
        }
        return done;
    }
    if (action == "run-background") {
        if (!startShell(command, &error))
            return failure(error);
        View view;
        view.kind = QStringLiteral("script-output");
        view.title = command;
        view.commandId = outputId();
        Outcome push;
        push.push = view;
        return push;
    }
    return failure(tr("Unknown action %1").arg(action));
}

void Backend::setPick(const Pick::Request &request) {
    m_pick.emplace(request, QDir::homePath());
    emit changed();
}

void Backend::clearPick() {
    if (!m_pick)
        return;
    m_pick.reset();
    emit changed();
}

Outcome Backend::pickAction(const RootSearch::Candidate &c, const QString &action) {
    if (action == "pick-mark") {
        if (m_pick->toggle(c.id))
            emit changed();
        return {};
    }
    if (action != "pick" && action != "open")
        return failure(tr("Unknown action %1").arg(action));
    // Said before the view closes, which ends the pick unpicked.
    emit picked(m_pick->picked(c.id));
    Outcome done;
    done.close = true;
    return done;
}

namespace {

// How many characters a caret steps over to cross `text`: one per grapheme,
// as an editor's Left key moves.
int graphemes(const QString &text) {
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    int count = 0;
    while (finder.toNextBoundary() > 0)
        ++count;
    return count;
}

// A {cursor} further back than this isn't walked to, key by key.
constexpr int MaxCursorSteps = 2000;

} // namespace

Placeholders::Env Backend::placeholderEnv(const QString &selection) const {
    Placeholders::Env env;
    env.now = QDateTime::fromMSecsSinceEpoch(m_clock());
    env.locale = QLocale();
    env.selection = selection;
    // The texts in Clipboard History, newest first: {clipboard offset=n}.
    QList<ClipboardHistory::Entry> texts;
    if (m_sources.clipboard)
        for (const ClipboardHistory::Entry &entry : m_sources.clipboard->entries())
            if (entry.type == "text")
                texts << entry;
    std::stable_sort(texts.begin(), texts.end(), [](const ClipboardHistory::Entry &a, const ClipboardHistory::Entry &b) {
        return a.updatedAt > b.updatedAt;
    });
    QStringList copies;
    for (const ClipboardHistory::Entry &entry : texts)
        copies << entry.text;
    env.clipboard = [copies](int offset) { return copies.value(offset); };
    if (m_sources.snippets)
        env.snippet = m_sources.snippets->lookup();
    return env;
}

void Backend::withSelection(const QString &text, std::function<void(const QString &selection)> then) {
    const Placeholders::SnippetLookup lookup = m_sources.snippets ? m_sources.snippets->lookup() : Placeholders::SnippetLookup();
    if (!m_platform || !Placeholders::uses(text, QStringLiteral("selection"), lookup)) {
        then(QString());
        return;
    }
    m_platform->run("wl-paste", {"--primary", "--no-newline"}, QByteArray(),
                    [then](int code, const QByteArray &output, const QByteArray &) {
                        then(code == 0 ? QString::fromUtf8(output) : QString());
                    });
}

Outcome Backend::snippetAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                               const QHash<QString, QString> &arguments) {
    const Snippets::Snippet *found = m_sources.snippets ? m_sources.snippets->snippet(c.target) : nullptr;
    if (!found)
        return failure(tr("The snippet %1 is gone").arg(c.title));
    const Snippets::Snippet snippet = *found;
    Outcome done;
    done.close = true;
    if (action == "edit-snippet") {
        // Written where it is chosen, in the window.
        View form = snippetForm(tr("Edit Snippet"), c.id, snippet.name);
        form.fields = {{QStringLiteral("keyword"), snippet.keyword}, {QStringLiteral("text"), snippet.text}};
        form.focus = QStringLiteral("text");
        Outcome edit;
        edit.push = form;
        return edit;
    }
    if (action == "open-in-editor") {
        if (!start({"omarchy-launch-editor", snippet.path}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
        return done;
    }
    if (action == "show-in-file-manager") {
        if (!showInFileManager(snippet.path))
            return failure(tr("The file manager could not be opened"));
        return done;
    }
    if (action == "delete-snippet") {
        QString error;
        if (!m_sources.snippets->remove(snippet.file, &error))
            return failure(tr("The snippet could not be deleted"), error);
        Outcome deleted;
        deleted.toast = Toast{false, tr("Snippet deleted"), {}, {}};
        return deleted;
    }
    if (action != "open" && action != "copy")
        return failure(tr("Unknown action %1").arg(action));
    // An argument left empty is reported before anything is read.
    const Placeholders::Expansion check = Placeholders::expand(snippet.text, arguments, placeholderEnv(), Placeholders::Use::Snippet);
    if (!check.error.isEmpty())
        return failure(check.error);
    if (m_sources.frecency)
        m_sources.frecency->recordVisit(c.id, query, m_clock());
    const bool paste = action == "open";
    QPointer<Backend> self(this);
    withSelection(snippet.text, [self, snippet, arguments, paste](const QString &selection) {
        if (!self)
            return;
        const Placeholders::Expansion e =
            Placeholders::expand(snippet.text, arguments, self->placeholderEnv(selection), Placeholders::Use::Snippet);
        const int left = e.cursor < 0 ? 0 : graphemes(e.text.mid(e.cursor));
        self->copyData(e.text.toUtf8(), QString(), paste, left <= MaxCursorSteps ? left : 0);
    });
    if (!paste)
        done.hud = tr("Copied to Clipboard");
    return done;
}

View Backend::snippetForm(const QString &title, const QString &id, const QString &name) const {
    View form;
    form.kind = QStringLiteral("snippet-form");
    form.title = title;
    form.commandId = id;
    form.value = name;
    form.fields = {{QStringLiteral("keyword"), QString()}, {QStringLiteral("text"), QString()}};
    return form;
}

Outcome Backend::createSnippet(const QHash<QString, QString> &arguments, bool fromSelection) {
    if (!m_sources.snippets)
        return failure(tr("Snippets can't be saved"));
    if (!fromSelection) {
        // Its name, keyword and text, written in the window.
        Outcome ask;
        ask.push = snippetForm(tr("Create Snippet"), QStringLiteral("builtin:create-snippet"),
                               arguments.value(QStringLiteral("name")).simplified());
        return ask;
    }
    const QString name = arguments.value(QStringLiteral("name")).simplified();
    if (name.isEmpty())
        return failure(tr("Fill in “%1” first").arg(tr("Name")));
    const QString keyword = arguments.value(QStringLiteral("keyword")).simplified();
    Outcome done;
    done.close = true;
    if (!m_platform)
        return failure(tr("Nothing is selected"));
    QPointer<Backend> self(this);
    m_platform->run("wl-paste", {"--primary", "--no-newline"}, QByteArray(),
                    [self, name, keyword](int code, const QByteArray &output, const QByteArray &) {
                        if (!self)
                            return;
                        const QString text = code == 0 ? QString::fromUtf8(output) : QString();
                        if (text.trimmed().isEmpty()) {
                            self->hud(tr("Nothing is selected"), true);
                            return;
                        }
                        QString error;
                        if (self->m_sources.snippets->create(name, text, &error, keyword).isEmpty())
                            self->hud(tr("The snippet could not be saved"), true);
                        else
                            self->hud(tr("Snippet saved"));
                    });
    return done;
}

Outcome Backend::saveSnippet(const QString &id, const QString &name, const QString &keyword, const QString &text) {
    if (!m_sources.snippets)
        return failure(tr("Snippets can't be saved"));
    if (name.simplified().isEmpty())
        return failure(tr("Fill in “%1” first").arg(tr("Name")));
    if (text.trimmed().isEmpty())
        return failure(tr("Fill in “%1” first").arg(tr("Snippet")));
    const bool created = id == "builtin:create-snippet";
    const QString file = created ? QString() : id.mid(Snippets::Prefix.size());
    if (!created && !id.startsWith(Snippets::Prefix))
        return failure(tr("Unknown action %1").arg(id));
    // A keyword finds one snippet, or typing it would be a guess.
    if (const Snippets::Snippet *other = m_sources.snippets->withKeyword(keyword, file))
        return failure(tr("%1 already has the keyword %2").arg(other->name, keyword.simplified()));
    QString error;
    QString saved = file;
    // One deleted while it was being edited is written anew.
    if (created || !m_sources.snippets->snippet(file))
        saved = m_sources.snippets->create(name, text, &error, keyword.simplified());
    else if (!m_sources.snippets->update(file, name, keyword.simplified(), text, &error))
        saved.clear();
    if (saved.isEmpty())
        return failure(tr("The snippet could not be saved"), error);
    Outcome done;
    done.back = true;
    done.select = Snippets::Prefix + saved;
    done.toast = Toast{false, tr("Snippet saved"), {}, {}};
    return done;
}

Outcome Backend::saveAsSnippet(const RootSearch::Candidate &c, const QString &name) {
    if (!m_sources.snippets || !m_sources.clipboard)
        return failure(tr("Snippets can't be saved"));
    const auto entry = m_sources.clipboard->entry(c.id.mid(RootSearch::ClipboardPrefix.size()));
    if (!entry || entry->type != "text")
        return failure(tr("Only text can be saved as a snippet"));
    if (name.trimmed().isEmpty()) {
        // Its name, asked in a field of its own.
        View input;
        input.kind = QStringLiteral("input");
        input.purpose = QStringLiteral("argument");
        input.commandId = c.id;
        input.argument = QStringLiteral("snippet-name");
        input.action = QStringLiteral("save-as-snippet");
        input.title = tr("Save as Snippet");
        input.placeholder = tr("Name");
        Outcome ask;
        ask.push = input;
        return ask;
    }
    // A long copy keeps its whole text in a file of its own.
    QString text = entry->text;
    if (!entry->path.isEmpty()) {
        QFile file(entry->path);
        if (file.open(QIODevice::ReadOnly))
            text = QString::fromUtf8(file.readAll());
    }
    QString error;
    if (m_sources.snippets->create(name, text, &error).isEmpty())
        return failure(tr("The snippet could not be saved"), error);
    Outcome done;
    done.close = true;
    done.hud = tr("Snippet saved");
    return done;
}

RootSearch::Candidate Backend::withIcon(RootSearch::Candidate c) const {
    if (c.icon.isEmpty() && m_sources.bookmarks)
        c.icon = m_sources.bookmarks->icon(c.url);
    return c;
}

QList<RootSearch::Candidate> Backend::fallbackRows(const QString &query) const {
    QList<RootSearch::Candidate> rows;
    if (!m_sources.quicklinks)
        return rows;
    const RootSearch::Context ctx = context();
    for (const Quicklinks::Link &link : m_sources.quicklinks->links()) {
        RootSearch::Candidate row = withIcon(Quicklinks::fallbackCandidate(link, query));
        // A link turned off is no fallback either.
        if (link.fallback && RootSearch::isEnabled(Quicklinks::candidate(link), ctx))
            rows << row;
    }
    return rows;
}

bool Backend::openTarget(const QString &target, const QString &how, bool userText, QString *error) {
    const QUrl url(target);
    const QString scheme = url.scheme().toLower();
    const bool web = scheme == "http" || scheme == "https";
    QString path = target.startsWith(QStringLiteral("~/")) ? QDir::homePath() + target.mid(1) : target;
    if (scheme == "file")
        path = url.toLocalFile();
    if (path.startsWith('/')) {
        // A file's path reaches its app's arguments whatever Omago does,
        // as a copied file's does; it has to be there first.
        if (!QFileInfo::exists(path)) {
            if (error)
                *error = tr("%1 no longer exists").arg(path);
            return false;
        }
        if (!start({"xdg-open", path})) {
            if (error)
                *error = tr("%1 could not be started").arg("xdg-open");
            return false;
        }
        return true;
    }
    if (!web) {
        // Another app's link (obsidian://, mailto:): handed over as it is,
        // or through the browser when it holds the user's text.
        if (userText)
            return openPrivately(target, error);
        if (!start({"xdg-open", target})) {
            if (error)
                *error = tr("%1 could not be started").arg("xdg-open");
            return false;
        }
        return true;
    }
    QString page = target;
    if (userText) {
        page = redirectPage(target, error);
        if (page.isEmpty())
            return false;
    }
    QStringList command;
    if (how == "private")
        command = {"omarchy-launch-browser", "--private", page};
    else if (how == "webapp")
        command = {"omarchy-launch-webapp", page};
    else if (how.isEmpty() || how == "browser")
        command = {"omarchy-launch-browser", page};
    else
        command = {"uwsm-app", "--", "gtk-launch", QString(how).remove(QRegularExpression(QStringLiteral("\\.desktop$"))), page};
    if (!start(command)) {
        if (error)
            *error = tr("%1 could not be started").arg(command.first());
        return false;
    }
    return true;
}

Outcome Backend::quicklinkAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                                 const QHash<QString, QString> &arguments) {
    Outcome done;
    done.close = true;
    auto howFor = [](const QString &action, const QString &own) {
        if (action == "open")
            return own;
        if (action == "open-private")
            return QStringLiteral("private");
        if (action == "open-webapp")
            return QStringLiteral("webapp");
        return QStringLiteral("browser");
    };
    const bool opening = action == "open" || action == "open-browser" || action == "open-private" || action == "open-webapp";

    // A URL typed into the search, or a bookmark: opened as it is, through
    // a private page, since it may hold what the user would keep to
    // themselves.
    if (c.kind == "url" || c.kind == "bookmark") {
        if (action == "copy") {
            copy(c.url);
            done.hud = tr("Copied to Clipboard");
            return done;
        }
        if (!opening)
            return failure(tr("Unknown action %1").arg(action));
        if (c.kind == "bookmark" && m_sources.frecency)
            m_sources.frecency->recordVisit(c.id, query, m_clock());
        QString error;
        if (!openTarget(c.url, howFor(action, QString()), true, &error))
            return failure(tr("The link could not be opened"), error);
        return done;
    }

    QuicklinkStore *store = m_sources.quicklinks;
    const auto found = store ? store->link(c.target) : std::nullopt;
    if (!found)
        return failure(tr("The quicklink %1 is gone").arg(c.title));
    const Quicklinks::Link link = *found;
    const QString quicklinkId = Quicklinks::Prefix + link.id;
    if (action == "edit-quicklinks") {
        if (link.fromConfig) {
            if (!start({"omarchy-launch-editor", m_sources.quicklinks->path().section('/', 0, -2) + "/config.toml"}))
                return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
            return done;
        }
        if (!store->materialize())
            return failure(tr("The quicklinks could not be saved"), store->problem());
        if (!start({"omarchy-launch-editor", store->path()}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
        return done;
    }
    if (action == "delete-quicklink" || action == "use-as-fallback" || action == "remove-fallback") {
        if (link.fromConfig)
            return failure(tr("%1 is set in config.toml").arg(link.name));
        const bool ok = action == "delete-quicklink" ? store->remove(link.id) : store->setFallback(link.id, action == "use-as-fallback");
        if (!ok)
            return failure(tr("The quicklinks could not be saved"), store->problem());
        Outcome toast;
        toast.toast = Toast{false,
                            action == "delete-quicklink"  ? tr("Quicklink deleted")
                            : action == "use-as-fallback" ? tr("Used as Fallback")
                                                          : tr("Removed from Fallbacks"),
                            {},
                            {}};
        return toast;
    }
    if (!opening && action != "copy")
        return failure(tr("Unknown action %1").arg(action));

    // A fallback fills the link's first argument with what was typed.
    QHash<QString, QString> values = arguments;
    if (c.kind == "fallback") {
        const QList<RootSearch::Argument> asked = Placeholders::arguments(link.link);
        if (!asked.isEmpty())
            values.insert(asked.first().name, query);
    }
    const Placeholders::Expansion check = Placeholders::expand(link.link, values, placeholderEnv(), Placeholders::Use::Link);
    if (!check.error.isEmpty())
        return failure(check.error);
    if (m_sources.frecency)
        m_sources.frecency->recordVisit(quicklinkId, c.kind == "fallback" ? QString() : query, m_clock());
    const QString how = howFor(action, link.openWith);
    const bool copying = action == "copy";
    QPointer<Backend> self(this);
    withSelection(link.link, [self, link, values, how, copying](const QString &selection) {
        if (!self)
            return;
        const Placeholders::Expansion e = Placeholders::expand(link.link, values, self->placeholderEnv(selection), Placeholders::Use::Link);
        if (copying) {
            self->copy(e.text);
            return;
        }
        QString error;
        if (!self->openTarget(e.text, how, e.userText, &error))
            self->hud(tr("The link could not be opened"), true);
    });
    if (copying)
        done.hud = tr("Copied to Clipboard");
    return done;
}

Outcome Backend::createQuicklink(const QHash<QString, QString> &arguments) {
    if (!m_sources.quicklinks)
        return failure(tr("The quicklinks could not be saved"));
    Quicklinks::Link link;
    link.name = arguments.value(QStringLiteral("name")).simplified();
    link.link = arguments.value(QStringLiteral("link")).trimmed();
    const QString how = arguments.value(QStringLiteral("openWith"));
    link.openWith = how == "browser" ? QString() : how;
    if (link.name.isEmpty())
        return failure(tr("Fill in “%1” first").arg(tr("Name")));
    if (link.link.isEmpty())
        return failure(tr("Fill in “%1” first").arg(tr("Link")));
    // A bare host is a web link.
    if (!link.link.contains(QStringLiteral(":")) && !link.link.startsWith('/') && !link.link.startsWith('~'))
        link.link.prepend(QStringLiteral("https://"));
    if (!m_sources.quicklinks->add(link))
        return failure(tr("The quicklinks could not be saved"), m_sources.quicklinks->problem());
    Outcome done;
    done.close = true;
    done.hud = tr("Quicklink saved");
    return done;
}

// Files: the index's hits, recent files, a folder typed as a path, and
// what can be done with them.

const QString Backend::OpenWithPrefix = QStringLiteral("open-with:");

QString Backend::fileHome() const { return m_sources.files ? m_sources.files->home() : QDir::homePath(); }

QStringList Backend::keptFiles() const {
    QSet<QString> ids;
    if (m_sources.commands) {
        const QHash<QString, RootSearch::Settings> commands = m_sources.commands->commands();
        for (auto it = commands.constBegin(); it != commands.constEnd(); ++it)
            if (it.key().startsWith(Files::Prefix) && (it->favoriteOrder || !it->alias.isEmpty()))
                ids << it.key();
    }
    for (const QString &id : m_config.aliases)
        if (id.startsWith(Files::Prefix))
            ids << id;
    QStringList sorted(ids.cbegin(), ids.cend());
    sorted.sort();
    return sorted;
}

QHash<QString, double> Backend::fileBoosts() const {
    // What was opened from Omago ranks higher, by how much and how lately.
    QHash<QString, double> boosts;
    if (!m_sources.frecency)
        return boosts;
    const QString home = fileHome() + '/';
    const double now = double(m_clock()) / 1000;
    const QHash<QString, Frecency::Entry> items = m_sources.frecency->items();
    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        QString path;
        if (it.key().startsWith(Files::Prefix))
            path = it.key().mid(Files::Prefix.size());
        else if (it.key().startsWith(Files::ProjectPrefix))
            path = it.key().mid(Files::ProjectPrefix.size());
        if (!path.startsWith(home))
            continue;
        const double score = Frecency::score(it->anchor, now);
        if (score > 1)
            boosts.insert(path.mid(home.size()), std::min(8.0, 3 * std::log10(1 + score)));
    }
    return boosts;
}

void Backend::searchFiles(const View &view, const QString &query, const QString &filter) {
    const QString q = query.trimmed();
    std::optional<FileAsk> ask;
    if (m_sources.files && m_config.filesIndex) {
        if (view.kind == "root") {
            // From three letters, and not for a `>` command; a few more are
            // asked for than shown, for the projects and files gone since.
            if (m_config.filesInRoot && q.size() >= RootFilesFrom && (!m_config.rootFilter || filter == "all")
                && !Shell::command(query))
                ask = FileAsk{q, QStringLiteral("all"), RootFiles + 3};
        } else if (view.kind == "files" && !q.isEmpty() && !Files::browse(q, fileHome())) {
            ask = FileAsk{q, filter, ViewFiles};
        }
    }
    if (!ask) {
        m_fileAsk.reset();
        m_fileHits.clear();
        return;
    }
    if (m_fileAsk && m_fileAsk->query == ask->query && m_fileAsk->filter == ask->filter && m_fileAsk->limit == ask->limit)
        return;
    // The hits for the text before stay until the new ones are in.
    m_fileAsk = ask;
    m_sources.files->search(ask->query, ask->filter, ask->limit, fileBoosts());
}

QString Backend::filesStatus() const {
    if (!m_sources.files || !m_config.filesIndex)
        return QStringLiteral("off");
    if (!m_sources.files->snapshot())
        return QStringLiteral("indexing");
    return QStringLiteral("ready");
}

QList<RootSearch::Candidate> Backend::recentFiles(const QString &filter) const {
    // What GTK apps opened lately and what was opened from Omago, newest
    // first, as long as it is there.
    QHash<QString, qint64> when;
    if (m_sources.files)
        for (const Files::Recent &recent : m_sources.files->recent())
            when[recent.path] = std::max(when.value(recent.path), recent.visited);
    if (m_sources.frecency) {
        const QHash<QString, Frecency::Entry> items = m_sources.frecency->items();
        for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
            if (!it.key().startsWith(Files::Prefix))
                continue;
            const QString path = it.key().mid(Files::Prefix.size());
            when[path] = std::max(when.value(path), it->openedAt);
        }
    }
    QList<QPair<qint64, QString>> order;
    for (auto it = when.constBegin(); it != when.constEnd(); ++it)
        order << qMakePair(it.value(), it.key());
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    const QString home = fileHome();
    const qint64 now = m_clock();
    QList<RootSearch::Candidate> rows;
    for (const auto &[at, path] : std::as_const(order)) {
        if (rows.size() >= RecentFiles)
            break;
        const QFileInfo info(path);
        if (!info.isAbsolute() || !info.exists() || !Files::matches(filter, info.fileName(), info.isDir()))
            continue;
        RootSearch::Candidate c = Files::candidate(path, info.isDir(), home);
        c.typeLabel = RootSearch::relativeTime(at, now);
        rows << c;
    }
    return rows;
}

QList<RootSearch::Section> Backend::fileSections(const QString &query, const QString &filter,
                                                 const RootSearch::Context &ctx) const {
    const QString q = query.trimmed();
    const QString home = fileHome();
    RootSearch::Section section;
    if (q.isEmpty()) {
        section.id = QStringLiteral("recent");
        section.title = tr("Recent Files");
        section.rows = recentFiles(filter);
    } else if (const auto browse = Files::browse(q, home)) {
        // A path typed in lists that folder, Omago's index or not.
        section.id = QStringLiteral("folder");
        section.title = Files::shortPath(browse->folder, home);
        section.rows = Files::browseRows(*browse, filter, home, 2 * ViewFiles);
        const qint64 now = m_clock();
        for (RootSearch::Candidate &c : section.rows) {
            // A git repository is a project here too.
            if (c.kind == "folder" && QFileInfo::exists(c.target + "/.git"))
                c = Files::projectCandidate(c.target, home);
            // The folder is the section's title already.
            c.subtitle.clear();
            c.typeLabel = RootSearch::relativeTime(QFileInfo(c.target).lastModified().toMSecsSinceEpoch(), now);
        }
    } else {
        section.id = QStringLiteral("files");
        if (m_fileAsk && m_fileAsk->limit == ViewFiles) {
            const qint64 now = m_clock();
            for (const Files::Hit &hit : m_fileHits) {
                if (!QFileInfo::exists(hit.path))
                    continue;
                RootSearch::Candidate c =
                    hit.project ? Files::projectCandidate(hit.path, home) : Files::candidate(hit.path, hit.folder, home);
                c.typeLabel = RootSearch::relativeTime(hit.modified * 1000, now);
                section.rows << c;
            }
        }
    }
    for (RootSearch::Candidate &c : section.rows)
        c = RootSearch::decorate(c, ctx);
    if (section.rows.isEmpty())
        return {};
    return {section};
}

std::optional<RootSearch::Candidate> Backend::fileCandidate(const QString &id) const {
    const bool project = id.startsWith(Files::ProjectPrefix);
    const QString path = id.mid(project ? Files::ProjectPrefix.size() : Files::Prefix.size());
    const QFileInfo info(path);
    if (!info.isAbsolute() || !info.exists() || (project && !info.isDir()))
        return std::nullopt;
    const QString home = fileHome();
    return RootSearch::decorate(project ? Files::projectCandidate(path, home) : Files::candidate(path, info.isDir(), home),
                                context());
}

Outcome Backend::fileAction(const RootSearch::Candidate &c, const QString &action, const QString &query) {
    const QString path = c.target;
    const bool folder = c.kind != "file";
    auto visit = [&] {
        if (m_sources.frecency)
            m_sources.frecency->recordVisit(c.id, query, m_clock());
    };
    auto started = [&](const QStringList &command) {
        if (start(command)) {
            visit();
            Outcome done;
            done.close = true;
            return done;
        }
        return failure(tr("%1 could not be started").arg(command.first()));
    };
    if (action == "open")
        return started(c.kind == "project" ? QStringList{"omarchy-launch-editor", path} : QStringList{"xdg-open", path});
    if (action == "open-in-editor")
        return started({"omarchy-launch-editor", path});
    if (action == "open-folder")
        return started({"xdg-open", path});
    if (action == "open-terminal")
        return started({"omarchy-launch-terminal", "--dir=" + (folder ? path : QFileInfo(path).absolutePath())});
    if (action == "share")
        return started({"omarchy-menu-share", folder ? QStringLiteral("folder") : QStringLiteral("file"), path});
    if (action == "show-in-file-manager") {
        if (!showInFileManager(path))
            return failure(tr("The file manager could not be opened"));
        Outcome done;
        done.close = true;
        return done;
    }
    if (action == "browse") {
        // The folder's entries, in a view of their own: Esc comes back.
        View view;
        view.kind = QStringLiteral("files");
        view.title = tr("Search Files");
        view.value = Files::shortPath(path, fileHome()) + '/';
        Outcome push;
        push.push = view;
        return push;
    }
    if (action == "open-with") {
        m_openWith = path;
        View view;
        view.kind = QStringLiteral("open-with");
        view.title = tr("Open “%1” With").arg(c.title);
        view.commandId = path;
        Outcome push;
        push.push = view;
        return push;
    }
    if (action == "copy-path" || action == "copy-name" || action == "copy-file") {
        if (action == "copy-file")
            // As file managers copy files: a list of their URIs.
            copyData(QUrl::fromLocalFile(path).toEncoded() + "\r\n", QStringLiteral("text/uri-list"), false);
        else
            copy(action == "copy-path" ? path : QFileInfo(path).fileName());
        Outcome done;
        done.close = true;
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "move-to-trash") {
        QString trashed;
        if (!QFile::moveToTrash(path, &trashed))
            return failure(tr("%1 could not be moved to the trash").arg(c.title));
        m_fileHits.removeIf([&path](const Files::Hit &hit) { return hit.path == path || hit.path.startsWith(path + '/'); });
        m_rebuild.start();
        QPointer<Backend> self(this);
        Toast message;
        message.title = tr("Moved to Trash");
        message.message = c.title;
        message.actions << Toast::Action{"undo", tr("Undo"), tr("Put Back"),
                                         [self, trashed, path] {
                                             // Back where it was, and out of the trash's list.
                                             const QFileInfo inTrash(trashed);
                                             if (!QDir().rename(trashed, path))
                                                 return;
                                             QFile::remove(QDir::cleanPath(inTrash.absolutePath() + "/../info/" + inTrash.fileName()
                                                                           + ".trashinfo"));
                                             if (self)
                                                 self->m_rebuild.start();
                                         },
                                         {}};
        emit changed();
        Outcome toast;
        toast.toast = message;
        return toast;
    }
    return failure(tr("Unknown action %1").arg(action));
}

QList<RootSearch::Section> Backend::openWithSections(const QString &query) const {
    if (m_openWith.isEmpty() || !m_sources.apps)
        return {};
    static const QMimeDatabase mimes;
    const QMimeType mime = mimes.mimeTypeForFile(m_openWith);
    const QString preferred = Apps::defaultFor(mime.name(), m_mimeapps.isNull() ? Apps::mimeappsFiles() : m_mimeapps.split(':'));
    QList<RootSearch::Candidate> recommended, others;
    for (const Apps::Entry &entry : m_sources.apps->entries()) {
        const bool opens = std::any_of(entry.mimeTypes.begin(), entry.mimeTypes.end(),
                                       [&mime](const QString &type) { return mime.inherits(type); });
        if (!opens && !Apps::takesFiles(entry))
            continue;
        const auto c = openWithCandidate(OpenWithPrefix + entry.id);
        if (!c)
            continue;
        if (entry.id == preferred)
            recommended.prepend(*c);
        else
            (opens ? recommended : others) << *c;
    }
    const QString q = query.trimmed();
    if (!q.isEmpty()) {
        // Searched as one list.
        QList<Ranker::Candidate> all;
        for (const RootSearch::Candidate &c : recommended + others)
            all << c;
        QHash<QString, RootSearch::Candidate> byId;
        for (const RootSearch::Candidate &c : recommended + others)
            byId.insert(c.id, c);
        RootSearch::Section results{QStringLiteral("results"), QString(), {}};
        for (const Ranker::Record &record : Ranker::rank(all, q))
            results.rows << byId.value(record.candidate->id);
        return results.rows.isEmpty() ? QList<RootSearch::Section>() : QList<RootSearch::Section>{results};
    }
    QList<RootSearch::Section> sections;
    if (!recommended.isEmpty())
        sections << RootSearch::Section{QStringLiteral("recommended"), tr("Recommended"), recommended};
    if (!others.isEmpty())
        sections << RootSearch::Section{QStringLiteral("other-apps"), tr("Other Apps"), others};
    return sections;
}

std::optional<RootSearch::Candidate> Backend::openWithCandidate(const QString &id) const {
    const Apps::Entry *entry = m_sources.apps ? m_sources.apps->entry(id.mid(OpenWithPrefix.size())) : nullptr;
    if (!entry || m_openWith.isEmpty())
        return std::nullopt;
    RootSearch::Candidate c = RootSearch::appCandidate(*entry);
    c.id = id;
    c.kind = QStringLiteral("open-with");
    c.subtitle = entry->genericName;
    c.target = m_openWith;
    c.when = RootSearch::When::Always;
    return c;
}

Outcome Backend::openWithAction(const RootSearch::Candidate &c, const QString &action) {
    if (action != "open")
        return failure(tr("Unknown action %1").arg(action));
    const Apps::Entry *entry = m_sources.apps ? m_sources.apps->entry(c.appId) : nullptr;
    if (!entry)
        return failure(tr("%1 is no longer installed").arg(c.title));
    if (!QFileInfo::exists(c.target))
        return failure(tr("%1 no longer exists").arg(c.target));
    if (!start(Apps::launchWith(*entry, c.target)))
        return failure(tr("%1 could not be started").arg(c.title));
    // The file was opened from Omago: it counts as recent.
    if (m_sources.frecency)
        m_sources.frecency->recordVisit(Files::Prefix + c.target, QString(), m_clock());
    Outcome done;
    done.close = true;
    return done;
}

bool Backend::onlyOpens(const RootSearch::Candidate &c) {
    // A script's view runs the script, so it isn't among these.
    return c.kind == "app" || c.kind == "app-action" || c.kind == "quicklink" || c.kind == "bookmark"
           || (c.kind == "builtin" && !c.view.isEmpty());
}
