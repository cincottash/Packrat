// The servers this phone knows, and its key.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    title: "Servers"
    actions: IconButton { iconName: "plus"; text: "Add a Server"; onClicked: page.win.go("ServerForm") }

    Scroller {
        gap: 12
        Repeater {
            model: App.servers
            Card {
                id: card
                required property var modelData
                width: parent ? parent.width : 0
                gap: 12
                Item {
                    width: parent.width
                    height: Math.max(names.implicitHeight, stateText.implicitHeight)
                    Column {
                        id: names
                        anchors { left: parent.left; right: parent.right }
                        spacing: 2
                        Words { width: parent.width - stateText.width - 10; text: card.modelData.name; font.pixelSize: Theme.medium; font.weight: Font.DemiBold; elide: Text.ElideRight }
                        Muted { width: parent.width; visible: text.length > 0; text: card.modelData.home; elide: Text.ElideMiddle }
                        Muted { width: parent.width; visible: text.length > 0; text: card.modelData.tailscale; elide: Text.ElideMiddle }
                        Item { width: 1; height: 6; visible: card.modelData.readOnly }
                        LockPill { visible: card.modelData.readOnly }
                    }
                    Words {
                        id: stateText
                        anchors.right: parent.right
                        font.pixelSize: Theme.sp(14)
                        text: ({ on: "Connected", connecting: "Connecting…", failed: "Not Connected" })[card.modelData.state] || ""
                        color: card.modelData.state === "on" ? Theme.ok : card.modelData.state === "failed" ? Theme.err : Theme.muted
                    }
                }
                Flow {
                    width: parent.width
                    spacing: 10
                    PillButton {
                        readonly property bool on: card.modelData.state === "on" || card.modelData.state === "connecting"
                        primary: !on
                        text: on ? (card.modelData.state === "on" ? "Disconnect" : "Stop Trying") : "Connect"
                        onClicked: on ? App.server.disconnectNow() : App.server.use(card.modelData.name)
                    }
                    PillButton { text: "Edit"; Accessible.name: "Edit " + card.modelData.name; onClicked: page.win.go("ServerForm", { old: card.modelData.name }) }
                }
            }
        }
        PillButton { primary: App.servers.length === 0; iconName: "plus"; text: "Add a Server"; onClicked: page.win.go("ServerForm") }

        Card {
            width: parent.width
            heading: "This Phone's Key"
            Words { width: parent.width; wrapMode: Text.Wrap; text: App.keyText; color: Theme.muted }
            PillButton { visible: App.hasKey; iconName: "copy"; text: "Copy the Public Key"; onClicked: App.copyKey() }
        }
    }
}
