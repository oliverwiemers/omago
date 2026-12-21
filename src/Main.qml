import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The launcher: a card over the whole screen. Where the window is and when
// it shows is the Surface's (C++); this is the card and its keys.
ApplicationWindow {
    id: win
    width: 1280
    height: 800
    // The Surface maps the window; QML never shows it by itself.
    visible: false
    title: "Omago"
    flags: Qt.FramelessWindowHint
    // As a layer over the desktop only the card is drawn. Anywhere else (the
    // offscreen look) a made-up backdrop stands in for the desktop.
    color: "transparent"

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Every size follows the shell's text size and the zoom setting.
    readonly property real unit: theme.textSize / 12 * launcher.zoom
    function px(v) { return Math.round(v * win.unit) }
    readonly property int margin: win.px(16)
    readonly property int cardWidth: Math.min(win.px(750), win.width - 2 * win.margin)
    readonly property int fullHeight: Math.min(win.px(475), win.height - 2 * win.margin)
    readonly property int headerHeight: win.px(66)
    readonly property int footerHeight: win.px(42)

    // Hidden is not closed: the daemon stays for the next keypress.
    onClosing: (close) => {
        close.accepted = false
        launcher.hide()
    }

    Connections {
        target: launcher
        // A query reset from C++ reaches the field; typing goes the other way.
        function onQueryChanged() {
            if (search.text !== launcher.query)
                search.text = launcher.query
        }
        function onShownChanged() {
            if (launcher.shown)
                search.forceActiveFocus()
        }
        function onSelectedChanged() {
            if (launcher.selected >= 0)
                list.positionViewAtIndex(launcher.selected, ListView.Contain)
        }
    }

    Shortcut { sequence: "Escape"; onActivated: launcher.escape() }
    Shortcut { sequence: "Up"; onActivated: launcher.move(-1) }
    Shortcut { sequence: "Down"; onActivated: launcher.move(1) }
    Shortcut { sequence: "PgUp"; onActivated: launcher.move(-8) }
    Shortcut { sequence: "PgDown"; onActivated: launcher.move(8) }
    Shortcut { sequences: ["Return", "Enter"]; onActivated: launcher.activate() }

    // The made-up desktop behind the card in the offscreen look.
    Rectangle {
        anchors.fill: parent
        visible: !overlay
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.darker(theme.colors.blue, theme.light ? 1.0 : 2.4) }
            GradientStop { position: 1; color: Qt.darker(theme.colors.magenta, theme.light ? 1.1 : 3.0) }
        }
    }

    // A click beside the card dismisses it.
    MouseArea {
        anchors.fill: parent
        onClicked: launcher.clickedOutside()
    }

    // Right-to-left languages mirror the card; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        Rectangle {
            id: card
            objectName: "card"
            width: win.cardWidth
            height: launcher.compact ? win.headerHeight + 2 : win.fullHeight
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(win.margin, Math.min(Math.round(win.height / 4), win.height - win.fullHeight - win.margin))
            radius: theme.radius
            color: theme.background
            border.width: 1
            border.color: Qt.alpha(theme.foreground, 0.15)
            clip: true

            MouseArea {
                anchors.fill: parent
                onClicked: search.forceActiveFocus()
            }

            Item {
                id: cardHeader
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 1
                height: win.headerHeight

                Image {
                    id: logo
                    width: win.px(22)
                    height: win.px(22)
                    anchors.left: parent.left
                    anchors.leftMargin: win.px(20)
                    anchors.verticalCenter: parent.verticalCenter
                    source: "qrc:/omago.svg"
                    sourceSize.width: width * Screen.devicePixelRatio
                    sourceSize.height: height * Screen.devicePixelRatio
                }

                // A TextInput, so input-method commits (fcitx5, dictation)
                // reach the query as well as keys do. It keeps the focus while
                // the card is still transparent, so keys typed right after
                // the hotkey land here.
                TextInput {
                    id: search
                    objectName: "search"
                    anchors.left: logo.right
                    anchors.leftMargin: win.px(14)
                    anchors.right: parent.right
                    anchors.rightMargin: win.px(20)
                    anchors.verticalCenter: parent.verticalCenter
                    focus: true
                    clip: true
                    color: theme.foreground
                    selectionColor: Qt.alpha(theme.accent, 0.35)
                    selectedTextColor: theme.foreground
                    font.pixelSize: win.px(18)
                    onTextEdited: launcher.query = text

                    Text {
                        anchors.fill: parent
                        visible: search.text.length === 0
                        textFormat: Text.PlainText
                        text: qsTr("Search for apps and commands…")
                        color: theme.foreground
                        opacity: 0.45
                        font: search.font
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    visible: !launcher.compact
                    color: Qt.alpha(theme.foreground, 0.12)
                }
            }

            ListView {
                id: list
                objectName: "rows"
                visible: !launcher.compact
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: cardHeader.bottom
                anchors.bottom: cardFooter.top
                anchors.margins: win.px(8)
                clip: true
                model: launcher.rows
                reuseItems: true
                boundsBehavior: Flickable.StopAtBounds

                delegate: ResultRow {
                    unit: win.unit
                    selected: index === launcher.selected
                    onHovered: (i) => launcher.select(i)
                    onClicked: (i) => {
                        launcher.select(i)
                        launcher.activate()
                    }
                }
            }

            Text {
                anchors.centerIn: list
                visible: !launcher.compact && list.count === 0
                textFormat: Text.PlainText
                text: qsTr("No results")
                color: theme.foreground
                opacity: 0.55
                font.pixelSize: win.px(14)
            }

            Rectangle {
                id: cardFooter
                visible: !launcher.compact
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 1
                height: win.footerHeight
                color: Qt.alpha(theme.foreground, 0.04)
                // The card's corners clip the footer's.
                bottomLeftRadius: Math.max(0, theme.radius - 1)
                bottomRightRadius: Math.max(0, theme.radius - 1)

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: Qt.alpha(theme.foreground, 0.12)
                }

                Row {
                    anchors.left: parent.left
                    anchors.leftMargin: win.px(16)
                    anchors.right: footerActions.left
                    anchors.rightMargin: win.px(16)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: win.px(8)

                    Image {
                        visible: !launcher.problem
                        anchors.verticalCenter: parent.verticalCenter
                        width: win.px(14)
                        height: win.px(14)
                        source: "qrc:/omago.svg"
                        sourceSize.width: width * Screen.devicePixelRatio
                        sourceSize.height: height * Screen.devicePixelRatio
                    }
                    // A mistake in config.toml, with its line, until it is fixed.
                    Text {
                        objectName: "status"
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth, parent.width - (launcher.problem ? 0 : win.px(22)))
                        textFormat: Text.PlainText
                        text: launcher.problem || "Omago"
                        color: launcher.problem ? theme.colors.red : theme.foreground
                        opacity: launcher.problem ? 1 : 0.6
                        elide: Text.ElideRight
                        font.pixelSize: win.px(12)
                    }
                }

                Row {
                    id: footerActions
                    anchors.right: parent.right
                    anchors.rightMargin: win.px(14)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: win.px(8)

                    Text {
                        objectName: "primaryAction"
                        visible: launcher.primaryAction.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        textFormat: Text.PlainText
                        text: launcher.primaryAction
                        color: theme.foreground
                        font.pixelSize: win.px(12)
                    }
                    KeyHint {
                        visible: launcher.primaryAction.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        keys: "↵"
                        color: theme.foreground
                        unit: win.unit
                    }
                    Rectangle {
                        visible: launcher.primaryAction.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1
                        height: win.px(14)
                        color: Qt.alpha(theme.foreground, 0.2)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        textFormat: Text.PlainText
                        text: qsTr("Actions")
                        color: theme.foreground
                        opacity: 0.7
                        font.pixelSize: win.px(12)
                    }
                    KeyHint {
                        anchors.verticalCenter: parent.verticalCenter
                        keys: "Ctrl K"
                        color: theme.foreground
                        unit: win.unit
                    }
                }
            }
        }
    }
}
