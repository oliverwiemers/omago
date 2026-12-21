import QtQuick

// A question before something that can't be taken back: ↵ goes ahead, Esc
// doesn't.
Item {
    id: alert

    property real unit: 1
    function px(v) { return Math.round(v * alert.unit) }

    Rectangle {
        anchors.fill: parent
        radius: theme.radius
        color: Qt.alpha(theme.background, 0.7)
        // Clicks don't reach the list behind.
        MouseArea { anchors.fill: parent }
    }

    Rectangle {
        id: box
        objectName: "alert"
        anchors.centerIn: parent
        width: Math.min(alert.px(380), parent.width - alert.px(40))
        height: column.implicitHeight + alert.px(36)
        radius: theme.radius
        color: theme.background
        border.width: 1
        border.color: Qt.alpha(theme.foreground, 0.2)

        Column {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: alert.px(18)
            spacing: alert.px(10)

            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                textFormat: Text.PlainText
                text: launcher.alertTitle
                wrapMode: Text.Wrap
                color: theme.foreground
                font.pixelSize: alert.px(15)
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                textFormat: Text.PlainText
                text: launcher.alertMessage
                wrapMode: Text.Wrap
                color: theme.foreground
                opacity: 0.75
                font.pixelSize: alert.px(13)
            }
            Item { width: 1; height: alert.px(4) }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: alert.px(10)

                Rectangle {
                    width: Math.max(alert.px(120), cancelRow.implicitWidth + alert.px(24))
                    height: alert.px(34)
                    radius: Math.min(6, theme.radius)
                    color: Qt.alpha(theme.foreground, 0.08)
                    Row {
                        id: cancelRow
                        anchors.centerIn: parent
                        spacing: alert.px(8)
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            textFormat: Text.PlainText
                            text: qsTr("Cancel")
                            color: theme.foreground
                            font.pixelSize: alert.px(13)
                        }
                        KeyHint {
                            anchors.verticalCenter: parent.verticalCenter
                            keys: "Esc"
                            color: theme.foreground
                            unit: alert.unit
                        }
                    }
                    MouseArea { anchors.fill: parent; onClicked: launcher.cancelAlert() }
                }
                Rectangle {
                    width: Math.max(alert.px(120), primaryRow.implicitWidth + alert.px(24))
                    height: alert.px(34)
                    radius: Math.min(6, theme.radius)
                    color: launcher.alertDestructive ? theme.colors.red : theme.accent
                    Row {
                        id: primaryRow
                        anchors.centerIn: parent
                        spacing: alert.px(8)
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            textFormat: Text.PlainText
                            text: launcher.alertPrimary
                            color: launcher.alertDestructive ? theme.background : theme.accentForeground
                            font.pixelSize: alert.px(13)
                            font.weight: Font.DemiBold
                        }
                        KeyHint {
                            anchors.verticalCenter: parent.verticalCenter
                            keys: "↵"
                            color: launcher.alertDestructive ? theme.background : theme.accentForeground
                            unit: alert.unit
                        }
                    }
                    MouseArea { anchors.fill: parent; onClicked: launcher.confirmAlert() }
                }
            }
        }
    }
}
