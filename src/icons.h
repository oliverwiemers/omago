#pragma once

#include <QHash>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>

// Where the window gets an item's picture. An item names its icon as an icon
// theme name, a path, "glyph:<name>" or "text:<characters>"; the last two the
// window draws itself.
class Icons : public QObject {
    Q_OBJECT
    // The font for an icon given as characters. Omarchy's menu names its
    // icons as Nerd Font glyphs, which the desktop's fixed-width font has.
    Q_PROPERTY(QString glyphFont READ glyphFont CONSTANT)

public:
    explicit Icons(QObject *parent = nullptr);

    // The address to load the icon from, or nothing when it isn't a picture
    // or isn't there, so the window never asks for an image it can't have.
    // side, when given, asks for that size in the address itself: Qt keeps
    // one picture per address, so without it a large view of an icon reuses
    // the small one a row already asked for, and draws it blown up.
    Q_INVOKABLE QString source(const QString &icon, int side = 0);
    QString glyphFont() const { return m_glyphFont; }

private:
    QHash<QString, bool> m_themed;
    QString m_glyphFont;
};

// Serves icon theme icons to QML as image://icon/<name>.
class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Pixmap) {}

    QPixmap requestPixmap(const QString &id, QSize *size, const QSize &requestedSize) override;
};
