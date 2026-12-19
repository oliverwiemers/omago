import QtQuick
import QtQuick.Controls

// An item's icon, whichever way it names it: a picture from the icon theme or
// a file, characters to show as they are (an emoji, a glyph from Omarchy's
// menu), or one of Bonito's line icons.
Item {
    id: root

    property string icon: ""
    property real size: 32
    property color color: theme.foreground

    implicitWidth: size
    implicitHeight: size

    readonly property string picture: icons.source(icon)
    readonly property bool characters: icon.startsWith("text:")

    Image {
        anchors.fill: parent
        visible: root.picture !== ""
        source: root.picture
        // Twice the size it is shown at, so it stays sharp on a dense screen.
        sourceSize: Qt.size(root.size * 2, root.size * 2)
        fillMode: Image.PreserveAspectFit
        // A photo from the clipboard history is decoded off the GUI thread.
        asynchronous: root.picture.startsWith("file:")
    }

    Label {
        anchors.centerIn: parent
        visible: root.characters
        text: root.characters ? root.icon.substring(5) : ""
        color: root.color
        font.family: icons.glyphFont
        font.pixelSize: Math.round(root.size * 0.72)
    }

    Glyph {
        anchors.centerIn: parent
        visible: root.picture === "" && !root.characters
        width: Math.round(root.size * 0.8)
        height: width
        name: root.icon.startsWith("glyph:") ? root.icon.substring(6) : "app"
        color: root.color
    }
}
