import QtQuick

// The actions of the selected row (Ctrl+K), filtered as you type, or a
// toast's actions (Ctrl+T). The keys reach it through the launcher, which
// knows a panel is open; this draws it and passes on what is typed.
Rectangle {
    id: panel

    property real unit: 1
    function px(v) { return Math.round(v * panel.unit) }

    readonly property bool filterable: launcher.panel === "actions"

    width: panel.px(360)
    height: Math.min(panelHeader.height + Math.max(list.contentHeight, panel.px(40)) + panel.px(12), maximumHeight)
    property int maximumHeight: panel.px(360)
    radius: theme.radius
    color: theme.background
    border.width: 1
    border.color: Qt.alpha(theme.foreground, 0.18)
    clip: true

    // Typing goes to the filter while the panel is open.
    function takeFocus() {
        if (panel.filterable)
            filter.forceActiveFocus()
    }

    Column {
        id: panelHeader
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: panel.px(6)

        Text {
            width: parent.width
            leftPadding: panel.px(8)
            rightPadding: panel.px(8)
            topPadding: panel.px(4)
            bottomPadding: panel.px(6)
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignLeft
            text: launcher.panelTitle
            elide: Text.ElideRight
            color: theme.foreground
            opacity: 0.6
            font.pixelSize: panel.px(11)
            font.weight: Font.DemiBold
        }

        TextInput {
            id: filter
            objectName: "panelFilter"
            visible: panel.filterable
            width: parent.width
            height: visible ? implicitHeight + panel.px(10) : 0
            leftPadding: panel.px(8)
            rightPadding: panel.px(8)
            verticalAlignment: TextInput.AlignVCenter
            clip: true
            color: theme.foreground
            selectionColor: Qt.alpha(theme.accent, 0.35)
            selectedTextColor: theme.foreground
            font.pixelSize: panel.px(13)
            horizontalAlignment: TextInput.AlignLeft
            text: launcher.panelFilter
            onTextEdited: launcher.panelFilter = text

            Text {
                anchors.fill: parent
                leftPadding: panel.px(8)
                visible: filter.text.length === 0
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Search actions…")
                color: theme.foreground
                opacity: 0.45
                font: filter.font
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        Rectangle {
            visible: panel.filterable
            width: parent.width
            height: 1
            color: Qt.alpha(theme.foreground, 0.12)
        }
    }

    ListView {
        id: list
        objectName: "panelItems"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: panelHeader.bottom
        anchors.bottom: parent.bottom
        anchors.margins: panel.px(6)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: launcher.panelItems
        currentIndex: launcher.panelSelected
        onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

        delegate: Item {
            id: action
            required property int index
            required property var modelData

            width: ListView.view.width
            height: panel.px(34) + (separator.visible ? panel.px(7) : 0)

            Rectangle {
                id: separator
                visible: action.modelData.separatorBefore
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.topMargin: panel.px(3)
                height: 1
                color: Qt.alpha(theme.foreground, 0.1)
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: panel.px(34)
                radius: theme.radius
                color: action.index === launcher.panelSelected ? Qt.alpha(theme.foreground, 0.08) : "transparent"

                Text {
                    id: glyph
                    anchors.left: parent.left
                    anchors.leftMargin: panel.px(10)
                    anchors.verticalCenter: parent.verticalCenter
                    width: panel.px(18)
                    horizontalAlignment: Text.AlignHCenter
                    textFormat: Text.PlainText
                    text: action.modelData.icon
                    color: theme.foreground
                    opacity: 0.8
                    font.family: action.modelData.icon === "\ue900" ? "omarchy" : icons.glyphFont
                    font.pixelSize: panel.px(13)
                }
                Text {
                    anchors.left: glyph.right
                    anchors.leftMargin: panel.px(10)
                    anchors.right: keys.left
                    anchors.rightMargin: panel.px(8)
                    anchors.verticalCenter: parent.verticalCenter
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignLeft
                    text: action.modelData.title
                    elide: Text.ElideRight
                    color: theme.foreground
                    font.pixelSize: panel.px(13)
                }
                KeyHint {
                    id: keys
                    anchors.right: parent.right
                    anchors.rightMargin: panel.px(8)
                    anchors.verticalCenter: parent.verticalCenter
                    keys: action.modelData.shortcut
                    color: theme.foreground
                    unit: panel.unit
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onPositionChanged: launcher.selectPanelItem(action.index)
                    onClicked: {
                        launcher.selectPanelItem(action.index)
                        launcher.activate()
                    }
                }
            }
        }
    }

    Text {
        anchors.centerIn: list
        visible: list.count === 0
        textFormat: Text.PlainText
        text: qsTr("No actions")
        color: theme.foreground
        opacity: 0.55
        font.pixelSize: panel.px(12)
    }
}
