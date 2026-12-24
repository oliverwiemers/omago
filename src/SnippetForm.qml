import QtQuick
import QtQuick.Controls

// A snippet written in the window: its text and its keyword, and what can
// go in the text. Its name is typed in the search field above, which the
// window focuses itself; Tab goes name, text, keyword and round again.
Item {
    id: form

    property real unit: 1
    function px(v) { return Math.round(v * form.unit) }

    // The field that had the keyboard last ("name", "text" or "keyword"),
    // so the keyboard goes back to it after a panel or a hide.
    property string field: "name"
    // The window focuses the name, which lives in its search field.
    signal nameWanted()

    readonly property var order: ["name", "text", "keyword"]
    // One of its own fields has the keyboard.
    readonly property bool editing: textEdit.activeFocus || keywordInput.activeFocus

    // A view opens: its fields as it starts them.
    function load(values) {
        textEdit.text = values.text || ""
        keywordInput.text = values.keyword || ""
        textEdit.cursorPosition = textEdit.length
        flick.contentY = 0
        form.field = values.focus || "name"
    }

    function focusField(name) {
        form.field = name
        if (name === "text")
            textEdit.forceActiveFocus()
        else if (name === "keyword")
            keywordInput.forceActiveFocus()
        else
            form.nameWanted()
    }

    function cycle(step) {
        const at = form.order.indexOf(form.field)
        focusField(form.order[(at + step + form.order.length) % form.order.length])
    }

    // ↵ in the name goes on to the text; in the keyword it saves. In the
    // text it is a new line, and never reaches here.
    function enter() {
        if (form.field === "keyword")
            launcher.saveForm()
        else
            focusField("text")
    }

    function paste() {
        if (form.field === "keyword")
            keywordInput.paste()
        else
            textEdit.paste()
    }

    Rectangle {
        id: textFrame
        objectName: "snippetTextFrame"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: keywordRow.top
        anchors.bottomMargin: form.px(12)
        radius: Math.min(6, theme.radius)
        color: Qt.alpha(theme.foreground, 0.04)
        border.width: 1
        border.color: textEdit.activeFocus ? Qt.alpha(theme.accent, 0.7) : Qt.alpha(theme.foreground, 0.12)

        Flickable {
            id: flick
            anchors.fill: parent
            anchors.margins: form.px(12)
            contentWidth: width
            contentHeight: textEdit.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: flick.contentHeight > flick.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

            // The line being typed stays in sight.
            function ensureVisible(r) {
                if (contentY >= r.y)
                    contentY = r.y
                else if (contentY + height <= r.y + r.height)
                    contentY = r.y + r.height - height
            }

            TextEdit {
                id: textEdit
                objectName: "snippetText"
                width: flick.width
                // No alignment set: the text starts where its own script
                // starts, as a pasted text will.
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.PlainText
                color: theme.foreground
                selectionColor: Qt.alpha(theme.accent, 0.35)
                selectedTextColor: theme.foreground
                font.pixelSize: form.px(14)
                persistentSelection: false
                onActiveFocusChanged: if (activeFocus) form.field = "text"
                onTextChanged: launcher.setFormField("text", text)
                onCursorRectangleChanged: flick.ensureVisible(cursorRectangle)
                Keys.onTabPressed: (event) => {
                    form.cycle(1)
                    event.accepted = true
                }
                Keys.onBacktabPressed: (event) => {
                    form.cycle(-1)
                    event.accepted = true
                }
            }
        }

        Text {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: form.px(12)
            visible: textEdit.length === 0 && !textEdit.preeditText
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignLeft
            wrapMode: Text.WordWrap
            text: qsTr("The text to paste")
            color: theme.foreground
            opacity: 0.45
            font.pixelSize: form.px(14)
        }

        MouseArea {
            anchors.fill: parent
            z: -1
            onClicked: form.focusField("text")
        }
    }

    Item {
        id: keywordRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: hint.top
        anchors.bottomMargin: form.px(10)
        height: form.px(32)

        Text {
            id: keywordLabel
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: qsTr("Keyword")
            color: theme.foreground
            opacity: 0.7
            font.pixelSize: form.px(13)
        }

        Rectangle {
            anchors.left: keywordLabel.right
            anchors.leftMargin: form.px(12)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(form.px(240), parent.width - keywordLabel.width - form.px(12))
            height: parent.height
            radius: Math.min(6, theme.radius)
            color: Qt.alpha(theme.foreground, 0.04)
            border.width: 1
            border.color: keywordInput.activeFocus ? Qt.alpha(theme.accent, 0.7) : Qt.alpha(theme.foreground, 0.12)

            TextInput {
                id: keywordInput
                objectName: "snippetKeyword"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: form.px(10)
                anchors.rightMargin: form.px(10)
                clip: true
                horizontalAlignment: TextInput.AlignLeft
                color: theme.foreground
                selectionColor: Qt.alpha(theme.accent, 0.35)
                selectedTextColor: theme.foreground
                font.pixelSize: form.px(14)
                onActiveFocusChanged: if (activeFocus) form.field = "keyword"
                onTextChanged: launcher.setFormField("keyword", text)

                Text {
                    anchors.fill: parent
                    visible: keywordInput.length === 0 && !keywordInput.preeditText
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignLeft
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: qsTr("Optional, such as ;addr")
                    color: theme.foreground
                    opacity: 0.45
                    font: keywordInput.font
                }
            }

            MouseArea {
                anchors.fill: parent
                z: -1
                onClicked: form.focusField("keyword")
            }
        }
    }

    Text {
        id: hint
        objectName: "snippetHint"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignLeft
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        elide: Text.ElideRight
        // The placeholders themselves stay as written in every language.
        text: qsTr("Filled in when pasted: %1").arg("{clipboard} {selection} {cursor} {date} {time} {argument name=\"…\"} {snippet name=\"…\"}")
        color: theme.foreground
        opacity: 0.55
        font.pixelSize: form.px(12)
    }
}
