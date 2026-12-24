// From the Tuna-style Omago.
#include "icons.h"

#include <QFile>
#include <algorithm>
#include <QFontDatabase>
#include <QIcon>
#include <QPixmap>
#include <QUrl>

Icons::Icons(QObject *parent) : QObject(parent) {
    // Icons go through Qt's own theme loader, set to the theme the desktop
    // names: a platform theme's engine (Omarchy's qtengine) blows a theme's
    // 16 px picture up instead of drawing its scalable one, and the large
    // icon of a file or folder comes out in blocks. Without a desktop
    // platform theme Qt has no icon theme at all; hicolor is the one every
    // app installs its own icon into.
    const QString theme = QIcon::themeName();
    QIcon::setThemeName(theme.isEmpty() ? QStringLiteral("hicolor") : theme);
    m_glyphFont = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

QString Icons::source(const QString &icon, int side) {
    if (icon.isEmpty() || icon.startsWith("glyph:") || icon.startsWith("text:") || icon.startsWith("color:"))
        return {};
    if (icon.startsWith('/'))
        return QFile::exists(icon) ? QUrl::fromLocalFile(icon).toString() : QString();
    // Names to try in turn: a file type's own icon, then its kind's.
    if (icon.contains('|')) {
        for (const QString &name : icon.split('|', Qt::SkipEmptyParts))
            if (const QString found = source(name, side); !found.isEmpty())
                return found;
        return {};
    }
    auto themed = m_themed.constFind(icon);
    if (themed == m_themed.constEnd())
        themed = m_themed.insert(icon, QIcon::hasThemeIcon(icon));
    if (!*themed)
        return {};
    QString url = "image://icon/" + QString::fromLatin1(QUrl::toPercentEncoding(icon));
    if (side > 0)
        url += "?" + QString::number(side);
    return url;
}

QPixmap IconProvider::requestPixmap(const QString &id, QSize *size, const QSize &requestedSize) {
    // The name is percent-encoded, so a '?' only ever starts the size.
    const qsizetype mark = id.indexOf('?');
    int side = requestedSize.width() > 0 ? requestedSize.width() : 64;
    if (mark >= 0 && requestedSize.width() <= 0)
        side = std::max(1, id.mid(mark + 1).toInt());
    const QIcon icon = QIcon::fromTheme(QUrl::fromPercentEncoding(id.left(mark).toUtf8()));
    // A theme drawn in pixels is never blown up past its largest size,
    // which would blur it.
    int largest = 0;
    for (const QSize &available : icon.availableSizes())
        largest = std::max(largest, available.width());
    if (largest > 0 && largest < side)
        side = largest;
    QPixmap pixmap = icon.pixmap(side, side);
    if (pixmap.isNull()) {
        // Gone since it was asked about: an empty picture rather than an error.
        pixmap = QPixmap(side, side);
        pixmap.fill(Qt::transparent);
    }
    if (size)
        *size = pixmap.size();
    return pixmap;
}
