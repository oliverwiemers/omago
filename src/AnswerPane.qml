import QtQuick

// Quick AI's chat: each question, and its answer in Markdown as it is
// written. It follows the end while the answer comes, unless the user has
// scrolled back.
Item {
    id: pane

    property real unit: 1
    function px(v) { return Math.round(v * pane.unit) }

    // {question, answer, plain, error, note, done} each.
    property var turns: []
    property bool running: false
    property string status: ""
    property bool follow: true

    // ↑ ↓ scroll a little, PgUp PgDn a page.
    function scroll(steps) {
        const step = Math.abs(steps) > 1 ? view.height * 0.9 : pane.px(40)
        const bottom = Math.max(0, view.contentHeight - view.height)
        view.contentY = Math.max(0, Math.min(bottom, view.contentY + Math.sign(steps) * step))
        pane.follow = view.atYEnd
    }
    function toEnd() {
        view.contentY = Math.max(0, view.contentHeight - view.height)
    }

    // A new chat starts at the top and follows again.
    onTurnsChanged: {
        if (pane.turns.length <= 1 && !pane.running)
            pane.follow = true
    }

    Flickable {
        id: view
        objectName: "answerView"
        anchors.fill: parent
        anchors.leftMargin: pane.px(20)
        anchors.rightMargin: pane.px(20)
        anchors.topMargin: pane.px(14)
        anchors.bottomMargin: pane.px(12)
        clip: true
        contentWidth: width
        contentHeight: column.height
        boundsBehavior: Flickable.StopAtBounds
        onContentHeightChanged: {
            if (pane.follow)
                pane.toEnd()
        }
        onMovementEnded: pane.follow = view.atYEnd

        Column {
            id: column
            width: view.width
            spacing: pane.px(16)

            Repeater {
                // By count, so a turn's text is set again as it grows
                // rather than every turn made anew.
                model: pane.turns.length

                Column {
                    id: turnItem
                    required property int index
                    readonly property var turn: pane.turns[index] || ({})
                    width: column.width
                    spacing: pane.px(6)

                    Text {
                        objectName: "aiQuestion"
                        width: parent.width
                        textFormat: Text.PlainText
                        // No alignment set: it starts where its own script starts.
                        text: turnItem.turn.question || ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        color: theme.foreground
                        opacity: 0.6
                        font.pixelSize: pane.px(12)
                        font.weight: Font.DemiBold
                    }
                    Text {
                        objectName: "aiAnswer"
                        visible: text !== ""
                        width: parent.width
                        // Made safe in C++ first: no pictures, no raw HTML. A
                        // text that replaces the selection shows as it is.
                        textFormat: turnItem.turn.plain ? Text.PlainText : Text.MarkdownText
                        text: turnItem.turn.answer || ""
                        wrapMode: Text.Wrap
                        color: theme.foreground
                        linkColor: theme.accent
                        // In points: Qt spaces Markdown's paragraphs by the
                        // font's point size, which a pixel size leaves at -1.
                        font.pointSize: pane.px(13) * 0.75
                    }
                    Text {
                        objectName: "aiNote"
                        readonly property bool failed: (turnItem.turn.error || "") !== ""
                        visible: text !== ""
                        width: parent.width
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        wrapMode: Text.Wrap
                        text: failed ? turnItem.turn.error
                              : (turnItem.turn.note || "") !== "" ? turnItem.turn.note
                              : !turnItem.turn.done && (turnItem.turn.answer || "") === "" ? qsTr("Thinking…") : ""
                        color: failed ? (theme.colors.red || theme.foreground) : theme.foreground
                        opacity: failed ? 0.95 : 0.55
                        font.pixelSize: pane.px(12)
                        font.italic: !failed
                    }
                }
            }

            Text {
                objectName: "aiStatus"
                visible: text !== ""
                width: parent.width
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignLeft
                elide: Text.ElideRight
                text: pane.status
                color: theme.foreground
                opacity: 0.45
                font.pixelSize: pane.px(11)
            }
        }
    }
}
