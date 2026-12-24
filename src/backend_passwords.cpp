// Search Passwords: the vault of pass, rbw, bw (Bitwarden) or op
// (1Password), listed by the manager's own tool. A secret is asked for only
// when it is copied or typed, travels on standard input and the clipboard
// only, and is kept nowhere: a copy is marked for clipboard managers to
// leave out, and cleared after [passwords] clear_after seconds.
#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#include "platform.h"

const QString Backend::PasswordPrefix = QStringLiteral("password:");
const QString Backend::PasswordStatusPrefix = QStringLiteral("password-status:");

namespace {

const QString PasswordGlyph = QStringLiteral(u"\uf023");
const QString UnlockGlyph = QStringLiteral(u"\uf09c");

// The session key or the master password on the first line of standard
// input, into the environment bw reads it from: never in its arguments.
const QString BwSession = QStringLiteral("IFS= read -r BW_SESSION; export BW_SESSION; exec bw --nointeraction \"$@\"");
const QString BwUnlock = QStringLiteral(
    "IFS= read -r BW_PASSWORD; export BW_PASSWORD; exec bw --nointeraction unlock --passwordenv BW_PASSWORD --raw");

// The ids of rbw, bw and op are their own, never a name: only they go into
// a tool's arguments.
bool validItemId(const QString &id) {
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9-]{1,64}$"));
    return valid.match(id).hasMatch();
}

QString firstLine(const QByteArray &text) {
    const QString line = QString::fromUtf8(text).trimmed().section('\n', 0, 0).trimmed();
    return line.left(200);
}

} // namespace

bool Backend::hasProgram(const QString &name) const {
    return !QStandardPaths::findExecutable(name, m_programPath.split(':', Qt::SkipEmptyParts)).isEmpty();
}

QString Backend::passwordStore() const {
    QString store = m_config.passwordsStore.trimmed();
    if (store.isEmpty())
        store = qEnvironmentVariable("PASSWORD_STORE_DIR");
    if (store.isEmpty())
        return fileHome() + "/.password-store";
    if (store == "~")
        return fileHome();
    if (store.startsWith(QLatin1String("~/")))
        return fileHome() + store.mid(1);
    return QDir::isAbsolutePath(store) ? store : fileHome() + '/' + store;
}

Passwords::Manager Backend::passwordManager() const {
    using Passwords::Manager;
    if (m_config.passwordsManager != "auto")
        return Passwords::managerFor(m_config.passwordsManager);
    // A store of the user's first; bw last, as it is often there unused.
    if (QFileInfo(passwordStore()).isDir() && hasProgram(QStringLiteral("gpg")))
        return Manager::Pass;
    for (const Manager manager : {Manager::Rbw, Manager::OnePassword, Manager::Bitwarden})
        if (hasProgram(Passwords::managerId(manager)))
            return manager;
    return Manager::None;
}

void Backend::runVault(const QStringList &arguments, std::function<void(int, const QByteArray &, const QByteArray &)> done) {
    if (!m_platform) {
        done(-1, QByteArray(), QByteArray());
        return;
    }
    const QString tool = Passwords::managerId(m_vault.manager);
    if (m_vault.manager == Passwords::Manager::Bitwarden && !m_bwSession.isEmpty()) {
        m_platform->run(QStringLiteral("bash"), QStringList{"-c", BwSession, "bash"} + arguments, (m_bwSession + "\n").toUtf8(),
                        std::move(done));
        return;
    }
    QStringList all = arguments;
    if (m_vault.manager == Passwords::Manager::Bitwarden)
        all.prepend(QStringLiteral("--nointeraction"));
    m_platform->run(tool, all, QByteArray(), std::move(done));
}

void Backend::touchVault() {
    if (m_config.passwordsLockAfter <= 0)
        return;
    m_vaultLock.setSingleShot(true);
    m_vaultLock.setInterval(m_config.passwordsLockAfter * 60 * 1000);
    if (!m_vaultLock.isActive())
        QObject::connect(&m_vaultLock, &QTimer::timeout, this, &Backend::lockVault, Qt::UniqueConnection);
    m_vaultLock.start();
}

void Backend::lockVault() {
    m_vaultLock.stop();
    const bool hadSession = !m_bwSession.isEmpty();
    m_bwSession.clear();
    m_vault.entries.clear();
    m_vault.state.clear();
    // The key Omago had is of no use to anyone after this.
    if (hadSession && m_platform)
        m_platform->run(QStringLiteral("bw"), {"--nointeraction", "lock"}, QByteArray(),
                        [](int, const QByteArray &, const QByteArray &) {});
    emit changed();
}

void Backend::readVault() {
    using Passwords::Manager;
    const Manager manager = passwordManager();
    if (manager != m_vault.manager)
        m_vault = Vault();
    m_vault.manager = manager;
    m_vault.error.clear();
    if (!m_config.passwords) {
        m_vault.state = QStringLiteral("off");
        return;
    }
    if (manager == Manager::None) {
        m_vault.state = QStringLiteral("missing");
        return;
    }
    if (manager == Manager::Pass) {
        m_vault.entries = Passwords::passEntries(passwordStore());
        m_vault.state = m_vault.entries.isEmpty() ? QStringLiteral("empty") : QStringLiteral("ready");
        if (!QFileInfo(passwordStore()).isDir()) {
            m_vault.state = QStringLiteral("error");
            m_vault.error = tr("There is no password store in %1").arg(Files::shortPath(passwordStore(), fileHome()));
        }
        return;
    }
    if (!hasProgram(Passwords::managerId(manager))) {
        m_vault.state = QStringLiteral("missing");
        return;
    }
    // What was listed shows until the new list is in.
    if (m_vault.entries.isEmpty())
        m_vault.state = QStringLiteral("loading");
    QPointer<Backend> self(this);
    auto listed = [self](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        Vault &vault = self->m_vault;
        if (code != 0) {
            vault.entries.clear();
            vault.state = QStringLiteral("error");
            vault.error = firstLine(errors);
            if (vault.manager == Passwords::Manager::Bitwarden && !self->m_bwSession.isEmpty()) {
                // The key no longer opens it.
                self->m_bwSession.clear();
                vault.state = QStringLiteral("locked");
            }
            emit self->changed();
            return;
        }
        switch (vault.manager) {
        case Passwords::Manager::Rbw:
            vault.entries = Passwords::rbwEntries(output);
            break;
        case Passwords::Manager::Bitwarden:
            vault.entries = Passwords::bwEntries(output);
            break;
        case Passwords::Manager::OnePassword:
            vault.entries = Passwords::opEntries(output);
            break;
        default:
            break;
        }
        vault.state = vault.entries.isEmpty() ? QStringLiteral("empty") : QStringLiteral("ready");
        emit self->changed();
    };
    if (manager == Manager::Rbw) {
        m_platform->run(QStringLiteral("rbw"), {"unlocked"}, QByteArray(), [self, listed](int code, const QByteArray &, const QByteArray &) {
            if (!self)
                return;
            if (code != 0) {
                self->m_vault.entries.clear();
                self->m_vault.state = QStringLiteral("locked");
                emit self->changed();
                return;
            }
            self->runVault({"list", "--fields", "id,name,user,folder"}, listed);
        });
        return;
    }
    if (manager == Manager::OnePassword) {
        runVault({"item", "list", "--format", "json"}, listed);
        return;
    }
    // Bitwarden: with Omago's session key, or asked whether it is locked.
    if (!m_bwSession.isEmpty()) {
        touchVault();
        runVault({"list", "items"}, listed);
        return;
    }
    runVault({"status"}, [self, listed](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        const QString status = Passwords::bwStatus(output);
        if (code != 0 || status.isEmpty()) {
            self->m_vault.state = QStringLiteral("error");
            self->m_vault.error = firstLine(errors);
        } else if (status == "unauthenticated") {
            self->m_vault.state = QStringLiteral("login");
        } else if (status == "locked") {
            self->m_vault.entries.clear();
            self->m_vault.state = QStringLiteral("locked");
        } else {
            // Unlocked by a BW_SESSION Omago was started with.
            self->runVault({"list", "items"}, listed);
            return;
        }
        emit self->changed();
    });
}

const Passwords::Entry *Backend::vaultEntry(const QString &id) const {
    const QString rest = id.mid(PasswordPrefix.size());
    const QString manager = rest.section(':', 0, 0);
    const QString item = rest.section(':', 1);
    if (manager != Passwords::managerId(m_vault.manager))
        return nullptr;
    for (const Passwords::Entry &entry : m_vault.entries)
        if (entry.id == item)
            return &entry;
    return nullptr;
}

std::optional<RootSearch::Candidate> Backend::passwordCandidate(const QString &id) const {
    RootSearch::Candidate c;
    c.id = id;
    c.type = QStringLiteral("command");
    if (id.startsWith(PasswordStatusPrefix)) {
        const QString what = id.mid(PasswordStatusPrefix.size());
        const QString vault = Passwords::managerTitle(m_vault.manager);
        c.kind = QStringLiteral("password-status");
        c.glyph = what == "unlock" ? UnlockGlyph : PasswordGlyph;
        if (what == "unlock" && m_vault.state == "locked") {
            c.title = tr("Unlock %1").arg(vault);
            c.subtitle = m_vault.error.isEmpty() ? tr("The vault is locked") : m_vault.error;
        } else if (what == "login" && m_vault.state == "login") {
            c.title = tr("Log In to %1").arg(vault);
            c.subtitle = tr("In a terminal, with bw login");
        } else if (what == "missing" && m_vault.state == "missing") {
            c.title = m_vault.manager == Passwords::Manager::None
                          ? tr("No password manager found")
                          : tr("%1 isn't installed").arg(Passwords::managerId(m_vault.manager));
            c.subtitle = tr("Search Passwords reads pass, rbw, bw (Bitwarden) or op (1Password)");
        } else if (what == "error" && m_vault.state == "error") {
            c.title = tr("%1 can't be read").arg(vault);
            c.subtitle = m_vault.error;
        } else if (what == "empty" && m_vault.state == "empty") {
            c.title = tr("No passwords in %1").arg(vault);
        } else if (what == "off" && m_vault.state == "off") {
            c.title = tr("Search Passwords is turned off");
            c.subtitle = tr("[passwords] enabled is false in config.toml");
        } else {
            return std::nullopt;
        }
        return c;
    }
    const Passwords::Entry *entry = vaultEntry(id);
    if (!entry)
        return std::nullopt;
    c.kind = QStringLiteral("password");
    c.title = entry->name;
    c.subtitle = entry->user;
    c.typeLabel = entry->folder;
    c.glyph = PasswordGlyph;
    c.keywords = {entry->user, entry->folder, QUrl(entry->url).host()};
    return c;
}

QList<RootSearch::Section> Backend::passwordSections(const QString &query, const RootSearch::Context &ctx) const {
    if (m_vault.state != "ready") {
        if (const auto status = passwordCandidate(PasswordStatusPrefix
                                                  + (m_vault.state == "locked" ? QStringLiteral("unlock") : m_vault.state)))
            return {RootSearch::Section{QStringLiteral("passwords"), QString(), {*status}}};
        return {};
    }
    QList<RootSearch::Candidate> rows;
    const QString manager = Passwords::managerId(m_vault.manager);
    for (const Passwords::Entry &entry : m_vault.entries)
        if (const auto c = passwordCandidate(PasswordPrefix + manager + ":" + entry.id))
            rows << *c;
    if (query.trimmed().isEmpty()) {
        std::sort(rows.begin(), rows.end(), [](const RootSearch::Candidate &a, const RootSearch::Candidate &b) {
            return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
        });
        return {RootSearch::Section{QStringLiteral("passwords"), QString(), rows}};
    }
    return RootSearch::kindSections(rows, QStringLiteral("password"), QStringLiteral("passwords"), query, ctx);
}

QList<RootSearch::Action> Backend::passwordActions(const RootSearch::Candidate &c) const {
    if (c.kind == "password-status") {
        if (c.id.endsWith(":unlock"))
            return {RootSearch::Action{"open", c.title, "↵", "primary", UnlockGlyph}};
        if (c.id.endsWith(":login"))
            return {RootSearch::Action{"open", tr("Log In in a Terminal"), "↵", "primary", QStringLiteral(u"\uf120")}};
        return {RootSearch::Action{"open", tr("Try Again"), "↵", "primary", QStringLiteral(u"\uf01e")}};
    }
    const Passwords::Entry *entry = vaultEntry(c.id);
    QList<RootSearch::Action> list{
        RootSearch::Action{"open", tr("Copy Password"), "↵", "primary", QStringLiteral(u"\uf0c5")},
        RootSearch::Action{"type-password", tr("Type Password"), "Ctrl ↵", "primary", QStringLiteral(u"\uf11c")},
        RootSearch::Action{"copy-user", tr("Copy Username"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf007")},
        RootSearch::Action{"totp", tr("Copy One-Time Code"), "", "copy", QStringLiteral(u"\uf017")},
    };
    // bw and op know whether there is a code; pass and rbw tell when asked.
    if (entry && (m_vault.manager == Passwords::Manager::Bitwarden) && !entry->totp)
        list.removeLast();
    if (entry && !entry->url.isEmpty())
        list << RootSearch::Action{"open-url", tr("Open Website"), "", "copy", QStringLiteral(u"\uf08e")};
    // pass and 1Password have nothing of Omago's to lock.
    if (m_vault.manager == Passwords::Manager::Bitwarden || m_vault.manager == Passwords::Manager::Rbw)
        list << RootSearch::Action{"lock-vault", tr("Lock %1").arg(Passwords::managerTitle(m_vault.manager)), "", "configure",
                                   QStringLiteral(u"\uf023")};
    return list;
}

void Backend::fetchSecret(const Passwords::Entry &entry, const QString &field, SecretDone done) {
    using Passwords::Manager;
    QPointer<Backend> self(this);
    const qint64 now = m_clock() / 1000;
    // From what a pass file or rbw's entry holds: the code is made here.
    auto fromFile = [now, field, done](const Passwords::PassFile &file) {
        if (field == "user")
            return file.user.isEmpty() ? done(QString(), tr("There is no username")) : done(file.user, QString());
        if (field == "totp") {
            if (file.otpauth.isEmpty())
                return done(QString(), tr("There is no one-time code"));
            QString error;
            const auto code = Passwords::totp(file.otpauth, now, &error);
            return code ? done(code->code, QString()) : done(QString(), error);
        }
        return file.password.isEmpty() ? done(QString(), tr("There is no password")) : done(file.password, QString());
    };
    if (m_vault.manager == Manager::Pass) {
        // The file stays inside the store, whatever its name says.
        const QString store = QDir(passwordStore()).canonicalPath();
        const QString path = QFileInfo(store + "/" + entry.id + ".gpg").canonicalFilePath();
        QFile file(path);
        if (store.isEmpty() || !path.startsWith(store + "/") || !file.open(QIODevice::ReadOnly))
            return done(QString(), tr("%1 is gone").arg(entry.name));
        // Decrypted from standard input, so nothing names the entry; gpg's
        // agent asks for the key's passphrase itself.
        m_platform->run(QStringLiteral("gpg"), {"--decrypt", "--quiet", "--yes"}, file.readAll(),
                        [fromFile, done](int code, const QByteArray &output, const QByteArray &errors) {
                            if (code != 0)
                                return done(QString(), firstLine(errors));
                            fromFile(Passwords::parsePass(output));
                        });
        return;
    }
    if (!validItemId(entry.id))
        return done(QString(), tr("%1 is gone").arg(entry.name));
    auto answered = [self, done](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        if (code != 0)
            return done(QString(), firstLine(errors));
        QString value = QString::fromUtf8(output);
        while (value.endsWith('\n') || value.endsWith('\r'))
            value.chop(1);
        done(value, QString());
    };
    if (m_vault.manager == Manager::Rbw) {
        runVault({"get", "--raw", entry.id}, [fromFile, done](int code, const QByteArray &output, const QByteArray &errors) {
            if (code != 0)
                return done(QString(), firstLine(errors));
            fromFile(Passwords::parseRbw(output));
        });
        return;
    }
    if (m_vault.manager == Manager::Bitwarden) {
        touchVault();
        runVault({"get", field == "user" ? QStringLiteral("username") : field, entry.id}, answered);
        return;
    }
    if (m_vault.manager == Manager::OnePassword) {
        if (field == "totp")
            runVault({"item", "get", entry.id, "--otp"}, answered);
        else
            runVault({"item", "get", entry.id, "--fields", field == "user" ? QStringLiteral("label=username")
                                                                             : QStringLiteral("label=password"),
                      "--reveal"},
                     answered);
        return;
    }
    done(QString(), tr("No password manager found"));
}

void Backend::copySecret(const QString &secret) {
    if (!m_platform)
        return;
    // One secret on the clipboard at a time.
    if (m_secretJob)
        m_platform->stop(m_secretJob);
    // Marked sensitive, so clipboard managers, Omago's own history too,
    // leave it out; held by this wl-copy, so ending it takes the secret off
    // the clipboard, and only while nothing else was copied since.
    QPointer<Backend> self(this);
    auto job = std::make_shared<int>(0);
    *job = m_platform->stream(QStringLiteral("wl-copy"), {"--foreground", "--sensitive"}, secret.toUtf8(),
                              [](const QByteArray &) {}, [self, job](int) {
                                  if (self && self->m_secretJob == *job)
                                      self->m_secretJob = 0;
                              });
    m_secretJob = *job;
    if (m_config.passwordsClearAfter <= 0)
        return;
    m_platform->later(m_config.passwordsClearAfter * 1000, [self, job] {
        if (self && self->m_secretJob == *job && self->m_platform) {
            self->m_platform->stop(*job);
            self->m_secretJob = 0;
        }
    });
}

Outcome Backend::passwordAction(const RootSearch::Candidate &c, const QString &action, const QHash<QString, QString> &arguments) {
    Outcome done;
    done.close = true;
    if (c.kind == "password-status") {
        const QString what = c.id.mid(PasswordStatusPrefix.size());
        if (what == "unlock" && action == "open" && m_vault.manager == Passwords::Manager::Rbw) {
            // rbw asks for the master password itself, through pinentry,
            // once Omago is out of the way; then the vault opens again.
            QPointer<Backend> self(this);
            m_platform->run(QStringLiteral("rbw"), {"unlock"}, QByteArray(), [self](int code, const QByteArray &, const QByteArray &errors) {
                if (!self)
                    return;
                if (code != 0) {
                    self->hud(tr("%1 stayed locked: %2").arg("Bitwarden", firstLine(errors)), true);
                    return;
                }
                self->readVault();
                View view;
                view.kind = QStringLiteral("passwords");
                view.title = tr("Search Passwords");
                emit self->subjectReady(view);
            });
            return done;
        }
        if (what == "unlock" && action == "open") {
            View ask;
            ask.kind = QStringLiteral("input");
            ask.title = tr("Unlock %1").arg(Passwords::managerTitle(m_vault.manager));
            ask.commandId = c.id;
            ask.purpose = QStringLiteral("password");
            ask.argument = QStringLiteral("password");
            ask.action = QStringLiteral("unlock");
            ask.placeholder = tr("Master password");
            Outcome next;
            next.push = ask;
            return next;
        }
        if (what == "unlock" && action == "unlock") {
            const QString password = arguments.value(QStringLiteral("password"));
            if (password.isEmpty())
                return failure(tr("Type the master password first"));
            if (password.contains('\n'))
                return failure(tr("The password can't hold a line break"));
            m_vault.state = QStringLiteral("loading");
            QPointer<Backend> self(this);
            m_platform->run(QStringLiteral("bash"), {"-c", BwUnlock}, (password + "\n").toUtf8(),
                            [self](int code, const QByteArray &output, const QByteArray &errors) {
                                if (!self)
                                    return;
                                const QString session = QString::fromUtf8(output).trimmed();
                                if (code != 0 || session.isEmpty() || session.contains('\n')) {
                                    self->m_vault.state = QStringLiteral("locked");
                                    self->m_vault.error = firstLine(errors);
                                    emit self->changed();
                                    return;
                                }
                                self->m_bwSession = session;
                                self->readVault();
                                emit self->changed();
                            });
            // Back to the list, which fills in once the vault is open.
            Outcome back;
            back.back = true;
            return back;
        }
        if (what == "login" && action == "open") {
            if (!start({"omarchy-launch-floating-terminal-with-presentation", "bw login"}))
                return failure(tr("%1 could not be started").arg("omarchy-launch-floating-terminal-with-presentation"));
            return done;
        }
        if (action == "open") {
            readVault();
            emit changed();
            return Outcome();
        }
        return failure(tr("Unknown action %1").arg(action));
    }

    const Passwords::Entry *found = vaultEntry(c.id);
    if (!found)
        return failure(tr("%1 is gone").arg(c.title));
    const Passwords::Entry entry = *found;
    if (action == "lock-vault") {
        if (m_vault.manager == Passwords::Manager::Rbw)
            m_platform->run(QStringLiteral("rbw"), {"lock"}, QByteArray(), [](int, const QByteArray &, const QByteArray &) {});
        lockVault();
        done.hud = tr("%1 is locked").arg(Passwords::managerTitle(m_vault.manager));
        return done;
    }
    if (action == "open-url") {
        QString error;
        if (!openPrivately(entry.url, &error))
            return failure(tr("The browser could not be opened"), error);
        return done;
    }
    const QString field = action == "copy-user"                          ? QStringLiteral("user")
                          : action == "totp"                             ? QStringLiteral("totp")
                          : action == "open" || action == "type-password" ? QStringLiteral("password")
                                                                          : QString();
    if (field.isEmpty())
        return failure(tr("Unknown action %1").arg(action));
    const bool typing = action == "type-password";
    const int clearAfter = m_config.passwordsClearAfter;
    QPointer<Backend> self(this);
    // Asked for once the window is gone, so a pinentry or the manager's
    // own prompt can come to the front.
    fetchSecret(entry, field, [self, field, typing, clearAfter, entry](const QString &value, const QString &error) {
        if (!self)
            return;
        if (value.isEmpty()) {
            self->hud(tr("%1: %2").arg(entry.name, error.isEmpty() ? tr("nothing came back") : error), true);
            return;
        }
        if (typing) {
            QPointer<Backend> again(self);
            self->m_release([again, value] {
                if (again && again->m_platform)
                    again->m_platform->run(QStringLiteral("wtype"), {"-"}, value.toUtf8(),
                                           [](int, const QByteArray &, const QByteArray &) {});
            });
            return;
        }
        self->copySecret(value);
        if (field == "user")
            self->hud(clearAfter > 0 ? tr("Username copied, cleared in %n seconds", "", clearAfter) : tr("Username copied"));
        else if (field == "totp")
            self->hud(clearAfter > 0 ? tr("One-time code copied, cleared in %n seconds", "", clearAfter)
                                     : tr("One-time code copied"));
        else
            self->hud(clearAfter > 0 ? tr("Password copied, cleared in %n seconds", "", clearAfter) : tr("Password copied"));
    });
    return done;
}
