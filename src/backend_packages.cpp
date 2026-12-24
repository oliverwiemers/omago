// Packages from Arch's repositories and the AUR, uninstalling an app, and
// the hosts in ~/.ssh/config. Installing and removing run in Omarchy's
// floating terminal, through Omarchy's own commands, where pacman can ask
// for the password and the user sees what it does.
#include "backend.h"

#include <QFileInfo>
#include <algorithm>
#include <QPointer>

#include "apps.h"
#include "platform.h"

const QString Backend::PackagePrefix = QStringLiteral("package:");
const QString Backend::AurPrefix = QStringLiteral("aur:");
const QString Backend::AurSearchId = QStringLiteral("aur-search");
const QString Backend::SshPrefix = QStringLiteral("ssh:");

namespace {

const QString PackageGlyph = QStringLiteral(u"\uf487");
const QString SshGlyph = QStringLiteral(u"\uf489");

} // namespace

void Backend::readPackages() {
    if (!m_platform)
        return;
    QPointer<Backend> self(this);
    m_platform->run("pacman", {"-Ss"}, QByteArray(), [self](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        self->m_packagesRead = true;
        self->m_packagesError = code == 0 ? QString()
                                : code == -1 ? tr("%1 could not be started").arg("pacman")
                                             : QString::fromUtf8(errors).trimmed().section('\n', -1);
        if (code == 0) {
            self->m_packages = Packages::readSync(output);
            self->m_packageAt.clear();
            self->m_packageRows.clear();
            for (int i = 0; i < self->m_packages.size(); ++i) {
                self->m_packageAt.insert(self->m_packages[i].name, i);
                self->m_packageRows << self->packageRow(self->m_packages[i]);
            }
            self->m_packageIndex.load(self->m_packageRows);
        }
        emit self->changed();
    });
}

RootSearch::Candidate Backend::packageRow(const Packages::Package &package) const {
    RootSearch::Candidate c;
    const bool aur = package.repository == "aur";
    c.id = (aur ? AurPrefix : PackagePrefix) + package.name;
    c.type = QStringLiteral("command");
    c.kind = aur ? QStringLiteral("aur-package") : QStringLiteral("package");
    c.title = package.name;
    c.subtitle = package.description;
    c.typeLabel = aur ? tr("AUR · %n votes", "", package.votes) : package.repository;
    c.checked = package.installed;
    c.glyph = PackageGlyph;
    return c;
}

std::optional<RootSearch::Candidate> Backend::packageCandidate(const QString &id, const QString &query) const {
    if (id == AurSearchId) {
        const QString q = query.trimmed();
        if (q.isEmpty())
            return std::nullopt;
        RootSearch::Candidate c;
        c.id = id;
        c.type = QStringLiteral("command");
        c.kind = QStringLiteral("aur-search");
        c.title = tr("Search the AUR for “%1”").arg(q);
        c.subtitle = QStringLiteral("aur.archlinux.org");
        c.glyph = QStringLiteral(u"\uf002");
        return c;
    }
    // "aur:" alone: how the AUR's search ended, when it found nothing.
    if (id == AurPrefix) {
        if (m_aurBusy || (m_aurError.isEmpty() && !m_aur.isEmpty()))
            return std::nullopt;
        RootSearch::Candidate c;
        c.id = id;
        c.type = QStringLiteral("command");
        c.kind = QStringLiteral("aur-status");
        c.title = m_aurError.isEmpty() ? tr("Nothing found in the AUR") : m_aurError;
        c.glyph = m_aurError.isEmpty() ? QStringLiteral(u"\uf05a") : QStringLiteral(u"\uf071");
        c.disabled = true;
        return c;
    }
    if (id.startsWith(AurPrefix)) {
        const QString name = id.mid(AurPrefix.size());
        for (const Packages::Package &package : m_aur)
            if (package.name == name)
                return packageRow(package);
        return std::nullopt;
    }
    const auto at = m_packageAt.constFind(id.mid(PackagePrefix.size()));
    return at == m_packageAt.constEnd() ? std::nullopt : std::optional(m_packageRows.value(*at));
}

QList<RootSearch::Section> Backend::packageSections(const QString &query, const RootSearch::Context &ctx) const {
    QList<RootSearch::Section> sections;
    const QString q = query.trimmed();
    // Thousands of them: only what a query of two letters or more finds,
    // through the index (one letter would rank nearly all of them, some
    // 90 ms a keystroke).
    if (q.isEmpty() || !m_packagesRead)
        return sections;
    if (q.size() < 2) {
        if (const auto aur = packageCandidate(AurSearchId, q))
            sections << RootSearch::Section{QStringLiteral("aur"), QString(), {*aur}};
        return sections;
    }
    // Among sixteen thousand, letters scattered through a description
    // match nearly anything: only whole-word and name matches count here.
    const QString sensitivity = QStringLiteral("high");
    QList<RootSearch::Candidate> found;
    QHash<QString, Flea::Hit> hits;
    if (RootSearch::Index::usable(q)) {
        hits = m_packageIndex.hits(q, sensitivity);
        // A description (Flea also reads it joined to the name, as a
        // keyword) counts only where the query lines up with its words.
        for (auto it = hits.begin(); it != hits.end();) {
            const bool named = it->title || it->alternate;
            const int described = std::max(it->subtitle.value_or(0), it->keyword.value_or(0));
            if (!named && described < Flea::Aligned - Flea::HitSpan)
                it = hits.erase(it);
            else
                ++it;
        }
        for (auto it = hits.constBegin(); it != hits.constEnd(); ++it)
            if (const auto at = m_packageAt.constFind(it.key().mid(PackagePrefix.size())); at != m_packageAt.constEnd())
                found << m_packageRows.value(*at);
    } else {
        found = m_packageRows;
    }
    Ranker::Options options;
    options.sensitivity = sensitivity;
    options.nowMs = ctx.nowMs;
    if (!hits.isEmpty())
        options.fleaHits = &hits;
    QList<Ranker::Candidate> base;
    base.reserve(found.size());
    for (const RootSearch::Candidate &candidate : std::as_const(found))
        base << static_cast<const Ranker::Candidate &>(candidate);
    QList<RootSearch::Candidate> rows;
    for (const Ranker::Record &record : Ranker::rank(base, q, options)) {
        if (rows.size() >= PackageRows)
            break;
        rows << found.at(record.candidate - base.constData());
    }
    if (!rows.isEmpty())
        sections << RootSearch::Section{QStringLiteral("packages"), QString(), rows};
    if (const auto aur = packageCandidate(AurSearchId, q))
        sections << RootSearch::Section{QStringLiteral("aur"), QString(), {*aur}};
    return sections;
}

QList<RootSearch::Section> Backend::aurSections(const View &view, const QString &query, const RootSearch::Context &ctx) const {
    QList<RootSearch::Section> sections;
    if (view.subject != m_aurQuery || m_aurBusy)
        return sections;
    if (const auto status = packageCandidate(AurPrefix, QString())) {
        sections << RootSearch::Section{QStringLiteral("aur"), QString(), {*status}};
        return sections;
    }
    QList<RootSearch::Candidate> rows;
    for (const Packages::Package &package : m_aur)
        rows << packageRow(package);
    if (query.trimmed().isEmpty()) {
        if (!rows.isEmpty())
            sections << RootSearch::Section{QStringLiteral("aur"), QString(), rows};
        return sections;
    }
    return RootSearch::kindSections(rows, QStringLiteral("aur-package"), QStringLiteral("aur"), query, ctx);
}

void Backend::searchAur(const QString &query) {
    if (!m_platform)
        return;
    m_aurQuery = query;
    m_aurBusy = true;
    m_aurError.clear();
    m_aur.clear();
    QPointer<Backend> self(this);
    // The query goes in on standard input, as the search's arg.
    m_platform->run("curl", {"-fsS", "--max-time", "10", "-G", "--data-urlencode", "arg@-", Packages::AurSearch}, query.toUtf8(),
                    [self, query](int code, const QByteArray &output, const QByteArray &) {
                        if (!self || self->m_aurQuery != query)
                            return;
                        self->m_aurBusy = false;
                        if (code == 0)
                            self->m_aur = Packages::readAur(output);
                        else
                            self->m_aurError = code == 6 || code == 7 || code == 28 ? tr("The AUR can't be reached")
                                                                                   : tr("The AUR didn't answer");
                        emit self->changed();
                    });
}

QList<RootSearch::Action> Backend::packageActions(const RootSearch::Candidate &c) const {
    if (c.kind == "aur-search")
        return {RootSearch::Action{"open", tr("Search the AUR"), "↵", "primary", c.glyph}};
    if (c.kind == "aur-status")
        return {};
    QList<RootSearch::Action> list;
    if (c.checked)
        list << RootSearch::Action{"remove", tr("Remove Package"), "↵", "primary", QStringLiteral(u"\uf1f8")};
    else
        list << RootSearch::Action{"install", tr("Install Package"), "↵", "primary", QStringLiteral(u"\uf019")};
    list << RootSearch::Action{"copy-name", tr("Copy Name"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5")};
    return list;
}

bool Backend::inTerminal(const QString &command, const QString &package) {
    // Omarchy's terminal runs what it is given as a line of bash: only a
    // name that is nothing but a package's name goes in.
    if (!Packages::validName(package))
        return false;
    return start({"omarchy-launch-floating-terminal-with-presentation", command + " " + package});
}

Outcome Backend::packageAction(const RootSearch::Candidate &c, const QString &action, const QString &query, bool confirmed) {
    if (c.kind == "aur-search" && action == "open") {
        const QString q = query.trimmed();
        searchAur(q);
        View view;
        view.kind = QStringLiteral("aur");
        view.title = tr("AUR");
        view.subject = q;
        Outcome push;
        push.push = view;
        return push;
    }
    if (c.kind == "aur-status")
        return Outcome();
    const QString name = c.title;
    if (action == "copy-name") {
        copy(name);
        Outcome done;
        done.close = true;
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "install") {
        if (!inTerminal(c.kind == "aur-package" ? QStringLiteral("omarchy-pkg-aur-add") : QStringLiteral("omarchy-pkg-add"), name))
            return failure(tr("%1 could not be started").arg("omarchy-launch-floating-terminal-with-presentation"));
        Outcome done;
        done.close = true;
        return done;
    }
    if (action == "remove") {
        if (!confirmed) {
            Outcome ask;
            ask.confirm = RootSearch::Confirmation{tr("Remove %1?").arg(name),
                                                   tr("pacman removes it, and what only it needed, in a terminal."),
                                                   tr("Remove")};
            return ask;
        }
        if (!inTerminal(QStringLiteral("omarchy-pkg-drop"), name))
            return failure(tr("%1 could not be started").arg("omarchy-launch-floating-terminal-with-presentation"));
        Outcome done;
        done.close = true;
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::uninstallApp(const RootSearch::Candidate &c, bool confirmed) {
    const Apps::Entry *entry = m_sources.apps ? m_sources.apps->entry(c.appId) : nullptr;
    if (!entry || !m_platform)
        return failure(tr("%1 is no longer installed").arg(c.title));
    // Omarchy's web apps and TUIs are launchers it wrote; it removes them.
    const QString name = QFileInfo(entry->path).completeBaseName();
    const bool webApp = entry->exec.contains("omarchy-launch-webapp") || entry->exec.contains("omarchy-webapp-handler");
    const bool tui = !webApp && entry->exec.contains(" -e ")
                     && (entry->exec.contains("xdg-terminal-exec") || entry->exec.contains("$TERMINAL"));
    if (!confirmed) {
        Outcome ask;
        ask.confirm = webApp ? RootSearch::Confirmation{tr("Remove %1?").arg(c.title),
                                                        tr("Omarchy removes the web app's launcher and icon."), tr("Remove")}
                      : tui ? RootSearch::Confirmation{tr("Remove %1?").arg(c.title),
                                                       tr("Omarchy removes the TUI's launcher and icon."), tr("Remove")}
                            : RootSearch::Confirmation{tr("Uninstall %1?").arg(c.title),
                                                       tr("pacman removes the package it came with, in a terminal."),
                                                       tr("Uninstall")};
        return ask;
    }
    Outcome done;
    done.close = true;
    if (webApp || tui) {
        const QString program = webApp ? QStringLiteral("omarchy-webapp-remove") : QStringLiteral("omarchy-tui-remove");
        if (!start({program, name}))
            return failure(tr("%1 could not be started").arg(program));
        done.hud = tr("Removed %1").arg(c.title);
        return done;
    }
    // The package the launcher came with, then pacman in a terminal.
    const QString title = c.title;
    QPointer<Backend> self(this);
    m_platform->run("pacman", {"-Qqo", "--", entry->path}, QByteArray(),
                    [self, title](int code, const QByteArray &output, const QByteArray &) {
                        if (!self)
                            return;
                        const QString package = QString::fromUtf8(output).trimmed().section('\n', 0, 0);
                        if (code != 0 || !Packages::validName(package)) {
                            self->hud(tr("%1 isn't part of a package").arg(title), true);
                            return;
                        }
                        if (!self->inTerminal(QStringLiteral("omarchy-pkg-drop"), package))
                            self->hud(tr("%1 could not be started").arg("omarchy-launch-floating-terminal-with-presentation"), true);
                    });
    return done;
}

void Backend::readSshHosts() {
    const QString folder = fileHome() + "/.ssh";
    m_sshHosts = Ssh::read(folder + "/config", folder);
}

std::optional<RootSearch::Candidate> Backend::sshCandidate(const QString &id) const {
    const QString alias = id.mid(SshPrefix.size());
    for (const Ssh::Host &host : m_sshHosts) {
        if (host.alias != alias)
            continue;
        RootSearch::Candidate c;
        c.id = id;
        c.type = QStringLiteral("command");
        c.kind = QStringLiteral("ssh-host");
        c.title = host.alias;
        QString address = host.hostName.isEmpty() ? host.alias : host.hostName;
        if (!host.user.isEmpty())
            address = host.user + "@" + address;
        if (!host.port.isEmpty() && host.port != "22")
            address += ":" + host.port;
        c.subtitle = address;
        c.keywords = {host.hostName, host.user};
        c.glyph = SshGlyph;
        return c;
    }
    return std::nullopt;
}

QList<RootSearch::Section> Backend::sshSections(const QString &query, const RootSearch::Context &ctx) const {
    QList<RootSearch::Candidate> rows;
    for (const Ssh::Host &host : m_sshHosts)
        if (const auto c = sshCandidate(SshPrefix + host.alias))
            rows << *c;
    QList<RootSearch::Section> sections;
    // In the config's order, as the user wrote them.
    if (query.trimmed().isEmpty()) {
        if (!rows.isEmpty())
            sections << RootSearch::Section{QStringLiteral("ssh-hosts"), QString(), rows};
        return sections;
    }
    return RootSearch::kindSections(rows, QStringLiteral("ssh-host"), QStringLiteral("ssh-hosts"), query, ctx);
}

QList<RootSearch::Action> Backend::sshActions(const RootSearch::Candidate &c) const {
    return {RootSearch::Action{"open", tr("Connect"), "↵", "primary", c.glyph},
            RootSearch::Action{"copy-command", tr("Copy SSH Command"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5")}};
}

Outcome Backend::sshAction(const RootSearch::Candidate &c, const QString &action) {
    const QString alias = c.title;
    if (!Ssh::validAlias(alias))
        return failure(tr("Unknown command %1").arg(c.id));
    Outcome done;
    done.close = true;
    if (action == "copy-command") {
        copy("ssh " + alias);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "open") {
        if (!start({"omarchy-launch-terminal", "--", "ssh", alias}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-terminal"));
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}
