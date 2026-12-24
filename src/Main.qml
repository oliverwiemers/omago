import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The launcher: a card over the whole screen. Where the window is and when
// it shows is the Surface's (C++), and so is what each key does; this is the
// card, and the keys passed on to the launcher.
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
    // Every size follows the shell's text size and the zoom.
    readonly property real unit: theme.textSize / 12 * launcher.zoom
    function px(v) { return Math.round(v * win.unit) }
    readonly property int margin: win.px(16)
    readonly property int cardWidth: Math.min(win.px(750), win.width - 2 * win.margin)
    readonly property int fullHeight: Math.min(win.px(475), win.height - 2 * win.margin)
    readonly property int headerHeight: win.px(66)
    readonly property int footerHeight: win.px(42)
    readonly property bool vim: launcher.navigation === "vim"
    // While a panel, a question or the overview is up, the list's own keys wait.
    readonly property bool listKeys: launcher.panel === "" && !launcher.alertShown && !launcher.helpShown
    // A script's output takes the list's place, and ↑ ↓ scroll it.
    readonly property bool outputShown: !launcher.compact && launcher.viewKind === "script-output"
    // So does Quick AI's chat, once a question is asked.
    readonly property bool answerShown: !launcher.compact && launcher.viewKind === "ai" && launcher.aiTurns.length > 0
                                        && !launcher.aiSetup
    // So does a snippet being written.
    readonly property bool formShown: launcher.viewKind === "snippet-form"

    // The keyboard goes back to the pill or form field it was in, or to the
    // search field.
    function restoreFocus() {
        const pill = launcher.argumentFocus >= 0 ? pills.itemAt(launcher.argumentFocus) as ArgumentPill : null
        if (win.formShown)
            snippetForm.focusField(snippetForm.field)
        else if (pill)
            pill.takeFocus()
        else
            search.forceActiveFocus()
    }

    function holdKeys(hold) {
        if (hold && snippetForm.editing)
            keySink.forceActiveFocus()
        else if (!hold && keySink.activeFocus)
            win.restoreFocus()
    }

    // Has the keyboard while a question is up over a form, so its keys
    // reach the window's shortcuts.
    Item { id: keySink; objectName: "keySink" }

    // Hidden is not closed: the daemon stays for the next keypress.
    onClosing: (close) => {
        close.accepted = false
        launcher.hide()
    }

    Connections {
        target: launcher
        // A query set from C++ reaches the field; typing goes the other way.
        function onQueryChanged() {
            if (search.text !== launcher.query)
                search.text = launcher.query
        }
        function onShownChanged() {
            if (launcher.shown)
                win.restoreFocus()
        }
        // What is typed next replaces the query that stayed from before.
        // A form starts in its first field, or where it was left.
        function onQuerySelected() {
            if (win.formShown) {
                snippetForm.focusField(snippetForm.field)
                return
            }
            search.forceActiveFocus()
            search.selectAll()
        }
        function onViewChanged() {
            if (win.formShown)
                snippetForm.load(launcher.form)
            // Out of a form, the keyboard leaves its fields.
            else if (snippetForm.editing)
                win.restoreFocus()
        }
        function onSelectedChanged() {
            if (launcher.selected >= 0)
                list.positionViewAtIndex(launcher.selected, ListView.Contain)
        }
        function onPanelChanged() {
            if (launcher.panel === "actions")
                actionPanel.takeFocus()
            else if (launcher.panel === "")
                win.restoreFocus()
        }
        // A question or the overview takes its keys from the window's
        // shortcuts, which a form's text would take as text (↵, ↑ ↓).
        function onAlertChanged() { win.holdKeys(launcher.alertShown) }
        function onHelpChanged() { win.holdKeys(launcher.helpShown) }
        function onArgumentFocusChanged() {
            if (launcher.panel === "" && !launcher.alertShown)
                win.restoreFocus()
        }
    }

    // The keys. Each says what it does to the launcher, which knows whether
    // a panel or a question is up and what the key means there.
    Shortcut { sequence: "Escape"; onActivated: launcher.escape() }
    Shortcut { sequence: "Shift+Escape"; onActivated: launcher.popToRoot() }
    Shortcut { sequence: "Ctrl+["; onActivated: launcher.popView() }
    Shortcut {
        sequence: "Up"
        onActivated: launcher.helpShown ? help.scroll(-1) : win.outputShown && win.listKeys ? output.scroll(-1)
                     : win.answerShown && win.listKeys ? answer.scroll(-1) : launcher.up()
    }
    Shortcut {
        sequence: "Down"
        onActivated: launcher.helpShown ? help.scroll(1) : win.outputShown && win.listKeys ? output.scroll(1)
                     : win.answerShown && win.listKeys ? answer.scroll(1) : launcher.down()
    }
    Shortcut { sequences: ["Meta+K"]; onActivated: launcher.move(-1) }
    Shortcut { sequences: ["Meta+J"]; onActivated: launcher.move(1) }
    Shortcut { sequence: "Ctrl+N"; enabled: !win.vim; onActivated: launcher.move(1) }
    Shortcut { sequence: "Ctrl+J"; enabled: win.vim; onActivated: launcher.move(1) }
    Shortcut { sequence: "Ctrl+K"; enabled: win.vim; onActivated: launcher.move(-1) }
    Shortcut {
        sequence: "Ctrl+P"
        // Emacs's up inside a panel; the root filter everywhere else.
        onActivated: launcher.panel !== "" && !win.vim ? launcher.move(-1) : launcher.cycleFilter()
    }
    Shortcut {
        sequence: "PgUp"
        onActivated: launcher.helpShown ? help.scroll(-8) : win.outputShown && win.listKeys ? output.scroll(-8)
                     : win.answerShown && win.listKeys ? answer.scroll(-8) : launcher.move(-8)
    }
    Shortcut {
        sequence: "PgDown"
        onActivated: launcher.helpShown ? help.scroll(8) : win.outputShown && win.listKeys ? output.scroll(8)
                     : win.answerShown && win.listKeys ? answer.scroll(8) : launcher.move(8)
    }
    Shortcut { sequence: "Ctrl+Up"; onActivated: launcher.jumpSection(-1) }
    Shortcut { sequence: "Ctrl+Down"; onActivated: launcher.jumpSection(1) }
    Shortcut {
        sequences: ["Return", "Enter"]
        onActivated: win.formShown && win.listKeys ? snippetForm.enter() : launcher.activate()
    }
    Shortcut {
        sequences: ["Ctrl+Return", "Ctrl+Enter"]
        onActivated: win.formShown ? launcher.saveForm() : launcher.runAction(1)
    }
    Shortcut { sequence: "Ctrl+S"; enabled: win.formShown && win.listKeys; onActivated: launcher.saveForm() }
    Shortcut { sequences: ["Ctrl+Shift+Return", "Ctrl+Shift+Enter"]; onActivated: launcher.runAction(2) }
    Shortcut { sequences: ["Shift+Return", "Shift+Enter"]; onActivated: launcher.runShortcut("open-new") }
    Shortcut { sequence: "Ctrl+K"; enabled: !win.vim; onActivated: launcher.toggleActions() }
    Shortcut { sequence: "Alt+K"; enabled: win.vim; onActivated: launcher.toggleActions() }
    Shortcut { sequence: "Ctrl+Shift+K"; onActivated: launcher.toggleAbout() }
    Shortcut { sequence: "Ctrl+T"; onActivated: launcher.openToastActions() }
    Shortcut { sequence: "Ctrl+Shift+F"; onActivated: launcher.runShortcut("favorite-toggle") }
    Shortcut { sequence: "Ctrl+Alt+Up"; onActivated: launcher.runShortcut("favorite-up") }
    Shortcut { sequence: "Ctrl+Alt+Down"; onActivated: launcher.runShortcut("favorite-down") }
    Shortcut { sequence: "Ctrl+Shift+C"; onActivated: launcher.runShortcut("copy") }
    Shortcut { sequence: "Alt+Shift+D"; onActivated: launcher.runShortcut("disable") }
    // The calculator's: go on from the answer, and its history's deletes.
    // Into the arguments' pills and round them, or keep calculating.
    Shortcut { sequences: ["Tab"]; enabled: win.listKeys; onActivated: win.formShown ? snippetForm.cycle(1) : launcher.tab(false) }
    Shortcut { sequences: ["Shift+Tab"]; enabled: win.listKeys; onActivated: win.formShown ? snippetForm.cycle(-1) : launcher.tab(true) }
    // The histories' and the pickers' own: delete, pin, open.
    Shortcut { sequence: "Ctrl+D"; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl D") }
    Shortcut { sequence: "Ctrl+Shift+D"; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl Shift D") }
    Shortcut { sequence: "Ctrl+Shift+P"; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl Shift P") }
    Shortcut { sequence: "Ctrl+O"; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl O") }
    Shortcut { sequence: "Ctrl+E"; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl E") }
    Shortcut { sequence: "Ctrl+W"; enabled: win.listKeys; onActivated: launcher.runShortcut("close-window") }
    // A script's output: run it again, or stop it.
    Shortcut { sequence: "Ctrl+R"; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl R") }
    Shortcut { sequence: "Ctrl+."; enabled: win.listKeys; onActivated: launcher.runKeys("Ctrl .") }
    Shortcut { sequences: ["Ctrl+=", "Ctrl++", "Ctrl+Shift+="]; onActivated: launcher.zoomBy(1) }
    Shortcut { sequence: "Ctrl+-"; onActivated: launcher.zoomBy(-1) }
    Shortcut { sequence: "Ctrl+0"; onActivated: launcher.zoomReset() }
    Shortcut { sequences: ["F1", "Ctrl+?", "Ctrl+Shift+/"]; onActivated: launcher.toggleHelp() }
    // Inside Omago's submap Omarchy's universal Super+Backspace and Super+V
    // arrive as they are, so they do here what they do everywhere else.
    Shortcut { sequence: "Meta+Backspace"; enabled: win.listKeys; onActivated: launcher.query = "" }
    Shortcut {
        sequence: "Meta+V"
        enabled: win.listKeys
        onActivated: {
            if (win.formShown && snippetForm.field !== "name") {
                snippetForm.paste()
                return
            }
            search.forceActiveFocus()
            search.paste()
        }
    }
    Shortcut { sequence: "Ctrl+1"; enabled: win.listKeys; onActivated: launcher.openNth(1) }
    Shortcut { sequence: "Ctrl+2"; enabled: win.listKeys; onActivated: launcher.openNth(2) }
    Shortcut { sequence: "Ctrl+3"; enabled: win.listKeys; onActivated: launcher.openNth(3) }
    Shortcut { sequence: "Ctrl+4"; enabled: win.listKeys; onActivated: launcher.openNth(4) }
    Shortcut { sequence: "Ctrl+5"; enabled: win.listKeys; onActivated: launcher.openNth(5) }
    Shortcut { sequence: "Ctrl+6"; enabled: win.listKeys; onActivated: launcher.openNth(6) }
    Shortcut { sequence: "Ctrl+7"; enabled: win.listKeys; onActivated: launcher.openNth(7) }
    Shortcut { sequence: "Ctrl+8"; enabled: win.listKeys; onActivated: launcher.openNth(8) }
    Shortcut { sequence: "Ctrl+9"; enabled: win.listKeys; onActivated: launcher.openNth(9) }

    // A text field claims some keys as its own (Ctrl+K deletes to the end of
    // the line); here they keep the meaning they have everywhere else.
    function fieldKey(event) {
        const ctrl = event.modifiers & Qt.ControlModifier
        const shift = event.modifiers & Qt.ShiftModifier
        if (event.key === Qt.Key_K && ctrl && !shift && !(event.modifiers & Qt.AltModifier)) {
            if (win.vim)
                launcher.move(-1)
            else
                launcher.toggleActions()
            event.accepted = true
        }
        // In the histories, Ctrl+D deletes the entry, not a character.
        if (event.key === Qt.Key_D && ctrl && !shift
                && (launcher.viewKind === "calculator-history" || launcher.viewKind === "clipboard"
                    || launcher.viewKind === "files" || launcher.grid)) {
            launcher.runKeys("Ctrl D")
            event.accepted = true
        }
        // In a grid, ← and → move between cells, not in the text; a mirrored
        // grid reads from the right.
        if ((event.key === Qt.Key_Left || event.key === Qt.Key_Right) && launcher.grid && win.listKeys
                && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.ShiftModifier))) {
            launcher.moveColumn((event.key === Qt.Key_Left ? -1 : 1) * (win.rightToLeft ? -1 : 1))
            event.accepted = true
        }
    }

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
            // The shortcuts overview grows the card to fit, as far as the
            // screen allows; past that it scrolls.
            height: launcher.compact ? win.headerHeight + 2
                    : launcher.helpShown ? Math.max(win.fullHeight, Math.min(help.naturalHeight + 2, win.height - y - win.margin))
                    : win.fullHeight
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(win.margin, Math.min(Math.round(win.height / 4), win.height - win.fullHeight - win.margin))
            radius: theme.radius
            color: theme.background
            border.width: 1
            border.color: Qt.alpha(theme.foreground, 0.15)
            clip: true

            MouseArea {
                anchors.fill: parent
                onClicked: launcher.panel === "" ? win.restoreFocus() : launcher.closePanel()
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
                    visible: launcher.viewTitle.length === 0
                    width: win.px(22)
                    height: win.px(22)
                    anchors.left: parent.left
                    anchors.leftMargin: win.px(20)
                    anchors.verticalCenter: parent.verticalCenter
                    source: "qrc:/omago.svg"
                    sourceSize.width: width * Screen.devicePixelRatio
                    sourceSize.height: height * Screen.devicePixelRatio
                }

                // The view in front, with the way back.
                Rectangle {
                    id: viewChip
                    objectName: "viewChip"
                    visible: launcher.viewTitle.length > 0
                    anchors.left: parent.left
                    anchors.leftMargin: win.px(14)
                    anchors.verticalCenter: parent.verticalCenter
                    width: visible ? Math.min(chipRow.implicitWidth + win.px(16), win.px(220)) : 0
                    height: win.px(28)
                    radius: Math.min(6, theme.radius)
                    color: Qt.alpha(theme.foreground, 0.08)

                    Row {
                        id: chipRow
                        anchors.left: parent.left
                        anchors.leftMargin: win.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: win.px(6)
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            textFormat: Text.PlainText
                            // Points back, whichever way the language reads.
                            text: win.rightToLeft ? "›" : "‹"
                            color: theme.foreground
                            opacity: 0.6
                            font.pixelSize: win.px(16)
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, win.px(180))
                            textFormat: Text.PlainText
                            text: launcher.viewTitle
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: win.px(13)
                        }
                    }
                    MouseArea { anchors.fill: parent; onClicked: launcher.popView() }
                }

                // A TextInput, so input-method commits (fcitx5, dictation)
                // reach the query as well as keys do. It keeps the focus while
                // the card is still transparent, so keys typed right after
                // the hotkey land here.
                TextInput {
                    id: search
                    objectName: "search"
                    anchors.left: viewChip.visible ? viewChip.right : logo.right
                    anchors.leftMargin: win.px(14)
                    anchors.right: pillRow.visible ? pillRow.left : filterChip.visible ? filterChip.left : parent.right
                    anchors.rightMargin: pillRow.visible ? win.px(12) : win.px(20)
                    anchors.verticalCenter: parent.verticalCenter
                    focus: true
                    // The output's view has nothing to search.
                    readOnly: win.outputShown
                    // A Wi-Fi password: hidden, and kept from the input method.
                    echoMode: launcher.secret ? TextInput.Password : TextInput.Normal
                    inputMethodHints: launcher.secret ? Qt.ImhSensitiveData | Qt.ImhNoPredictiveText : Qt.ImhNone
                    clip: true
                    color: theme.foreground
                    selectionColor: Qt.alpha(theme.accent, 0.35)
                    selectedTextColor: theme.foreground
                    font.pixelSize: win.px(18)
                    // Starts where the language starts: on the right in Arabic.
                    horizontalAlignment: TextInput.AlignLeft
                    onTextEdited: launcher.query = text
                    onActiveFocusChanged: if (activeFocus && win.formShown) snippetForm.field = "name"
                    Keys.onPressed: (event) => {
                        win.fieldKey(event)
                        // Backspace in an empty field goes back a view.
                        if (!event.accepted && event.key === Qt.Key_Backspace && search.text.length === 0
                                && launcher.viewKind !== "root") {
                            launcher.popView()
                            event.accepted = true
                        }
                    }

                    Text {
                        anchors.fill: parent
                        visible: search.text.length === 0 && !pillRow.visible && !win.outputShown
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        text: launcher.placeholder
                        color: theme.foreground
                        opacity: 0.45
                        font: search.font
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                // The selected command's arguments: Tab goes into them, ↵
                // runs it with them.
                Row {
                    id: pillRow
                    objectName: "pills"
                    visible: pills.count > 0
                    anchors.right: filterChip.visible ? filterChip.left : parent.right
                    anchors.rightMargin: win.px(16)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: win.px(6)
                    Repeater {
                        id: pills
                        model: launcher.arguments
                        delegate: ArgumentPill {
                            required property var modelData
                            required property int index
                            objectName: "pill" + index
                            unit: win.unit
                            argument: modelData
                            value: launcher.argumentValues[modelData.name] || ""
                            focused: launcher.argumentFocus === index
                            onEdited: (value) => launcher.setArgument(modelData.name, value)
                            onBack: launcher.argumentBack()
                            onCycle: (step) => launcher.cycleArgument(step)
                            onPicked: launcher.focusArgument(index)
                            onFieldKey: (event) => win.fieldKey(event)
                        }
                    }
                }

                // The filter, when it narrows the list (Ctrl+P).
                Rectangle {
                    id: filterChip
                    objectName: "filterChip"
                    visible: launcher.filter !== "all"
                             && (launcher.viewKind === "root" || launcher.viewKind === "clipboard"
                                 || launcher.viewKind === "files" || launcher.grid)
                    anchors.right: parent.right
                    anchors.rightMargin: win.px(16)
                    anchors.verticalCenter: parent.verticalCenter
                    width: filterRow.implicitWidth + win.px(16)
                    height: win.px(28)
                    radius: Math.min(6, theme.radius)
                    color: Qt.alpha(theme.accent, 0.15)
                    Row {
                        id: filterRow
                        anchors.centerIn: parent
                        spacing: win.px(6)
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            textFormat: Text.PlainText
                            text: launcher.filterTitle
                            color: theme.accent
                            font.pixelSize: win.px(12)
                        }
                        KeyHint {
                            anchors.verticalCenter: parent.verticalCenter
                            keys: "Ctrl P"
                            color: theme.accent
                            unit: win.unit
                        }
                    }
                    MouseArea { anchors.fill: parent; onClicked: launcher.cycleFilter() }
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
                visible: !launcher.compact && !win.outputShown && !win.formShown && !win.answerShown
                anchors.left: parent.left
                anchors.right: detail.shown ? detail.left : parent.right
                anchors.top: cardHeader.bottom
                anchors.bottom: cardFooter.top
                anchors.margins: win.px(8)
                clip: true
                model: launcher.rows
                reuseItems: true
                // No rows made ahead in the background: a query that
                // shortens the list would cancel them half made.
                cacheBuffer: 0
                boundsBehavior: Flickable.StopAtBounds

                delegate: ResultRow {
                    unit: win.unit
                    selected: index === launcher.selected
                    selectedColumn: index === launcher.selected ? launcher.selectedColumn : -1
                    onHovered: (i) => {
                        if (launcher.panel === "")
                            launcher.select(i)
                    }
                    onClicked: (i) => {
                        launcher.select(i)
                        launcher.activate()
                    }
                    onCellHovered: (i, column) => {
                        if (launcher.panel === "")
                            launcher.selectCell(i, column)
                    }
                    onCellClicked: (i, column) => {
                        launcher.selectCell(i, column)
                        launcher.activate()
                    }
                }
            }

            SnippetForm {
                id: snippetForm
                objectName: "snippetForm"
                visible: win.formShown && !launcher.compact
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: cardHeader.bottom
                anchors.bottom: cardFooter.top
                anchors.margins: win.px(16)
                unit: win.unit
                onNameWanted: {
                    search.forceActiveFocus()
                    search.cursorPosition = search.text.length
                }
            }

            OutputPane {
                id: output
                objectName: "output"
                visible: win.outputShown
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: cardHeader.bottom
                anchors.bottom: cardFooter.top
                unit: win.unit
                model: launcher.output
                running: launcher.outputRunning
            }

            AnswerPane {
                id: answer
                objectName: "answer"
                visible: win.answerShown
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: cardHeader.bottom
                anchors.bottom: cardFooter.top
                unit: win.unit
                turns: launcher.aiTurns
                running: launcher.aiRunning
                status: launcher.aiStatus
            }

            // Switch Theme's preview and Clipboard History's detail: the
            // list takes 40 %, the pane the rest.
            Item {
                id: detail
                objectName: "detail"
                readonly property bool shown: !launcher.compact
                                              && (launcher.viewKind === "themes" || launcher.viewKind === "clipboard"
                                                  || launcher.viewKind === "snippets" || launcher.viewKind === "files"
                                                  || launcher.viewKind === "text" || launcher.viewKind === "translate")
                visible: shown
                anchors.right: parent.right
                anchors.top: cardHeader.bottom
                anchors.bottom: cardFooter.top
                anchors.margins: 1
                width: shown ? Math.round((card.width - 2) * 0.6) : 0

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Qt.alpha(theme.foreground, 0.12)
                }

                ClipboardDetail {
                    anchors.fill: parent
                    visible: (launcher.viewKind === "clipboard" || launcher.viewKind === "snippets"
                              || launcher.viewKind === "files" || launcher.viewKind === "text"
                              || launcher.viewKind === "translate") && list.count > 0
                    detail: launcher.detail
                    unit: win.unit
                }

                Rectangle {
                    id: previewFrame
                    visible: launcher.viewKind === "themes"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: win.px(16)
                    height: Math.round(width * 9 / 16)
                    radius: Math.min(6, theme.radius)
                    color: Qt.alpha(theme.foreground, 0.06)
                    clip: true

                    Image {
                        objectName: "preview"
                        anchors.fill: parent
                        anchors.margins: 1
                        source: launcher.preview
                        asynchronous: true
                        fillMode: Image.PreserveAspectCrop
                        sourceSize.width: width * Screen.devicePixelRatio
                        // Pictures don't turn round for right to left.
                        mirror: false
                    }
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        radius: parent.radius
                        border.width: 1
                        border.color: Qt.alpha(theme.foreground, 0.15)
                    }
                }

                Column {
                    visible: launcher.viewKind === "themes"
                    anchors.left: previewFrame.left
                    anchors.right: previewFrame.right
                    anchors.top: previewFrame.bottom
                    anchors.topMargin: win.px(12)
                    spacing: win.px(4)
                    Text {
                        objectName: "previewTitle"
                        width: parent.width
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        text: launcher.previewTitle
                        elide: Text.ElideRight
                        color: theme.foreground
                        font.pixelSize: win.px(15)
                        font.weight: Font.DemiBold
                    }
                    Text {
                        visible: launcher.previewCurrent
                        width: parent.width
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        text: qsTr("Current theme")
                        color: theme.accent
                        font.pixelSize: win.px(12)
                    }
                }
            }

            // Nothing to list: the history says how it fills.
            Column {
                objectName: "empty"
                anchors.centerIn: list
                width: list.width - win.px(48)
                visible: !launcher.compact && !win.outputShown && !win.formShown && !win.answerShown && list.count === 0
                spacing: win.px(6)
                readonly property bool noCalculations: launcher.viewKind === "calculator-history" && launcher.query.length === 0
                readonly property bool noClips: launcher.viewKind === "clipboard" && launcher.query.length === 0
                                                && launcher.filter === "all"
                readonly property bool noRecent: launcher.viewKind === "files" && launcher.query.length === 0
                                                 && launcher.filter === "all"
                readonly property bool noHistory: noCalculations || noClips || noRecent
                readonly property string nothing: launcher.viewKind === "script-filter" && launcher.outputRunning
                                                  ? qsTr("Waiting for the script…")
                    : launcher.viewKind === "files" && launcher.query.length > 0 && launcher.filesStatus === "indexing"
                      ? qsTr("Indexing your home folder…")
                    : launcher.viewKind === "files" && launcher.query.length > 0 && launcher.filesStatus === "off"
                      ? qsTr("File search is off: index = false under [files] in config.toml.")
                    : launcher.query.length > 0 ? qsTr("No results")
                    : launcher.viewKind === "themes" ? qsTr("Loading themes…")
                    : launcher.viewKind === "bluetooth" || launcher.viewKind === "wifi" ? qsTr("Searching…")
                    : launcher.viewKind === "reminders" ? qsTr("No reminders are waiting")
                    : launcher.viewKind === "packages" ? qsTr("Type a package's name or what it does")
                    : launcher.viewKind === "aur" ? qsTr("Searching the AUR…")
                    : launcher.viewKind === "ssh-hosts" ? qsTr("No hosts in ~/.ssh/config")
                    : launcher.viewKind === "passwords" && launcher.query.length === 0 ? qsTr("Opening the vault…")
                    : launcher.viewKind === "ai" ? qsTr("Type a question, then press ↵")
                    : launcher.viewKind === "windows" ? qsTr("No open windows")
                    : qsTr("No results")

                Text {
                    width: parent.width
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignHCenter
                    text: parent.noCalculations ? qsTr("No Calculations Yet")
                          : parent.noClips ? qsTr("No Clipboard Entries")
                          : parent.noRecent ? qsTr("No Recent Files") : parent.nothing
                    color: theme.foreground
                    opacity: parent.noHistory ? 0.8 : 0.55
                    font.pixelSize: win.px(14)
                    font.weight: parent.noHistory ? Font.DemiBold : Font.Normal
                }
                Text {
                    visible: parent.noHistory
                    width: parent.width
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: parent.noCalculations ? qsTr("Type a calculation in the root search, then copy or paste the answer.")
                          : parent.noRecent ? qsTr("Files you open show up here. Type to search your home folder, or a path such as ~/Downloads/ to list a folder.")
                          : launcher.clipboardHistory ? qsTr("Copy something and it shows up here.")
                          : qsTr("Recording is off: history = false under [clipboard] in config.toml.")
                    color: theme.foreground
                    opacity: 0.55
                    font.pixelSize: win.px(12)
                }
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
                        visible: !launcher.problem && !launcher.toastShown
                        anchors.verticalCenter: parent.verticalCenter
                        width: win.px(14)
                        height: win.px(14)
                        source: "qrc:/omago.svg"
                        sourceSize.width: width * Screen.devicePixelRatio
                        sourceSize.height: height * Screen.devicePixelRatio
                    }
                    // A toast: what an action did, or why it couldn't.
                    Text {
                        visible: launcher.toastShown
                        anchors.verticalCenter: parent.verticalCenter
                        textFormat: Text.PlainText
                        text: launcher.toastFailure ? "✕" : "✓"
                        color: launcher.toastFailure ? theme.colors.red : theme.colors.green
                        font.pixelSize: win.px(13)
                        font.weight: Font.DemiBold
                    }
                    // Otherwise a mistake in config.toml, with its line, until
                    // it is fixed.
                    Text {
                        objectName: "status"
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth, parent.width - win.px(22) - (toastKeys.visible ? toastKeys.width + win.px(8) : 0))
                        textFormat: Text.PlainText
                        text: launcher.toastShown ? launcher.toastTitle + (launcher.toastMessage ? ": " + launcher.toastMessage : "")
                                                  : launcher.problem || (launcher.grid ? launcher.selectedTitle
                                                                         : win.outputShown ? launcher.outputStatus : "Omago")
                        color: launcher.toastShown ? theme.foreground : launcher.problem ? theme.colors.red : theme.foreground
                        opacity: launcher.toastShown || launcher.problem ? 1 : 0.6
                        elide: Text.ElideRight
                        font.pixelSize: win.px(12)
                    }
                    KeyHint {
                        id: toastKeys
                        visible: launcher.toastHasActions
                        anchors.verticalCenter: parent.verticalCenter
                        keys: "Ctrl T"
                        color: theme.foreground
                        unit: win.unit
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
                        // A form's text takes ↵ as a new line.
                        keys: win.formShown ? "Ctrl ↵" : "↵"
                        color: theme.foreground
                        unit: win.unit
                    }
                    Rectangle {
                        visible: launcher.primaryAction.length > 0 && !win.formShown
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1
                        height: win.px(14)
                        color: Qt.alpha(theme.foreground, 0.2)
                    }
                    Text {
                        visible: !win.formShown
                        anchors.verticalCenter: parent.verticalCenter
                        textFormat: Text.PlainText
                        text: qsTr("Actions")
                        color: theme.foreground
                        opacity: 0.7
                        font.pixelSize: win.px(12)
                        MouseArea { anchors.fill: parent; onClicked: launcher.toggleActions() }
                    }
                    KeyHint {
                        visible: !win.formShown
                        anchors.verticalCenter: parent.verticalCenter
                        keys: win.vim ? "Alt K" : "Ctrl K"
                        color: theme.foreground
                        unit: win.unit
                    }
                }
            }

            ActionPanel {
                id: actionPanel
                objectName: "actionPanel"
                visible: launcher.panel === "actions" || launcher.panel === "toast"
                unit: win.unit
                anchors.right: parent.right
                anchors.rightMargin: win.px(10)
                anchors.bottom: cardFooter.top
                anchors.bottomMargin: win.px(6)
                maximumHeight: card.height - win.headerHeight - win.footerHeight - win.px(20)
            }

            AboutPanel {
                objectName: "aboutPanel"
                visible: launcher.panel === "about"
                unit: win.unit
                anchors.right: parent.right
                anchors.rightMargin: win.px(10)
                anchors.bottom: cardFooter.top
                anchors.bottomMargin: win.px(6)
                maximumHeight: card.height - win.headerHeight - win.footerHeight - win.px(20)
            }

            HelpOverlay {
                id: help
                objectName: "help"
                visible: launcher.helpShown
                anchors.fill: parent
                anchors.margins: 1
                unit: win.unit
            }

            AlertBox {
                visible: launcher.alertShown
                anchors.fill: parent
                unit: win.unit
            }
        }
    }
}
