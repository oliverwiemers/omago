#include "themes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

#include "platform.h"

QString Themes::displayName(const QString &slug) {
    QStringList words = slug.split('-');
    for (QString &word : words)
        if (!word.isEmpty() && word.at(0).isLower())
            word[0] = word.at(0).toUpper();
    return words.join(' ');
}

QList<Themes::Theme> Themes::parseRows(const QByteArray &text) {
    static const QRegularExpression video("\\.(mp4|m4v|mov|webm|mkv|avi)$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression extension("\\.[^.]+$");
    QList<Theme> out;
    QSet<QString> seen;
    for (const QString &line : QString::fromUtf8(text).split('\n')) {
        const QStringList columns = line.split('\t');
        const QString preview = columns.value(0).trimmed();
        if (preview.isEmpty())
            continue;
        const QString slug = preview.section('/', -1).remove(extension);
        if (slug.isEmpty() || seen.contains(slug))
            continue;
        seen << slug;
        // A video can't show in an Image; the thumbnail is its first frame.
        const QString image = video.match(preview).hasMatch() ? columns.value(1).trimmed() : preview;
        out << Theme{slug, displayName(slug), image};
    }
    std::sort(out.begin(), out.end(), [](const Theme &a, const Theme &b) { return a.name.localeAwareCompare(b.name) < 0; });
    return out;
}

ThemeSource::ThemeSource(Platform *platform, const QString &currentFile, QObject *parent)
    : QObject(parent), m_platform(platform), m_currentFile(currentFile) {
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &ThemeSource::readCurrent);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &ThemeSource::readCurrent);
    readCurrent();
}

QString ThemeSource::defaultCurrentFile() { return QDir::homePath() + "/.local/state/omarchy/current/theme.name"; }

const Themes::Theme *ThemeSource::theme(const QString &slug) const {
    for (const Themes::Theme &theme : m_themes)
        if (theme.slug == slug)
            return &theme;
    return nullptr;
}

// A switch may replace the file rather than rewrite it, which ends the
// watch on it, so it is armed again every time.
void ThemeSource::watch() {
    const QString folder = QFileInfo(m_currentFile).absolutePath();
    for (const QString &path : {folder, m_currentFile})
        if (QFileInfo::exists(path) && !m_watcher.files().contains(path) && !m_watcher.directories().contains(path))
            m_watcher.addPath(path);
}

void ThemeSource::readCurrent() {
    watch();
    QFile file(m_currentFile);
    const QString current = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(4096)).trimmed() : QString();
    if (current == m_current)
        return;
    m_current = current;
    emit changed();
}

void ThemeSource::refresh() {
    if (m_loading || !m_platform)
        return;
    m_loading = true;
    QPointer<ThemeSource> self(this);
    m_platform->run("omarchy-theme-switcher", {"--print-rows"}, QByteArray(),
                    [self](int code, const QByteArray &output, const QByteArray &errors) {
                        if (!self)
                            return;
                        self->m_loading = false;
                        if (code != 0) {
                            emit self->failed(code < 0 ? tr("omarchy-theme-switcher could not be started")
                                                       : tr("The themes could not be listed: %1")
                                                             .arg(QString::fromUtf8(errors).trimmed()));
                            emit self->changed();
                            return;
                        }
                        self->m_themes = Themes::parseRows(output);
                        self->m_loaded = true;
                        emit self->changed();
                    });
}

bool ThemeSource::apply(const QString &slug) {
    if (!m_platform || !theme(slug))
        return false;
    return m_platform->start("omarchy-theme-set", {slug});
}
