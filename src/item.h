#pragma once

#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// One thing a command can be about: an app, a file, a piece of text, a window.
// The same items serve as the subject of a command and as its target, and a
// source is anything that can list them.
struct Item {
    enum Kind {
        App,     // an installed application; value is its desktop id
        File,    // a file; value is its path
        Folder,  // a folder; value is its path
        Text,    // text the user typed, grabbed, or kept; value is the text
        Number,  // what typed text works out to; value is the plain result
        Url,     // a web address; value is the URL
        Window,  // an open window; value is its Hyprland address
        Command, // something Omarchy or Bonito can do; value is a shell command
        Link,    // a Smart Link; value is its URL template
        Emoji,   // value is the emoji itself
        Script,  // a script from a scripts directory; value is its path
        Meta,    // a placeholder for context, such as the current selection
        Catalog, // a source to browse into; value is the source's id
        Theme,   // an Omarchy theme; value is its folder name
    };

    Kind kind = Text;
    // Stable from run to run, so learning and aliases can point at it:
    // "app:firefox", "file:/home/me/notes.txt", "link:Wikipedia".
    QString id;
    QString title;
    // Where it is from or what it is: "Application", a folder, a breadcrumb.
    QString subtitle;
    // An icon theme name or image path, or "glyph:<name>" for one of the
    // window's own line icons, or "text:<characters>" to show them as they are.
    QString icon;
    // Search keys that aren't the title: a generic name, keywords, a command.
    QStringList keys;
    QString value;
    QString source;
    QVariantMap extra;

    bool isValid() const { return !id.isEmpty(); }
    bool isPath() const { return kind == File || kind == Folder; }

    static Item text(const QString &text) {
        Item item;
        item.kind = Text;
        item.id = "text:" + text;
        item.title = text;
        item.value = text;
        item.icon = "glyph:text";
        return item;
    }
};

Q_DECLARE_METATYPE(Item)
