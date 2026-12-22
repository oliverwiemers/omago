#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QList>
#include <QObject>
#include <QString>

class Platform;

// Switch Theme, backed by Omarchy's themes: a port of omacast's
// core/Themes.js and services/ThemeSource.qml (MIT, (c) 2026 typecraft and
// omacast contributors). The rows come from Omarchy's own picker, so Omago
// lists exactly what it lists.
namespace Themes {

struct Theme {
    QString slug;  // tokyo-night
    QString name;  // Tokyo Night
    QString image; // the preview, or a video's first frame
};

// "tokyo-night" -> "Tokyo Night", as omarchy-theme-list prints it.
QString displayName(const QString &slug);
// `omarchy-theme-switcher --print-rows`: "<preview>\t<thumbnail>" a line,
// the preview named <slug>.<ext>. By name, each theme once.
QList<Theme> parseRows(const QByteArray &text);

} // namespace Themes

// The themes, the current one, and applying one. The list is asked for
// again whenever Switch Theme opens, and the last one is kept meanwhile, so
// the view opens at once; the current theme follows Omarchy's
// theme.name, which theme switches rewrite.
class ThemeSource : public QObject {
    Q_OBJECT

public:
    // `currentFile` is ~/.local/state/omarchy/current/theme.name.
    ThemeSource(Platform *platform, const QString &currentFile, QObject *parent = nullptr);

    static QString defaultCurrentFile();

    const QList<Themes::Theme> &themes() const { return m_themes; }
    const Themes::Theme *theme(const QString &slug) const;
    QString current() const { return m_current; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }

    void refresh();
    // A slug from the list, never typed text. False when it can't start.
    bool apply(const QString &slug);

signals:
    void changed();
    void failed(const QString &message);

private:
    void readCurrent();
    void watch();

    Platform *m_platform;
    QString m_currentFile;
    QList<Themes::Theme> m_themes;
    QString m_current;
    bool m_loading = false;
    bool m_loaded = false;
    QFileSystemWatcher m_watcher;
};
