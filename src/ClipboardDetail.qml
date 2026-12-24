import QtQuick

// Clipboard History's detail pane: the entry as it is (its text, picture or
// colour) above, then what is known about it. Text from the clipboard is
// always plain text.
Item {
    id: pane

    property var detail: ({})
    property real unit: 1
    function px(v) { return Math.round(v * pane.unit) }

    readonly property var info: pane.detail.info || []
    readonly property bool hasImage: (pane.detail.image || "") !== ""
    readonly property bool hasColor: (pane.detail.color || "") !== ""
    // A file with nothing to show: its type's icon, large.
    readonly property bool hasIcon: !hasImage && !hasColor && (pane.detail.text || "") === ""
                                    && (pane.detail.icon || "") !== ""

    Rectangle {
        id: preview
        objectName: "clipboardPreview"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: infoBox.top
        anchors.margins: pane.px(16)
        anchors.bottomMargin: pane.px(12)
        radius: Math.min(6, theme.radius)
        color: Qt.alpha(theme.foreground, 0.04)
        border.width: 1
        border.color: Qt.alpha(theme.foreground, 0.1)
        clip: true

        Image {
            objectName: "fileIcon"
            visible: pane.hasIcon
            anchors.centerIn: parent
            width: pane.px(64)
            height: pane.px(64)
            // Its own address at its own size, so it isn't the row's small
            // picture blown up; never drawn larger than the theme has it.
            source: pane.hasIcon ? icons.source(pane.detail.icon, Math.round(width * Screen.devicePixelRatio)) : ""
            sourceSize.width: width * Screen.devicePixelRatio
            sourceSize.height: height * Screen.devicePixelRatio
            fillMode: Image.Pad
        }

        Text {
            objectName: "clipboardText"
            visible: !pane.hasImage && !pane.hasColor && !pane.hasIcon
            anchors.fill: parent
            anchors.margins: pane.px(12)
            textFormat: Text.PlainText
            // No alignment set: copied text starts where its own script starts, so a command
            // stays left to right in Arabic and an Arabic line stays right to left in English.
            text: pane.detail.text || ""
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            elide: Text.ElideRight
            maximumLineCount: Math.max(1, Math.floor(height / Math.max(1, fontMetrics.lineSpacing)))
            color: theme.foreground
            font.pixelSize: pane.px(12)
            FontMetrics { id: fontMetrics; font.pixelSize: pane.px(12) }
        }

        Image {
            objectName: "clipboardImage"
            visible: pane.hasImage
            anchors.fill: parent
            anchors.margins: pane.px(8)
            source: pane.detail.image || ""
            asynchronous: true
            fillMode: Image.PreserveAspectFit
            sourceSize.width: width * Screen.devicePixelRatio
            sourceSize.height: height * Screen.devicePixelRatio
            // Pictures don't turn round for right to left.
            mirror: false
        }

        Column {
            visible: pane.hasColor
            anchors.centerIn: parent
            spacing: pane.px(10)
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: pane.px(96)
                height: pane.px(96)
                radius: Math.min(8, theme.radius)
                color: pane.hasColor ? pane.detail.color : "transparent"
                border.width: 1
                border.color: Qt.alpha(theme.foreground, 0.2)
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                textFormat: Text.PlainText
                text: pane.detail.color || ""
                color: theme.foreground
                font.pixelSize: pane.px(13)
            }
        }
    }

    Column {
        id: infoBox
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: pane.px(16)
        anchors.bottomMargin: pane.px(12)
        spacing: pane.px(5)

        Text {
            width: parent.width
            bottomPadding: pane.px(2)
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignLeft
            text: qsTr("Information")
            color: theme.foreground
            opacity: 0.55
            font.pixelSize: pane.px(11)
            font.weight: Font.DemiBold
        }

        Repeater {
            model: pane.info

            Item {
                id: line
                required property var modelData
                width: infoBox.width
                height: Math.max(label.implicitHeight, value.implicitHeight)

                Text {
                    id: label
                    anchors.left: parent.left
                    width: Math.min(implicitWidth, parent.width * 0.45)
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignLeft
                    text: line.modelData.label
                    elide: Text.ElideRight
                    color: theme.foreground
                    opacity: 0.6
                    font.pixelSize: pane.px(12)
                }
                Text {
                    id: value
                    anchors.right: parent.right
                    anchors.left: label.right
                    anchors.leftMargin: pane.px(12)
                    // The value keeps to the far side in either direction.
                    horizontalAlignment: Text.AlignRight
                    textFormat: Text.PlainText
                    text: line.modelData.value
                    elide: Text.ElideRight
                    color: theme.foreground
                    font.pixelSize: pane.px(12)
                }
            }
        }
    }
}
