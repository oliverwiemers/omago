import QtQuick

// One of a command's arguments, beside the search field: typed, typed
// hidden as a password, or picked from a list with ← → (or ↑ ↓, or the
// first letter of a choice).
Rectangle {
    id: pill

    property real unit: 1
    function px(v) { return Math.round(v * pill.unit) }

    property var argument: ({})
    property string value: ""
    property bool focused: false

    signal edited(string value)
    signal back()
    signal cycle(int step)
    signal picked()
    // The keys every field shares (Ctrl+K and the like), for the window.
    signal fieldKey(var event)

    readonly property bool dropdown: pill.argument.type === "dropdown"
    readonly property string choice: {
        for (const option of (pill.argument.options || []))
            if (option.value === pill.value)
                return option.title
        return ""
    }

    function takeFocus() {
        if (pill.dropdown)
            picker.forceActiveFocus()
        else
            input.forceActiveFocus()
    }

    // The next choice whose title starts with the letter typed.
    function jump(letter) {
        const options = pill.argument.options || []
        let start = 0
        for (let i = 0; i < options.length; ++i)
            if (options[i].value === pill.value)
                start = i + 1
        for (let k = 0; k < options.length; ++k) {
            const option = options[(start + k) % options.length]
            if (option.title.toLowerCase().startsWith(letter.toLowerCase())) {
                pill.edited(option.value)
                return true
            }
        }
        return false
    }

    readonly property real contentWidth: pill.dropdown ? pickerRow.implicitWidth
                                                       : Math.max(input.contentWidth, hint.implicitWidth)
    width: Math.max(pill.px(64), Math.min(pill.px(160), pill.contentWidth + pill.px(20)))
    height: pill.px(28)
    radius: Math.min(6, theme.radius)
    color: Qt.alpha(theme.foreground, pill.focused ? 0.1 : 0.05)
    border.width: 1
    border.color: pill.focused ? theme.accent : Qt.alpha(theme.foreground, pill.argument.required ? 0.25 : 0.12)

    MouseArea {
        anchors.fill: parent
        onClicked: pill.picked()
    }

    TextInput {
        id: input
        visible: !pill.dropdown
        anchors.fill: parent
        anchors.leftMargin: pill.px(10)
        anchors.rightMargin: pill.px(10)
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: TextInput.AlignLeft
        clip: true
        color: theme.foreground
        selectionColor: Qt.alpha(theme.accent, 0.35)
        selectedTextColor: theme.foreground
        font.pixelSize: pill.px(14)
        echoMode: pill.argument.type === "password" ? TextInput.Password : TextInput.Normal
        Component.onCompleted: text = pill.value
        onTextEdited: pill.edited(text)
        Keys.onPressed: (event) => {
            pill.fieldKey(event)
            if (!event.accepted && event.key === Qt.Key_Backspace && input.text.length === 0) {
                pill.back()
                event.accepted = true
            }
        }

        Text {
            id: hint
            anchors.fill: parent
            visible: input.text.length === 0
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            text: pill.argument.placeholder || ""
            color: theme.foreground
            opacity: pill.argument.required ? 0.5 : 0.35
            font: input.font
            elide: Text.ElideRight
        }
    }

    // The text follows the value when it changes from elsewhere (cleared
    // after a run, filled by `omago run --arg`).
    onValueChanged: {
        if (!pill.dropdown && input.text !== pill.value)
            input.text = pill.value
    }

    Item {
        id: picker
        visible: pill.dropdown
        anchors.fill: parent
        Keys.onPressed: (event) => {
            const plain = !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
            if (plain && (event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
                pill.cycle(event.key === Qt.Key_Left ? -1 : 1)
                event.accepted = true
            } else if (plain && event.key === Qt.Key_Backspace) {
                pill.back()
                event.accepted = true
            } else if (plain && event.text.length === 1 && event.text.trim().length === 1) {
                event.accepted = pill.jump(event.text)
            } else {
                pill.fieldKey(event)
            }
        }

        // The arrows say ← → change it; they stay in that order in a
        // language read right to left, as the keys do.
        Row {
            id: pickerRow
            anchors.centerIn: parent
            LayoutMirroring.enabled: false
            spacing: pill.px(6)
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: pill.focused
                textFormat: Text.PlainText
                text: "‹"
                color: theme.accent
                font.pixelSize: pill.px(15)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, pill.px(160) - pill.px(48))
                textFormat: Text.PlainText
                text: pill.choice || pill.argument.placeholder || ""
                elide: Text.ElideRight
                color: theme.foreground
                opacity: pill.choice ? 1 : (pill.argument.required ? 0.5 : 0.35)
                font.pixelSize: pill.px(14)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: pill.focused
                textFormat: Text.PlainText
                text: "›"
                color: theme.accent
                font.pixelSize: pill.px(15)
            }
        }
    }
}
