import QtQuick

// One line of the list: a section heading, an icon with a title, a subtitle
// and what it is, the calculator's card, or a line of Emoji & Symbols' grid. Text from outside (names,
// titles) is always plain text.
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
    required property string questionCaption
    required property string answerCaption
    required property string swatch
    required property var cells

    property bool selected: false
    // A grid line's selected cell, or -1.
    property int selectedColumn: -1
    property real unit: 1

    signal hovered(int index)
    signal clicked(int index)
    signal cellHovered(int index, int column)
    signal cellClicked(int index, int column)

    readonly property bool isSection: row.kind === "section"
    readonly property bool isCalculator: row.kind === "calculator"
    readonly property bool isGrid: row.kind === "grid"
    function px(v) { return Math.round(v * row.unit) }

    // Emoji::Columns cells to a line, placed from the side the language
    // starts on.
    readonly property int columns: 8
    readonly property real cellWidth: row.width / row.columns
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    function cellX(column) { return (row.rightToLeft ? row.columns - 1 - column : column) * row.cellWidth }
    function columnAt(x) {
        const column = Math.floor(x / row.cellWidth)
        return Math.max(0, Math.min((row.cells || []).length - 1, row.rightToLeft ? row.columns - 1 - column : column))
    }

    width: ListView.view ? ListView.view.width : 0
    height: row.isSection ? row.px(30) : row.isCalculator ? row.px(118)
          : row.isGrid ? Math.round(row.cellWidth * 0.86) : row.px(42)

    // A tile per emoji, the selected one filled and outlined.
    Repeater {
        model: row.isGrid ? row.cells : []
        delegate: Rectangle {
            id: cell
            required property string modelData
            required property int index
            readonly property bool current: row.selected && cell.index === row.selectedColumn
            objectName: cell.current ? "selectedCell" : ""
            x: row.cellX(cell.index) + row.px(3)
            y: row.px(3)
            width: row.cellWidth - row.px(6)
            height: row.height - row.px(6)
            radius: theme.radius
            color: cell.current ? Qt.alpha(theme.foreground, 0.12) : Qt.alpha(theme.foreground, 0.04)
            border.width: cell.current ? Math.max(1, row.px(2)) : 0
            border.color: theme.accent
            Text {
                anchors.centerIn: parent
                textFormat: Text.PlainText
                text: cell.modelData
                font.pixelSize: Math.round(cell.height * 0.5)
            }
        }
    }
    MouseArea {
        visible: row.isGrid
        anchors.fill: parent
        hoverEnabled: true
        onPositionChanged: (mouse) => row.cellHovered(row.index, row.columnAt(mouse.x))
        onClicked: (mouse) => row.cellClicked(row.index, row.columnAt(mouse.x))
    }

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

    // The calculator: the question on one side, the answer on the other,
    // each with what it is, and an arrow between them.
    Loader {
        active: row.isCalculator
        anchors.fill: parent
        sourceComponent: Rectangle {
            objectName: "calculatorCard"
            radius: theme.radius
            color: row.selected ? Qt.alpha(theme.foreground, 0.08) : Qt.alpha(theme.foreground, 0.04)
            border.width: 1
            border.color: Qt.alpha(theme.foreground, row.selected ? 0 : 0.08)

            component Side: Item {
                id: side
                property string text
                property string caption
                property string swatch
                property bool answer: false

                width: parent.width / 2 - row.px(20)
                anchors.top: parent.top
                anchors.bottom: parent.bottom

                Column {
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: side.caption.length > 0 ? 0 : -row.px(2)
                    width: side.width - row.px(24)
                    spacing: row.px(8)

                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: row.px(8)
                        Rectangle {
                            objectName: side.answer ? "swatch" : "questionSwatch"
                            visible: side.swatch.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            width: row.px(18)
                            height: row.px(18)
                            radius: width / 2
                            color: side.swatch || "transparent"
                            border.width: 1
                            border.color: Qt.alpha(theme.foreground, 0.25)
                        }
                        Text {
                            objectName: side.answer ? "answer" : "question"
                            width: Math.min(implicitWidth, side.width - row.px(24) - (side.swatch.length > 0 ? row.px(26) : 0))
                            textFormat: Text.PlainText
                            horizontalAlignment: Text.AlignHCenter
                            text: side.text
                            color: side.answer && row.selected ? theme.accent : theme.foreground
                            font.pixelSize: row.px(21)
                            font.weight: side.answer ? Font.DemiBold : Font.Normal
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: row.px(12)
                            elide: Text.ElideRight
                        }
                    }

                    Rectangle {
                        visible: side.caption.length > 0
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.min(captionText.implicitWidth + row.px(16), parent.width)
                        height: captionText.implicitHeight + row.px(6)
                        radius: height / 2
                        color: Qt.alpha(theme.foreground, 0.08)
                        Text {
                            id: captionText
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, parent.width - row.px(16))
                            textFormat: Text.PlainText
                            horizontalAlignment: Text.AlignHCenter
                            text: side.caption
                            color: theme.foreground
                            opacity: 0.7
                            font.pixelSize: row.px(11)
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            Side {
                anchors.left: parent.left
                text: row.subtitle
                caption: row.questionCaption
            }
            Side {
                anchors.right: parent.right
                text: row.title
                caption: row.answerCaption
                swatch: row.swatch
                answer: true
            }

            Rectangle {
                anchors.centerIn: parent
                width: row.px(28)
                height: row.px(28)
                radius: width / 2
                color: Qt.alpha(theme.foreground, 0.08)
                Text {
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    // From the question to the answer, whichever way the
                    // language reads.
                    text: Qt.application.layoutDirection === Qt.RightToLeft ? "←" : "→"
                    color: theme.foreground
                    opacity: 0.7
                    font.pixelSize: row.px(13)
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

    Rectangle {
        visible: !row.isSection && !row.isCalculator && !row.isGrid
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
            // Beside the title in every language, whatever its own script.
            horizontalAlignment: Text.AlignLeft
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
