// Reminders and timers, kept as Omarchy keeps its own so the bar counts
// them, and the user's own processes, to be asked to quit or ended.
#include "backend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QPointer>
#include <QSaveFile>
#include <unistd.h>

#include "apps.h"
#include "paths.h"
#include "platform.h"

const QString Backend::ReminderId = QStringLiteral("reminder");
const QString Backend::ReminderPrefix = QStringLiteral("reminder:");

namespace {

const QString ReminderGlyph = QStringLiteral(u"\uf0f3");
// What Omarchy's own reminders show in their notification.
const QString NotificationGlyph = QStringLiteral(u"\U000F088C");
const QString ProcessGlyph = QStringLiteral(u"\uf085");
// What is never listed: the user's service manager and the compositor,
// without which the session ends.
const QStringList KeptProcesses{QStringLiteral("systemd"), QStringLiteral("Hyprland"), QStringLiteral("hyprland")};

QString clockTime(qint64 secondsSinceEpoch) {
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(secondsSinceEpoch).time(), QLocale::ShortFormat);
}

} // namespace

// "25 minutes", "2 hours", "1 h 30 min".
static QString durationText(int minutes) {
    if (minutes < 60)
        return Backend::tr("%n minutes", "", minutes);
    if (minutes % 60 == 0)
        return Backend::tr("%n hours", "", minutes / 60);
    return Backend::tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

QString Backend::reminderMessage(const QString &unit) const {
    QFile file(Reminders::messageFile(m_runtime, unit));
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.read(64 * 1024)).trimmed();
}

void Backend::refreshIndicator() {
    if (m_platform)
        m_platform->shell({"omarchy.indicators", "refresh"});
}

void Backend::readReminders() {
    if (!m_platform)
        return;
    QPointer<Backend> self(this);
    m_platform->run("systemctl", {"--user", "list-timers", "--all", "--output=json", Reminders::UnitPrefix + "*.timer"},
                    QByteArray(), [self](int code, const QByteArray &output, const QByteArray &) {
                        if (!self)
                            return;
                        self->m_reminders = code == 0 ? Reminders::read(output, self->m_clock() / 1000)
                                                      : QList<Reminders::Pending>();
                        self->m_remindersRead = true;
                        emit self->changed();
                    });
}

std::optional<RootSearch::Candidate> Backend::reminderCandidate(const QString &id, const QString &query) const {
    RootSearch::Candidate c;
    c.id = id;
    c.type = QStringLiteral("command");
    c.glyph = ReminderGlyph;
    if (id == ReminderId) {
        const auto request = Reminders::parse(query);
        if (!request)
            return std::nullopt;
        const qint64 at = m_clock() / 1000 + qint64(request->minutes) * 60;
        c.kind = QStringLiteral("reminder");
        // A timer when it has nothing to say.
        c.payload = request->message.isEmpty() ? QStringLiteral("timer") : QString();
        c.title = request->message.isEmpty() ? tr("Timer for %1").arg(durationText(request->minutes)) : request->message;
        c.subtitle = tr("In %1, at %2").arg(durationText(request->minutes), clockTime(at));
        return c;
    }
    const QString unit = id.mid(ReminderPrefix.size());
    for (const Reminders::Pending &pending : m_reminders) {
        if (pending.unit != unit)
            continue;
        const QString message = reminderMessage(unit);
        const qint64 left = pending.at - m_clock() / 1000;
        c.kind = QStringLiteral("pending-reminder");
        c.title = !message.isEmpty() ? message : tr("Timer for %1").arg(durationText(pending.minutes));
        c.subtitle = tr("At %1, in %2").arg(clockTime(pending.at), durationText(int(std::max<qint64>(1, (left + 59) / 60))));
        return c;
    }
    return std::nullopt;
}

QList<RootSearch::Section> Backend::reminderSections(const QString &query, const RootSearch::Context &ctx) const {
    QList<RootSearch::Candidate> rows;
    for (const Reminders::Pending &pending : m_reminders)
        if (const auto c = reminderCandidate(ReminderPrefix + pending.unit, QString()))
            rows << *c;
    QList<RootSearch::Section> sections;
    if (query.trimmed().isEmpty()) {
        if (!rows.isEmpty())
            sections << RootSearch::Section{QStringLiteral("reminders"), QString(), rows};
        return sections;
    }
    return RootSearch::kindSections(rows, QStringLiteral("pending-reminder"), QStringLiteral("reminders"), query, ctx);
}

QList<RootSearch::Action> Backend::reminderActions(const RootSearch::Candidate &c) const {
    if (c.kind == "reminder")
        return {RootSearch::Action{"open", c.payload == "timer" ? tr("Start Timer") : tr("Set Reminder"), "↵", "primary",
                                   ReminderGlyph}};
    return {RootSearch::Action{"cancel", tr("Cancel Reminder"), "↵", "primary", QStringLiteral(u"\uf00d")}};
}

Outcome Backend::reminderAction(const RootSearch::Candidate &c, const QString &action, const QString &query) {
    if (c.kind == "reminder" && action == "open") {
        const auto request = Reminders::parse(query);
        if (!request)
            return failure(tr("Unknown command %1").arg(c.id));
        return setReminder(*request);
    }
    if (c.kind == "pending-reminder" && action == "cancel" && m_platform) {
        const QString unit = c.id.mid(ReminderPrefix.size());
        if (!Reminders::validUnit(unit))
            return failure(tr("Unknown command %1").arg(c.id));
        QPointer<Backend> self(this);
        m_platform->run("systemctl", {"--user", "stop", unit + ".timer", unit + ".service"}, QByteArray(),
                        [self, unit](int, const QByteArray &, const QByteArray &) {
                            if (!self)
                                return;
                            QFile::remove(Reminders::messageFile(self->m_runtime, unit));
                            self->refreshIndicator();
                            self->readReminders();
                        });
        Outcome toast;
        toast.toast = Toast{false, tr("Reminder cancelled"), {}, {}};
        return toast;
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::setReminder(const Reminders::Request &request) {
    if (!m_platform)
        return failure(tr("The reminder could not be set"));
    const qint64 now = m_clock() / 1000;
    const QString unit = Reminders::unitName(request.minutes, now);
    // The message goes into a file only the user can read; the unit only
    // names it. Omarchy's folder is used as it is, or made private.
    QString file;
    if (!request.message.isEmpty()) {
        const QString folder = Reminders::directory(m_runtime);
        QString error;
        if (!QFileInfo(folder).isDir() && !Private::makeDirectory(m_runtime, folder, &error))
            return failure(tr("The reminder could not be set"), error);
        file = Reminders::messageFile(m_runtime, unit);
        if (!Private::makeFile(file, &error))
            return failure(tr("The reminder could not be set"), error);
        QSaveFile save(file);
        save.setDirectWriteFallback(false);
        const QByteArray text = request.message.toUtf8();
        if (!save.open(QIODevice::WriteOnly) || save.write(text) != text.size() || !save.commit()) {
            QFile::remove(file);
            return failure(tr("The reminder could not be set"), save.errorString());
        }
        Private::tighten(file);
    }
    QPointer<Backend> self(this);
    m_platform->run("systemd-run",
                    {"--user", "--quiet", "--collect", "--on-active=" + QString::number(request.minutes) + "m", "--unit=" + unit,
                     m_clientPath, "reminder", unit},
                    QByteArray(), [self, file](int code, const QByteArray &, const QByteArray &errors) {
                        if (!self)
                            return;
                        if (code != 0) {
                            if (!file.isEmpty())
                                QFile::remove(file);
                            const QString why = code == -1 ? tr("%1 could not be started").arg("systemd-run")
                                                           : QString::fromUtf8(errors).trimmed().section('\n', -1);
                            self->hud(tr("The reminder could not be set: %1").arg(why), true);
                            return;
                        }
                        self->refreshIndicator();
                    });
    Outcome done;
    done.close = true;
    done.hud = tr("Reminder set for %1").arg(clockTime(now + qint64(request.minutes) * 60));
    return done;
}

bool Backend::remind(const QString &unit) {
    if (!Reminders::validUnit(unit) || !m_platform)
        return false;
    const QString message = reminderMessage(unit);
    const int minutes = Reminders::minutesOf(unit);
    m_platform->notify(tr("Reminder"), message.isEmpty() ? tr("%n minutes are up", "", minutes) : message, NotificationGlyph);
    QFile::remove(Reminders::messageFile(m_runtime, unit));
    refreshIndicator();
    return true;
}

void Backend::readProcesses() {
    m_processes.clear();
    const QList<Processes::Process> all = Processes::read(m_processRoot, ::getuid(), QCoreApplication::applicationPid());
    for (const Processes::Process &process : all)
        if (!KeptProcesses.contains(process.name))
            m_processes << process;
}

std::optional<RootSearch::Candidate> Backend::processCandidate(const QString &id) const {
    qint64 pid = 0, started = 0;
    if (!Processes::parseId(id, &pid, &started))
        return std::nullopt;
    for (const Processes::Process &process : m_processes) {
        if (process.pid != pid || process.started != started)
            continue;
        RootSearch::Candidate c;
        c.id = id;
        c.type = QStringLiteral("command");
        c.kind = QStringLiteral("process");
        c.title = process.name;
        c.subtitle = tr("PID %1").arg(pid);
        c.keywords = {QString::number(pid)};
        c.glyph = ProcessGlyph;
        // An app's own name and icon, where the process is one.
        for (const Apps::Entry &entry : appEntries()) {
            const QString program = QFileInfo(entry.exec.section(' ', 0, 0)).fileName();
            if (program == process.name || entry.startupClass.compare(process.name, Qt::CaseInsensitive) == 0) {
                c.title = entry.name;
                c.icon = entry.icon;
                c.subtitle = tr("%1 · PID %2").arg(process.name).arg(pid);
                c.keywords << process.name;
                break;
            }
        }
        c.typeLabel = QLocale().formattedDataSize(process.memory, process.memory >= (qint64(1) << 30) ? 1 : 0,
                                                  QLocale::DataSizeTraditionalFormat);
        return c;
    }
    return std::nullopt;
}

QList<RootSearch::Section> Backend::processSections(const QString &query, const RootSearch::Context &ctx) const {
    QList<RootSearch::Candidate> rows;
    for (const Processes::Process &process : m_processes)
        if (const auto c = processCandidate(Processes::id(process)))
            rows << *c;
    // The most memory first, as read; a query ranks them by name.
    QList<RootSearch::Section> sections;
    if (query.trimmed().isEmpty()) {
        if (!rows.isEmpty())
            sections << RootSearch::Section{QStringLiteral("processes"), QString(), rows};
        return sections;
    }
    return RootSearch::kindSections(rows, QStringLiteral("process"), QStringLiteral("processes"), query, ctx);
}

QList<RootSearch::Action> Backend::processActions(const RootSearch::Candidate &c) const {
    return {RootSearch::Action{"quit", tr("Quit Process"), "↵", "primary", c.glyph},
            RootSearch::Action{"force-quit", tr("Force Quit"), "Ctrl ↵", "primary", QStringLiteral(u"\uf00d")},
            RootSearch::Action{"copy-pid", tr("Copy PID"), "Ctrl Shift C", "copy", QStringLiteral(u"\uf0c5")}};
}

Outcome Backend::processAction(const RootSearch::Candidate &c, const QString &action, bool confirmed) {
    qint64 pid = 0, started = 0;
    if (!Processes::parseId(c.id, &pid, &started) || !m_platform)
        return failure(tr("Unknown command %1").arg(c.id));
    if (action == "copy-pid") {
        copy(QString::number(pid));
        Outcome done;
        done.close = true;
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action != "quit" && action != "force-quit")
        return failure(tr("Unknown action %1").arg(action));
    const bool force = action == "force-quit";
    if (!confirmed) {
        Outcome ask;
        ask.confirm = force ? RootSearch::Confirmation{tr("Force Quit %1?").arg(c.title),
                                                       tr("PID %1 is ended at once, without a chance to save its work.").arg(pid),
                                                       tr("Force Quit")}
                            : RootSearch::Confirmation{tr("Quit %1?").arg(c.title),
                                                       tr("PID %1 is asked to quit. Work it hasn't saved may be lost.").arg(pid),
                                                       tr("Quit")};
        return ask;
    }
    // The pid may have gone to another process since the list was read.
    if (Processes::started(m_processRoot, pid) != started) {
        readProcesses();
        emit changed();
        return failure(tr("%1 has already quit").arg(c.title));
    }
    const QString title = c.title;
    QPointer<Backend> self(this);
    m_platform->run("kill", {"-s", force ? "KILL" : "TERM", "--", QString::number(pid)}, QByteArray(),
                    [self, title, force](int code, const QByteArray &, const QByteArray &errors) {
                        if (!self)
                            return;
                        if (code != 0) {
                            const QString why = code == -1 ? tr("%1 could not be started").arg("kill")
                                                           : QString::fromUtf8(errors).trimmed().section('\n', -1);
                            self->hud(why.isEmpty() ? tr("%1 could not be ended").arg(title) : why, true);
                        }
                        self->readProcesses();
                        emit self->changed();
                    });
    Outcome toast;
    toast.toast = Toast{false, force ? tr("Ended %1").arg(title) : tr("Asked %1 to quit").arg(title), {}, {}};
    return toast;
}
