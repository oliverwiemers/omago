import QtQuick

// Keycaps for a shortcut, one per word of `keys` ("Ctrl K").
Item {
    id: hint

    property string keys: ""
    property color color: "white"
    property real unit: 1
    property int pixelSize: Math.round(11 * hint.unit)

    implicitWidth: caps.implicitWidth
    implicitHeight: caps.implicitHeight
    width: implicitWidth
    height: implicitHeight

    // A shortcut reads "Ctrl K" in every language, as the keyboard has it.
    // Only the caps inside are kept left to right: the hint itself is
    // placed as everything else is, mirrored in a right-to-left language.
    Row {
        id: caps
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true
        spacing: Math.max(2, Math.round(3 * hint.unit))

        Repeater {
            model: hint.keys ? hint.keys.split(" ") : []

            Rectangle {
                required property string modelData
                height: label.implicitHeight + Math.round(4 * hint.unit)
                width: Math.max(height, label.implicitWidth + Math.round(10 * hint.unit))
                radius: Math.min(4, theme.radius)
                color: Qt.alpha(hint.color, 0.1)

                Text {
                    id: label
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    text: parent.modelData
                    color: hint.color
                    opacity: 0.75
                    font.pixelSize: hint.pixelSize
                }
            }
        }
    }
}
