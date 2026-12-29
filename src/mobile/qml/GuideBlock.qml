// One piece of an article: a heading, a text, a command, a note, a button that opens a screen.
import QtQuick
import QtQuick.Controls.Basic

Loader {
    id: root
    property var block: ({ kind: "text", text: "" })
    property bool offer: false                // instead of opening Network: take the address the server has in Tailscale
    readonly property var pages: ({ files: "FilesPage", configs: "ConfigsPage", console: "ConsolePage", network: "NetworkPage", tailscale: "TailscalePage",
                                    docker: "DockerPage", settings: "SettingsPage", "add-server": "ServerForm" })
    sourceComponent: ({ heading: heading, part: part, text: words, bullet: bullet, have: bullet, command: command, box: box, open: button, web: button, link: link })[block.kind]

    Component {
        id: heading
        Words {
            topPadding: 26
            text: root.block.text
            font.pixelSize: Theme.sp(18)
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
    }
    Component {
        id: part
        Words {
            topPadding: 20
            text: root.block.text
            font.pixelSize: Theme.medium
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
    }
    Component {
        id: words
        GuideWords { topPadding: 6; words: root.block.text }
    }
    Component {
        id: bullet
        Item {
            implicitHeight: line.implicitHeight
            Icon { x: 0; y: line.topPadding + (Theme.body * 1.55 - height) / 2; width: 18; height: 18; visible: root.block.kind === "have"; name: "check"; color: Theme.ok }
            Rectangle { x: 6; y: line.topPadding + Theme.body * 0.6; width: 5; height: 5; radius: 3; visible: root.block.kind !== "have"; color: Theme.muted }
            GuideWords { id: line; anchors { left: parent.left; leftMargin: 28; right: parent.right } topPadding: 8; words: root.block.text }
        }
    }
    Component {
        id: command
        Item {
            implicitHeight: frame.y + frame.height
            Rectangle {
                id: frame
                y: 12
                width: parent.width
                height: code.implicitHeight + 28 + buttons.implicitHeight + 10
                radius: Theme.radius
                color: Theme.c.log_bg
                border.color: Theme.border
                Text {
                    id: code
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 14 }
                    text: root.block.text
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap       // between words, and inside a long address
                    font.family: "JetBrains Mono"
                    font.pixelSize: Theme.sp(14)
                    color: Theme.text
                }
                Flow {
                    id: buttons
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 10 }
                    spacing: 8
                    PillButton {
                        visible: !!root.block.run
                        text: "Type Into the Console"
                        iconName: "console"
                        width: Math.min(implicitWidth, parent.width)
                        onClicked: { App.console.typeLater(root.block.text); Window.window.go("ConsolePage") }
                    }
                    PillButton { text: "Copy"; iconName: "copy"; onClicked: App.guide.copy(root.block.text) }
                }
            }
        }
    }
    Component {
        id: box
        Item {
            readonly property bool important: root.block.look === "important"
            readonly property color ink: important ? Theme.warn : root.block.look === "tip" ? Theme.ok : Theme.link
            implicitHeight: back.y + back.height
            Rectangle {
                id: back
                y: 14
                width: parent.width
                height: said.implicitHeight + 26
                radius: Theme.radius
                color: parent.important ? Theme.warnBg : Qt.tint(Theme.bg, Qt.alpha(parent.ink, 0.13))
                Icon { x: 14; y: 13; width: 20; height: 20; name: ({ note: "info", tip: "tip", important: "alert" })[root.block.look]; color: parent.parent.ink }
                Column {
                    id: said
                    anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 46; rightMargin: 14; topMargin: 13 }
                    Words { width: parent.width; text: root.block.title; font.weight: Font.DemiBold; color: back.parent.ink }
                    GuideWords { width: parent.width; topPadding: 3; words: root.block.text }
                }
            }
        }
    }
    Component {
        id: button
        Item {
            implicitHeight: b.y + b.height
            PillButton {
                id: b
                y: 12
                width: Math.min(implicitWidth, parent.width)
                primary: root.offer
                text: root.offer ? "Use It for This Server" : root.block.text
                iconName: root.block.kind === "web" ? "open" : ""
                onClicked: {
                    if (root.block.kind === "web") Qt.openUrlExternally(root.block.address)
                    else if (root.offer) App.network.useOffer()
                    else Window.window.go(root.pages[root.block.page])
                }
            }
        }
    }
    Component {
        id: link
        Item {
            implicitHeight: row.implicitHeight
            ListRow {
                id: row
                x: -Theme.margin
                width: parent.width + 2 * Theme.margin
                least: 50
                text: root.block.text
                line: false
                onClicked: Window.window.go("GuideArticle", { article: root.block.article })
                Icon { width: 40; height: 22; name: "next"; color: Theme.muted }
            }
        }
    }
}
