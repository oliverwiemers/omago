import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 680
    visible: launcher.shown
    title: "Bonito"
    flags: overlay ? Qt.FramelessWindowHint : Qt.Window
    // As a layer over the desktop the window is the whole screen, and only
    // the card in it is drawn.
    color: overlay ? "transparent" : theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property int rowHeight: 48
    // As many rows as fit under the slots, eight at most.
    readonly property int rows: Math.max(3, Math.min(8, Math.floor((height - card.y - 200) / rowHeight)))

    // Keys go to the text being typed in Text Mode and to the launcher itself
    // otherwise; either way the launcher decides what they do.
    function refocus() {
        if (help.opened)
            return
        if (launcher.editing)
            (slots.itemAt(launcher.pane) as PaneSlot).editor.forceActiveFocus()
        else
            keys.forceActiveFocus()
    }

    // Hidden is not closed: Bonito stays for the next keypress.
    onClosing: (close) => {
        close.accepted = false
        launcher.dismiss()
    }

    Connections {
        target: launcher
        function onChanged() { win.refocus() }
        function onShownChanged() { win.refocus() }
        function onHelpRequested() { help.open() }
    }

    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+W"; onActivated: launcher.dismiss() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: launcher.quit() }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        id: keys
        objectName: "keys"
        anchors.fill: parent
        focus: true
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        Keys.onPressed: (event) => { event.accepted = launcher.key(event.key, event.modifiers, event.text) }

        // The desktop behind, dimmed; a click on it puts the launcher away.
        Rectangle {
            anchors.fill: parent
            visible: overlay
            color: "black"
            opacity: 0.35

            TapHandler { onTapped: launcher.dismiss() }
        }

        Rectangle {
            id: card
            objectName: "card"
            width: Math.min(780, parent.width - 48)
            height: content.implicitHeight + 28
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(24, Math.min(180, Math.round(parent.height * 0.18)))
            radius: theme.radius
            color: theme.background
            border.width: 1
            border.color: theme.colors.selection

            // A click on the card is not a click on the desktop behind it.
            TapHandler {}

            ColumnLayout {
                id: content
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 14
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    uniformCellSizes: true

                    Repeater {
                        id: slots
                        model: 3

                        PaneSlot {
                            required property int index
                            objectName: "slot" + index
                            Layout.fillWidth: true
                            number: index
                            pane: launcher.panes[index]
                            visible: pane.shown
                        }
                    }
                }

                ListView {
                    id: list
                    objectName: "results"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(count, win.rows) * win.rowHeight
                    visible: launcher.listShown
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    highlightMoveDuration: 0
                    // No rows are made ahead of the visible ones: the list is
                    // replaced on every keystroke, and Qt logs a warning for
                    // each row it was still making when its model went away.
                    cacheBuffer: 0
                    model: launcher.results
                    currentIndex: launcher.index

                    delegate: Item {
                        id: row

                        required property int index
                        required property string title
                        required property string subtitle
                        required property string icon
                        required property var positions
                        required property string badge

                        width: ListView.view.width
                        height: win.rowHeight

                        Rectangle {
                            anchors.fill: parent
                            anchors.topMargin: 1
                            anchors.bottomMargin: 1
                            radius: Math.min(4, theme.radius)
                            color: row.ListView.isCurrentItem ? theme.colors.selection : "transparent"
                        }

                        TapHandler { onTapped: launcher.activate(row.index) }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            spacing: 12

                            ItemIcon {
                                Layout.alignment: Qt.AlignVCenter
                                icon: row.icon
                                size: 28
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                spacing: 0

                                Label {
                                    Layout.fillWidth: true
                                    text: launcher.highlighted(row.title, row.positions, theme.accent)
                                    textFormat: Text.StyledText
                                    elide: Text.ElideRight
                                    font.pixelSize: 15
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: row.subtitle !== ""
                                    text: row.subtitle
                                    opacity: 0.6
                                    elide: Text.ElideMiddle
                                    font.pixelSize: 12
                                }
                            }

                            // The key that runs it, in Combo Mode.
                            Rectangle {
                                Layout.alignment: Qt.AlignVCenter
                                visible: row.badge !== ""
                                implicitWidth: Math.max(26, key.implicitWidth + 14)
                                implicitHeight: 26
                                radius: Math.min(4, theme.radius)
                                color: "transparent"
                                border.width: 1
                                border.color: theme.accent

                                Label {
                                    id: key
                                    anchors.centerIn: parent
                                    text: row.badge
                                    color: theme.accent
                                    font.bold: true
                                }
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        objectName: "mode"
                        text: launcher.mode === "text" ? qsTr("Text") : launcher.mode === "combo" ? qsTr("Combo") : qsTr("Fuzzy")
                        color: theme.accent
                        font.pixelSize: 12
                        font.bold: true
                    }

                    Label {
                        visible: launcher.crumbs !== ""
                        text: launcher.crumbs
                        opacity: 0.8
                        elide: Text.ElideMiddle
                        font.pixelSize: 12
                        Layout.maximumWidth: 260
                    }

                    // What went wrong, said where it happened.
                    Label {
                        objectName: "status"
                        Layout.fillWidth: true
                        text: launcher.busy ? qsTr("Running…") : launcher.status
                        color: launcher.failed ? theme.colors.red : theme.foreground
                        opacity: launcher.failed ? 1 : 0.8
                        elide: Text.ElideRight
                        font.pixelSize: 12
                    }

                    // What Return and Ctrl+Return do now, while nothing
                    // else needs saying.
                    Repeater {
                        model: launcher.status === "" && !launcher.busy
                               ? [{ keys: "↵", action: launcher.returnHint },
                                  { keys: "Ctrl+↵", action: launcher.alternativeHint }].filter(hint => hint.action !== "")
                               : []

                        Label {
                            required property var modelData
                            objectName: "hint"
                            text: "<b>" + modelData.keys + "</b>  " + modelData.action.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                            textFormat: Text.StyledText
                            opacity: 0.6
                            elide: Text.ElideRight
                            font.pixelSize: 12
                            Layout.maximumWidth: 220
                        }
                    }

                    Label {
                        text: qsTr("F1 Shortcuts")
                        opacity: 0.5
                        font.pixelSize: 12
                    }
                }
            }
        }

        // Large Type: a number or a line of text across the whole screen, to
        // read from the other side of the room. Any key puts it away.
        Rectangle {
            objectName: "largeType"
            anchors.fill: parent
            visible: launcher.largeType !== ""
            color: theme.background
            opacity: overlay ? 0.94 : 1

            TapHandler { onTapped: launcher.dismiss() }

            Label {
                anchors.centerIn: parent
                width: parent.width * 0.9
                height: parent.height * 0.8
                text: launcher.largeType
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                wrapMode: Text.Wrap
                fontSizeMode: Text.Fit
                minimumPixelSize: 24
                font.pixelSize: 220
                font.bold: true
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        onClosed: win.refocus()
        // Material's own dimming is a pale wash, which on a dark theme
        // lights the window up; this one fades it into its background.
        Overlay.modal: Rectangle { color: Qt.alpha(theme.background, 0.8) }
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        GridLayout {
            id: shortcuts
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            readonly property var entries: [
                { keys: "Return", action: qsTr("Run, or go on to the target") },
                { keys: "Ctrl+Return", action: qsTr("Run the second action") },
                { keys: "Tab", action: qsTr("Next part of the command") },
                { keys: "↑ ↓", action: qsTr("Move in the list") },
                { keys: "↑", action: qsTr("With nothing typed, the commands run lately") },
                { keys: "→ ←", action: qsTr("Into a folder or source, and back") },
                { keys: ",", action: qsTr("Add another subject") },
                { keys: ".", action: qsTr("Type text or a calculation") },
                { keys: "'", action: qsTr("Edit the selection as text") },
                { keys: "Backspace", action: qsTr("Clear, or step back") },
                { keys: "Esc", action: qsTr("Close") },
                { keys: "Ctrl+1 2 4", action: qsTr("Fuzzy, Text, Combo Mode") },
                { keys: "Ctrl+K", action: qsTr("Choose the action") },
                { keys: "Ctrl+G", action: qsTr("Take the selected text") },
                { keys: "Ctrl+V", action: qsTr("Take the clipboard") },
                { keys: "Ctrl+C", action: qsTr("Copy the selection") },
                { keys: "Ctrl+Shift+C", action: qsTr("Copy the command, for a key binding") },
                { keys: "Alt+1 … 9", action: qsTr("Run the result in that place") },
                { keys: "Alt+.", action: qsTr("Repeat the last action") },
                { keys: "Ctrl+R", action: qsTr("Read the sources again") },
                { keys: "F1", action: qsTr("Show or hide the shortcuts") },
                { keys: "Ctrl+Q", action: qsTr("Quit Bonito") }
            ]

            rows: Math.ceil(entries.length / 2)
            flow: GridLayout.TopToBottom
            columnSpacing: 36
            rowSpacing: 8

            Repeater {
                model: shortcuts.entries
                delegate: RowLayout {
                    required property var modelData
                    spacing: 16

                    Label {
                        Layout.preferredWidth: 96
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
