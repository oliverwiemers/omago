import QtQuick
import QtQuick.Controls

// Every keyboard shortcut, on F1, Ctrl+? or ? in an empty search.
Rectangle {
    id: help

    property real unit: 1
    function px(v) { return Math.round(v * help.unit) }

    readonly property bool vim: launcher.navigation === "vim"

    radius: theme.radius
    color: theme.background

    // The height that shows every group without scrolling.
    readonly property real naturalHeight: help.px(18) + heading.implicitHeight + help.px(10)
                                          + flow.implicitHeight + help.px(18)

    readonly property var groups: [
        {
            title: qsTr("Actions"),
            keys: [
                ["↵", qsTr("Run the first action")],
                ["Ctrl ↵", qsTr("Run the second action")],
                ["Ctrl Shift ↵", qsTr("Run the third action")],
                ["Shift ↵", qsTr("Open a new window")],
                [help.vim ? "Alt K" : "Ctrl K", qsTr("All actions")],
                ["Ctrl Shift K", qsTr("About the selected row")],
                ["Ctrl 1…9", qsTr("Open the nth row")],
                ["Ctrl T", qsTr("The toast's actions")]
            ]
        },
        {
            title: qsTr("Moving"),
            keys: [
                ["↑ ↓", qsTr("Move")],
                [help.vim ? "Ctrl J K" : "Ctrl N", qsTr("Move")],
                ["Super J K", qsTr("Move")],
                ["PgUp PgDn", qsTr("Move eight rows")],
                ["Ctrl ↑ ↓", qsTr("Jump between sections")],
                ["↑", qsTr("Earlier searches, in an empty search")],
                ["Ctrl P", qsTr("Show all, apps or commands")]
            ]
        },
        {
            title: qsTr("Personalizing"),
            keys: [
                ["Ctrl Shift F", qsTr("Add to or remove from Favorites")],
                ["Ctrl Alt ↑ ↓", qsTr("Move a favorite")],
                ["Ctrl Shift C", qsTr("Copy the desktop ID or command")],
                ["Alt Shift D", qsTr("Disable the command")]
            ]
        },
        {
            title: qsTr("Calculator"),
            keys: [
                ["↵", qsTr("Copy the answer")],
                ["Ctrl ↵", qsTr("Paste the answer")],
                ["Tab", qsTr("Keep calculating with the answer")],
                ["Ctrl D", qsTr("Delete a history entry")],
                ["Ctrl Shift D", qsTr("Delete the whole history")]
            ]
        },
        {
            title: qsTr("Clipboard History"),
            keys: [
                ["↵", qsTr("Paste into the window behind")],
                ["Ctrl ↵", qsTr("Copy the entry")],
                ["Ctrl P", qsTr("Show one type of entry")],
                ["Ctrl O", qsTr("Open the link or file")],
                ["Ctrl Shift P", qsTr("Pin or unpin the entry")],
                ["Tab", qsTr("Text actions on the entry")]
            ]
        },
        {
            title: qsTr("Text Actions"),
            keys: [
                ["↵", qsTr("Replace the selection, or paste")],
                ["Ctrl ↵", qsTr("Copy the result")],
                ["Tab", qsTr("Keep transforming the result")]
            ]
        },
        {
            title: qsTr("Emoji & Symbols"),
            keys: [
                ["← →", qsTr("Move in the grid")],
                ["Ctrl P", qsTr("Show one category")],
                ["Ctrl Shift C", qsTr("Copy the name")],
                ["Ctrl Shift P", qsTr("Pin or unpin the emoji")],
                ["Ctrl D", qsTr("Remove from Recently Used")]
            ]
        },
        {
            title: qsTr("Snippets"),
            keys: [
                ["Ctrl E", qsTr("Edit the snippet here")],
                ["Tab", qsTr("Name, text and keyword in turn")],
                ["Ctrl ↵", qsTr("Save the snippet")],
                ["Ctrl D", qsTr("Delete the snippet")]
            ]
        },
        {
            title: qsTr("Files"),
            keys: [
                ["Ctrl ↵", qsTr("Show in the file manager")],
                ["Ctrl O", qsTr("Open with another app")],
                ["Tab", qsTr("List the folder's files")],
                ["Ctrl P", qsTr("Show one kind of file")],
                ["Ctrl Shift C", qsTr("Copy the path")],
                ["Ctrl D", qsTr("Move to the trash")]
            ]
        },
        {
            title: qsTr("Script Commands"),
            keys: [
                ["Tab", qsTr("Fill in the command's arguments")],
                ["Shift Tab", qsTr("Back to the previous argument")],
                ["← →", qsTr("Pick one of the choices")],
                ["Ctrl R", qsTr("Run the script again")],
                ["Ctrl .", qsTr("Stop the script")]
            ]
        },
        {
            title: qsTr("Shell"),
            keys: [
                [">", qsTr("Run a shell command")],
                ["Tab", qsTr("Complete the program's name")],
                ["↵", qsTr("Run it in a terminal")],
                ["Ctrl ↵", qsTr("Run it here and show its output")]
            ]
        },
        {
            title: qsTr("Pick"),
            keys: [
                ["Tab", qsTr("Mark the line and go to the next")],
                ["Shift Tab", qsTr("Mark the line and go to the one before")],
                ["↵", qsTr("Pick the marked lines, or the selected one")]
            ]
        },
        {
            title: qsTr("Switch Windows"),
            keys: [
                ["Ctrl W", qsTr("Close the window in Switch Windows")],
                ["Ctrl K", qsTr("Move or lay out the window")]
            ]
        },
        {
            title: qsTr("Window"),
            keys: [
                ["Esc", qsTr("Back one step")],
                ["Shift Esc", qsTr("Back to the start")],
                ["Ctrl [", qsTr("Back one view")],
                ["Ctrl + − 0", qsTr("Zoom")],
                ["F1", qsTr("This overview")]
            ]
        }
    ]

    // ↑ ↓ and PgUp PgDn scroll it on a screen too short for every group.
    function scroll(steps) {
        const step = Math.abs(steps) > 1 ? flick.height * 0.9 : help.px(40)
        const most = Math.max(0, flick.contentHeight - flick.height)
        flick.contentY = Math.max(0, Math.min(most, flick.contentY + Math.sign(steps) * step))
    }

    // Clicks stay here; Esc or F1 closes it.
    MouseArea { anchors.fill: parent }

    Text {
        id: heading
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: help.px(18)
        textFormat: Text.PlainText
        text: qsTr("Keyboard Shortcuts")
        color: theme.foreground
        font.pixelSize: help.px(15)
        font.weight: Font.DemiBold
    }

    Flickable {
        id: flick
        objectName: "helpScroll"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: heading.bottom
        anchors.bottom: parent.bottom
        anchors.margins: help.px(18)
        anchors.topMargin: help.px(10)
        contentHeight: flow.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollIndicator.vertical: ScrollIndicator {}

        Flow {
            id: flow
            width: parent.width
            spacing: help.px(18)

            Repeater {
                model: help.groups

                Column {
                    id: group
                    required property var modelData
                    width: (flow.width - flow.spacing) / 2
                    spacing: help.px(5)

                    Text {
                        width: group.width
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignLeft
                        text: group.modelData.title
                        color: theme.foreground
                        opacity: 0.5
                        font.pixelSize: help.px(11)
                        font.weight: Font.DemiBold
                    }
                    Repeater {
                        model: group.modelData.keys

                        Item {
                            id: line
                            required property var modelData
                            width: group.width
                            height: Math.max(keys.height, what.implicitHeight)

                            KeyHint {
                                id: keys
                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                keys: line.modelData[0]
                                color: theme.foreground
                                unit: help.unit
                            }
                            Text {
                                id: what
                                anchors.left: parent.left
                                anchors.leftMargin: help.px(118)
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                textFormat: Text.PlainText
                                horizontalAlignment: Text.AlignLeft
                                text: line.modelData[1]
                                elide: Text.ElideRight
                                color: theme.foreground
                                font.pixelSize: help.px(12)
                            }
                        }
                    }
                }
            }
        }
    }
}
