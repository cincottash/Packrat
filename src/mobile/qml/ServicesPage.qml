// What runs on the server: Docker's containers and its own services.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneServices services: App.services
    title: "Services"
    subtitle: App.server.name
    needsServer: true
    onShown: if (App.server.on) services.refresh()
    Connections {
        target: App.server
        function onConnected() { page.services.refresh() }
    }
    actions: IconButton {
        iconName: "refresh"
        text: "Refresh"
        enabled: !page.services.loading
        onClicked: page.services.refresh()
    }

    Scroller {
        gap: 12
        Row {
            spacing: 12
            visible: page.services.loading && page.services.list.length === 0
            BusyIndicator { width: 32; height: 32; running: parent.visible; palette.dark: Theme.accent }
            Muted { anchors.verticalCenter: parent.verticalCenter; text: "Asking the server…" }
        }
        Words {
            width: parent.width
            visible: page.services.looked && !page.services.loading && page.services.list.length === 0
            wrapMode: Text.Wrap
            color: Theme.muted
            text: "No Docker containers and no media services were found. If Docker is there, the server's user may not be allowed to use it (on the server: sudo usermod -aG docker followed by the user's name, then sign in again)."
        }
        Repeater {
            model: page.services.list
            Card {
                id: card
                required property var modelData
                required property int index
                width: parent ? parent.width : 0
                gap: 12
                Item {
                    id: head
                    // The state stands beside the name when both fit, otherwise (large text) under it.
                    // Measured apart: a Text that was cut reports the cut width.
                    readonly property bool beside: nameSize.advanceWidth + 16 + stateSize.advanceWidth <= width
                    TextMetrics { id: nameSize; font: nameText.font; text: nameText.text }
                    TextMetrics { id: stateSize; font: stateText.font; text: stateText.text }
                    width: parent.width
                    height: beside ? names.implicitHeight : names.implicitHeight + 6 + stateText.implicitHeight
                    Column {
                        id: names
                        width: parent.width
                        spacing: 2
                        Words {
                            id: nameText
                            width: head.beside ? parent.width - stateText.width - 10 : parent.width
                            text: card.modelData.name
                            font.pixelSize: Theme.medium
                            font.weight: Font.DemiBold
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                        Muted { width: parent.width; text: card.modelData.what; elide: Text.ElideMiddle }
                    }
                    Words {
                        id: stateText
                        x: head.beside ? parent.width - width : 0
                        y: head.beside ? 0 : names.implicitHeight + 6
                        width: Math.min(implicitWidth, parent.width)
                        horizontalAlignment: head.beside ? Text.AlignRight : Text.AlignLeft
                        text: card.modelData.state
                        font.pixelSize: Theme.sp(14)
                        wrapMode: Text.Wrap
                        color: card.modelData.working ? Theme.muted : !card.modelData.running ? Theme.err : card.modelData.state.includes("not healthy") ? Theme.warn : Theme.ok
                    }
                }
                Flow {
                    width: parent.width
                    spacing: 10
                    PillButton {
                        text: card.modelData.running ? "Restart" : "Start"
                        whyNot: App.server.readOnly
                        enabled: !card.modelData.working
                        Accessible.name: text + " " + card.modelData.name
                        onClicked: page.services.act(card.index, card.modelData.running ? "restart" : "start")
                    }
                    PillButton {
                        text: "Stop"
                        whyNot: App.server.readOnly
                        visible: card.modelData.running
                        enabled: !card.modelData.working
                        Accessible.name: "Stop " + card.modelData.name
                        onClicked: page.services.act(card.index, "stop")
                    }
                    PillButton {
                        text: "Log"
                        Accessible.name: "Log of " + card.modelData.name
                        onClicked: { page.services.openLog(card.index); page.win.go("LogPage") }
                    }
                }
            }
        }
    }
}
