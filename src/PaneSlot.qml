import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One part of the sentence: the subject, the action, or the target. It shows
// what is picked there, and in Text Mode it is where the text is typed.
Rectangle {
    id: slot

    // This slot's entry in launcher.panes.
    required property var pane
    required property int number

    readonly property bool focused: launcher.pane === number && launcher.mode !== "combo"
    readonly property alias editor: editor

    implicitHeight: 76
    radius: theme.radius
    color: focused ? theme.colors.selection : "transparent"
    border.width: focused ? 2 : 1
    border.color: focused ? theme.accent : theme.colors.selection

    TapHandler { onTapped: launcher.focusPane(slot.number) }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 14
        spacing: 12

        ItemIcon {
            Layout.alignment: Qt.AlignVCenter
            visible: slot.pane.editing || slot.pane.title !== ""
            icon: slot.pane.editing ? "glyph:text" : slot.pane.icon
            size: 40
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 2

            Label {
                objectName: "title" + slot.number
                Layout.fillWidth: true
                visible: !slot.pane.editing && slot.pane.title !== ""
                text: launcher.highlighted(slot.pane.title, slot.pane.positions, theme.accent)
                textFormat: Text.StyledText
                elide: Text.ElideRight
                font.pixelSize: 18
            }

            Label {
                Layout.fillWidth: true
                visible: !slot.pane.editing && slot.pane.title === ""
                text: slot.pane.placeholder
                color: theme.foreground
                opacity: 0.5
                elide: Text.ElideRight
                font.pixelSize: 18
            }

            // Text Mode: the slot turns into the place to type.
            TextEdit {
                id: editor
                objectName: "editor" + slot.number
                Layout.fillWidth: true
                Layout.maximumHeight: 48
                visible: slot.pane.editing
                clip: true
                wrapMode: TextEdit.Wrap
                color: theme.foreground
                selectionColor: theme.accent
                selectedTextColor: theme.accentForeground
                font.pixelSize: 18
                // The launcher has the first word on every key: Return runs
                // the command, Tab changes slots; the rest is typing.
                Keys.onPressed: (event) => { event.accepted = launcher.key(event.key, event.modifiers, event.text) }
                onTextChanged: if (slot.focused && slot.pane.editing) launcher.setText(text)

                Label {
                    visible: editor.text === ""
                    text: slot.pane.placeholder
                    color: theme.foreground
                    opacity: 0.5
                    font: editor.font
                }

                Connections {
                    target: launcher
                    function onTextReset() {
                        if (editor.text !== slot.pane.text) {
                            editor.text = slot.pane.text
                            editor.cursorPosition = editor.length
                        }
                    }
                    // A slot not being typed in shows the text the launcher
                    // put there, such as what a search was offered for.
                    function onChanged() {
                        const text = launcher.panes[slot.number].text
                        if (!slot.focused && editor.text !== text) {
                            editor.text = text
                            editor.cursorPosition = editor.length
                        }
                    }
                }
            }

            Label {
                objectName: "detail" + slot.number
                Layout.fillWidth: true
                visible: text !== ""
                // Under typed text: what it works out to. Otherwise where
                // the item is from, or the hidden key that matched.
                text: slot.pane.editing ? (slot.pane.result !== "" ? "= " + slot.pane.result : "") : slot.pane.subtitle
                color: slot.pane.editing ? theme.accent : theme.foreground
                opacity: slot.pane.editing ? 1 : 0.6
                elide: Text.ElideMiddle
                font.pixelSize: 12
            }
        }

        // How many more subjects the comma has collected.
        Rectangle {
            Layout.alignment: Qt.AlignVCenter
            visible: slot.pane.count > 0
            implicitWidth: more.implicitWidth + 14
            implicitHeight: more.implicitHeight + 6
            radius: Math.min(4, theme.radius)
            color: theme.accent

            Label {
                id: more
                anchors.centerIn: parent
                text: "+" + slot.pane.count
                color: theme.accentForeground
                font.pixelSize: 12
                font.bold: true
            }
        }
    }
}
