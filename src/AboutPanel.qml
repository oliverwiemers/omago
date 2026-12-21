import QtQuick

// What the selected row is and where it comes from (Ctrl+Shift+K).
Rectangle {
    id: panel

    property real unit: 1
    function px(v) { return Math.round(v * panel.unit) }

    width: panel.px(420)
    height: Math.min(content.implicitHeight + panel.px(20), maximumHeight)
    property int maximumHeight: panel.px(360)
    radius: theme.radius
    color: theme.background
    border.width: 1
    border.color: Qt.alpha(theme.foreground, 0.18)
    clip: true

    Flickable {
        anchors.fill: parent
        anchors.margins: panel.px(10)
        contentHeight: content.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        Column {
            id: content
            width: parent.width
            spacing: panel.px(6)

            Text {
                width: parent.width
                bottomPadding: panel.px(4)
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignLeft
                text: launcher.panelTitle
                elide: Text.ElideRight
                color: theme.foreground
                font.pixelSize: panel.px(14)
                font.weight: Font.DemiBold
            }

            Repeater {
                model: launcher.aboutItems

                Item {
                    id: line
                    required property var modelData
                    width: content.width
                    height: Math.max(label.implicitHeight, value.implicitHeight)

                    Text {
                        id: label
                        width: panel.px(110)
                        anchors.left: parent.left
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        text: line.modelData.label
                        elide: Text.ElideRight
                        color: theme.foreground
                        opacity: 0.55
                        font.pixelSize: panel.px(12)
                    }
                    Text {
                        id: value
                        anchors.left: label.right
                        anchors.leftMargin: panel.px(10)
                        anchors.right: parent.right
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        text: line.modelData.value
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        color: theme.foreground
                        font.pixelSize: panel.px(12)
                    }
                }
            }
        }
    }
}
