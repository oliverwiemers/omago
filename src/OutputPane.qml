import QtQuick

// A script's output as a terminal would show it: its own colours, left to
// right in every language, and following the end while it comes unless the
// user has scrolled back.
Item {
    id: pane

    property real unit: 1
    function px(v) { return Math.round(v * pane.unit) }

    property var model: null
    property bool running: false
    property bool follow: true

    // ↑ ↓ scroll a little, PgUp PgDn a page.
    function scroll(steps) {
        const step = Math.abs(steps) > 1 ? view.height * 0.9 : pane.px(40)
        const top = view.originY
        const bottom = Math.max(top, view.originY + view.contentHeight - view.height)
        view.contentY = Math.max(top, Math.min(bottom, view.contentY + Math.sign(steps) * step))
        pane.follow = view.atYEnd
    }

    // The terminal palette in the theme's colours: 0 and 8 muted, 7 and 15
    // the text's own, 9 to 14 the bright ones where the theme has them.
    readonly property var names: ["", "red", "green", "yellow", "blue", "magenta", "cyan"]
    function colorOf(code) {
        if (code === "")
            return ""
        if (code.charAt(0) === "#")
            return code
        const n = Number(code)
        if (n === 0 || n === 8)
            return String(theme.colors.muted)
        if (n === 7)
            return String(theme.foreground)
        if (n === 15)
            return String(theme.colors.bright_foreground || theme.foreground)
        const name = pane.names[n > 8 ? n - 8 : n]
        return String((n > 8 && theme.colors["bright_" + name]) || theme.colors[name])
    }
    function escaped(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/ /g, "&nbsp;")
    }
    function styled(runs) {
        let html = ""
        for (const run of runs) {
            let part = pane.escaped(run.text)
            const color = pane.colorOf(run.color)
            if (color)
                part = "<font color=\"" + color + "\">" + part + "</font>"
            if (run.bold)
                part = "<b>" + part + "</b>"
            html += part
        }
        return html || "&nbsp;"
    }

    ListView {
        id: view
        objectName: "outputLines"
        anchors.fill: parent
        anchors.leftMargin: pane.px(16)
        anchors.rightMargin: pane.px(16)
        anchors.topMargin: pane.px(10)
        anchors.bottomMargin: pane.px(10)
        // A terminal reads left to right, whatever the language.
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true
        clip: true
        model: pane.model
        boundsBehavior: Flickable.StopAtBounds
        cacheBuffer: 0

        delegate: Text {
            required property var runs
            width: ListView.view.width
            textFormat: Text.StyledText
            text: pane.styled(runs)
            horizontalAlignment: Text.AlignLeft
            wrapMode: Text.WrapAnywhere
            color: theme.foreground
            font.family: "monospace"
            font.pixelSize: pane.px(13)
        }

        onCountChanged: {
            // A new run starts at the top and follows again.
            if (view.count === 0)
                pane.follow = true
            else if (pane.follow)
                Qt.callLater(view.positionViewAtEnd)
        }
        onMovementEnded: pane.follow = view.atYEnd
    }

    Text {
        objectName: "outputEmpty"
        anchors.centerIn: parent
        width: parent.width - pane.px(48)
        visible: view.count === 0
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: pane.running ? qsTr("Waiting for output…") : qsTr("The script printed nothing.")
        color: theme.foreground
        opacity: 0.55
        font.pixelSize: pane.px(14)
    }
}
