// From the Tuna-style Omago.
#include "icons.h"

#include <QFile>
#include <QFontDatabase>
#include <QIcon>
#include <QPixmap>
#include <QUrl>

Icons::Icons(QObject *parent) : QObject(parent) {
    // Without a desktop platform theme Qt has no icon theme at all; hicolor
    // is the one every app installs its own icon into.
    if (QIcon::themeName().isEmpty())
        QIcon::setThemeName("hicolor");
    m_glyphFont = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

QString Icons::source(const QString &icon) {
    if (icon.isEmpty() || icon.startsWith("glyph:") || icon.startsWith("text:") || icon.startsWith("color:"))
        return {};
    if (icon.startsWith('/'))
        return QFile::exists(icon) ? QUrl::fromLocalFile(icon).toString() : QString();
    auto themed = m_themed.constFind(icon);
    if (themed == m_themed.constEnd())
        themed = m_themed.insert(icon, QIcon::hasThemeIcon(icon));
    return *themed ? "image://icon/" + QString::fromLatin1(QUrl::toPercentEncoding(icon)) : QString();
}

QPixmap IconProvider::requestPixmap(const QString &id, QSize *size, const QSize &requestedSize) {
    const int side = requestedSize.width() > 0 ? requestedSize.width() : 64;
    QPixmap pixmap = QIcon::fromTheme(QUrl::fromPercentEncoding(id.toUtf8())).pixmap(side, side);
    if (pixmap.isNull()) {
        // Gone since it was asked about: an empty picture rather than an error.
        pixmap = QPixmap(side, side);
        pixmap.fill(Qt::transparent);
    }
    if (size)
        *size = pixmap.size();
    return pixmap;
}
