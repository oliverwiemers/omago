import QtQuick

// One line of the list: a section heading, or an icon, a title, a subtitle
// and what it is. Text from outside (names, titles) is always plain text.
Item {
    id: row

    required property int index
    required property string kind
    required property string itemId
    required property string title
    required property string subtitle
    required property string icon
    required property string typeLabel
    required property string glyph
    required property string glyphFont
    required property string accessory
    required property bool checked
    required property bool disabled

    property bool selected: false
    property real unit: 1

    signal hovered(int index)
    signal clicked(int index)

    readonly property bool isSection: row.kind === "section"
    function px(v) { return Math.round(v * row.unit) }

    width: ListView.view ? ListView.view.width : 0
    height: row.isSection ? row.px(30) : row.px(42)

    Text {
        visible: row.isSection
        anchors.left: parent.left
        anchors.leftMargin: row.px(12)
        anchors.right: parent.right
        anchors.rightMargin: row.px(12)
        anchors.bottom: parent.bottom
        anchors.bottomMargin: row.px(6)
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignLeft
        text: row.title
        elide: Text.ElideRight
        color: theme.foreground
        opacity: 0.5
        font.pixelSize: row.px(11)
        font.weight: Font.DemiBold
    }

    Rectangle {
        visible: !row.isSection
        anchors.fill: parent
        radius: theme.radius
        color: row.selected ? Qt.alpha(theme.foreground, 0.08) : "transparent"
        opacity: row.disabled ? 0.5 : 1

        Item {
            id: iconBox
            width: row.px(22)
            height: row.px(22)
            anchors.left: parent.left
            anchors.leftMargin: row.px(12)
            anchors.verticalCenter: parent.verticalCenter

            Image {
                id: picture
                anchors.fill: parent
                // Keyed on whether there is an icon, not on visibility,
                // which turns false on every hide.
                source: icons.source(row.icon)
                visible: status === Image.Ready
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                retainWhileLoading: true
                sourceSize.width: width * Screen.devicePixelRatio
                sourceSize.height: height * Screen.devicePixelRatio
            }
            // A command's glyph from the icon font, as Omarchy's menu draws it.
            Text {
                anchors.centerIn: parent
                visible: !picture.visible && row.glyph.length > 0
                textFormat: Text.PlainText
                text: row.glyph
                color: theme.foreground
                font.family: row.glyphFont || icons.glyphFont
                font.pixelSize: row.glyphFont === "omarchy" ? row.px(14) : row.px(17)
            }
            // Without a picture or a glyph, the first letter in the accent.
            Rectangle {
                anchors.fill: parent
                visible: !picture.visible && row.glyph.length === 0
                         && (picture.source.toString() === "" || picture.status === Image.Error)
                radius: Math.min(4, theme.radius)
                color: Qt.alpha(theme.accent, 0.15)
                Text {
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    text: row.icon.startsWith("text:") ? row.icon.slice(5) : row.title.slice(0, 1).toUpperCase()
                    color: theme.accent
                    font.pixelSize: row.px(12)
                    font.weight: Font.DemiBold
                }
            }
        }

        Text {
            id: titleText
            anchors.left: iconBox.right
            anchors.leftMargin: row.px(12)
            anchors.verticalCenter: parent.verticalCenter
            // From the widths alone, never from x, which mirroring makes
            // depend on the width.
            width: Math.min(implicitWidth, parent.width - row.px(58) - trailing.implicitWidth - row.px(24))
            textFormat: Text.PlainText
            text: row.title
            color: theme.foreground
            elide: Text.ElideRight
            font.pixelSize: row.px(13)
        }

        Text {
            anchors.left: titleText.right
            anchors.leftMargin: row.px(10)
            anchors.right: trailing.left
            anchors.rightMargin: row.px(12)
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: row.subtitle
            color: theme.foreground
            opacity: 0.55
            elide: Text.ElideRight
            font.pixelSize: row.px(12)
        }

        Row {
            id: trailing
            anchors.right: parent.right
            anchors.rightMargin: row.px(12)
            anchors.verticalCenter: parent.verticalCenter
            spacing: row.px(8)

            // The alias, as a chip.
            Rectangle {
                objectName: "alias"
                visible: row.accessory.length > 0
                anchors.verticalCenter: parent.verticalCenter
                height: aliasText.implicitHeight + row.px(4)
                width: aliasText.implicitWidth + row.px(12)
                radius: Math.min(4, theme.radius)
                color: Qt.alpha(theme.accent, 0.15)
                Text {
                    id: aliasText
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    text: row.accessory
                    color: theme.accent
                    font.pixelSize: row.px(11)
                }
            }
            // A menu item that is on now, as Omarchy's menu marks it.
            Text {
                objectName: "checked"
                visible: row.checked
                anchors.verticalCenter: parent.verticalCenter
                textFormat: Text.PlainText
                text: "✓"
                color: theme.accent
                font.pixelSize: row.px(13)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                textFormat: Text.PlainText
                text: row.typeLabel
                color: theme.foreground
                opacity: 0.45
                font.pixelSize: row.px(12)
            }
        }

        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            onPositionChanged: row.hovered(row.index)
            onClicked: row.clicked(row.index)
        }
    }
}
