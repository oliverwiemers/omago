#include "clipboardwatcher.h"

#include <QCoreApplication>
#include <QFile>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(ClipboardWatcher)
};

QString captureScript() {
    QFile file(QStringLiteral(":/clipboard-capture.sh"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

} // namespace

ClipboardWatcher::ClipboardWatcher(const QString &directory, const QStringList &command, QObject *parent)
    : QObject(parent), m_directory(directory), m_command(command) {
    m_restart.setSingleShot(true);
    m_restart.setInterval(2000);
    connect(&m_restart, &QTimer::timeout, this, [this] {
        if (m_enabled && !running())
            start();
    });
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    m_process.setStandardInputFile(QProcess::nullDevice());
    connect(&m_process, &QProcess::started, this, [this] {
        m_fresh = true;
        m_since.start();
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &ClipboardWatcher::readLines);
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] { m_process.readAllStandardError(); });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_enabled = false;
            emit failed(Text::tr("Clipboard History is off: %1 could not be started").arg(this->command().value(0)));
        }
    });
    connect(&m_process, &QProcess::finished, this, [this] {
        readLines();
        m_buffer.clear();
        if (!m_enabled)
            return;
        m_quickEnds = m_since.isValid() && m_since.elapsed() < 1000 ? m_quickEnds + 1 : 0;
        if (m_quickEnds >= 5) {
            m_enabled = false;
            emit failed(Text::tr("Clipboard History is off: the clipboard watcher keeps ending"));
            return;
        }
        m_restart.start();
    });
}

ClipboardWatcher::~ClipboardWatcher() {
    m_enabled = false;
    stop();
}

QStringList ClipboardWatcher::command() const {
    if (!m_command.isEmpty())
        return m_command;
    return {"setpriv", "--pdeathsig", "TERM", "wl-paste", "--watch", "bash", "-c", captureScript(), "omago-clipboard", m_directory};
}

void ClipboardWatcher::setEnabled(bool enabled) {
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    m_quickEnds = 0;
    if (enabled)
        start();
    else
        stop();
}

void ClipboardWatcher::start() {
    if (running())
        return;
    const QStringList line = command();
    m_buffer.clear();
    m_process.start(line.first(), line.mid(1));
}

void ClipboardWatcher::stop() {
    m_restart.stop();
    if (!running())
        return;
    m_process.terminate();
    if (!m_process.waitForFinished(1000)) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

void ClipboardWatcher::readLines() {
    m_buffer += m_process.readAllStandardOutput();
    for (qsizetype end = m_buffer.indexOf('\n'); end >= 0; end = m_buffer.indexOf('\n')) {
        const QByteArray line = m_buffer.left(end).trimmed();
        m_buffer.remove(0, end + 1);
        if (line.isEmpty())
            continue;
        // wl-paste reports the selection already there when it starts; that
        // first line is marked, so a restart doesn't count it again.
        const bool initial = m_fresh;
        m_fresh = false;
        if (auto observation = ClipboardHistory::parseObservation(line)) {
            observation->initial = initial;
            emit captured(*observation);
        }
    }
}
