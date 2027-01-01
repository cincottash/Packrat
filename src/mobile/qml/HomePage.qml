// The first screen: how the server is, and one large button for each part of the app.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    title: App.server.name || Qt.application.name
    showBack: false
    showsLock: true
    onShown: if (App.server.on) App.server.refreshStatus()
    Timer {      // its numbers stay true while it's looked at
        interval: 60000
        repeat: true
        running: page.StackView.status === StackView.Active && Qt.application.state === Qt.ApplicationActive && App.server.on
        onTriggered: if (!App.server.busy) App.server.refreshStatus()
    }

    actions: [
        IconButton {
            iconName: "guide"
            text: "Guide"
            onClicked: page.win.go("GuidePage")
        },
        IconButton {
            iconName: "settings"
            text: "Settings"
            onClicked: page.win.go("SettingsPage")
        }
    ]

    readonly property string state_: App.server.state
    readonly property var status: App.server.status
    // Connecting: what was known the last time, faint, until the server has answered. Nothing jumps then.
    readonly property bool telling: state_ === "on" || state_ === "connecting"
    readonly property real sure: App.server.statusOld ? 0.45 : 1

    // One drive of the server and how full it is; a tap opens it in Files.
    component Drive: AbstractButton {
        id: drive
        property var d: ({})
        width: parent ? parent.width : 0
        implicitHeight: Math.max(Theme.touch, inside.implicitHeight + 18)
        text: d.name || ""
        Accessible.name: text + ", " + d.space + ", " + d.used + "% in use"
        onClicked: { App.files.open(d.path); page.win.go("FilesPage") }
        background: Item {
            Rectangle { anchors { fill: parent; leftMargin: -8; rightMargin: -8 } radius: 10; color: drive.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent" }
        }
        contentItem: Item {
            Column {
                id: inside
                anchors { left: parent.left; right: arrow.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                spacing: 7
                Item {
                    width: parent.width
                    height: Math.max(driveName.implicitHeight, space.implicitHeight)
                    Words { id: driveName; width: Math.min(implicitWidth, parent.width * 0.5); text: drive.text; elide: Text.ElideMiddle }
                    Muted {
                        id: space
                        anchors { right: parent.right; left: driveName.right; leftMargin: 10; baseline: driveName.baseline }
                        horizontalAlignment: Text.AlignRight
                        text: drive.d.space || ""
                        font.pixelSize: Theme.sp(14)
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 11
                        elide: Text.ElideRight
                    }
                }
                Rectangle {
                    width: parent.width
                    height: 6
                    radius: 3
                    color: Theme.track
                    Rectangle {
                        width: Math.max(height, parent.width * Math.min(100, drive.d.used || 0) / 100)
                        height: parent.height
                        radius: 3
                        color: drive.d.full ? Theme.err : drive.d.used > 85 ? Theme.warn : Theme.accent
                    }
                }
            }
            Icon { id: arrow; anchors { right: parent.right; rightMargin: -4; verticalCenter: parent.verticalCenter } width: 18; height: 18; name: "next"; color: Theme.muted }
        }
    }

    Scroller {
        gap: 12

        Card {
            width: parent.width
            gap: 12
            visible: page.state_ !== "none"
            Item {
                width: parent.width
                height: Math.max(pill.height, 36)
                Rectangle {
                    id: pill
                    anchors.verticalCenter: parent.verticalCenter
                    width: pillText.implicitWidth + 24
                    height: pillText.implicitHeight + 10
                    radius: height / 2
                    color: page.state_ === "on" ? Theme.okBg : page.state_ === "failed" ? Theme.errBg : Theme.track
                    Words {
                        id: pillText
                        anchors.centerIn: parent
                        text: ({ on: "Connected", connecting: "Connecting…", failed: "Not Connected", off: "Disconnected" })[page.state_] || ""
                        color: page.state_ === "on" ? Theme.ok : page.state_ === "failed" ? Theme.err : Theme.text
                        font.pixelSize: Theme.sp(14)
                        font.weight: Font.DemiBold
                    }
                }
                Muted {
                    anchors { left: pill.right; leftMargin: 10; right: again.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    text: App.server.through
                    font.pixelSize: Theme.sp(14)
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 11
                    elide: Text.ElideRight
                }
                IconButton {
                    id: again
                    anchors { right: parent.right; rightMargin: -14; verticalCenter: parent.verticalCenter }
                    visible: page.state_ === "on"
                    width: visible ? implicitWidth : 0      // larger than the line it's in: only its touch goes over the edge
                    iconSize: 20
                    iconName: "refresh"
                    iconColor: Theme.muted
                    text: "Refresh the Status"
                    onClicked: App.server.refreshStatus()
                }
            }
            Words {
                width: parent.width
                visible: page.state_ === "failed" && text.length > 0
                text: App.server.error
                wrapMode: Text.Wrap
                color: Theme.muted
            }

            Item {
                width: parent.width
                height: jelly.implicitHeight
                visible: page.telling && page.status.jellyfin !== undefined
                opacity: page.sure
                Words { id: jelly; text: "Jellyfin" }
                Words {
                    anchors.right: parent.right
                    text: page.status.jellyfin || ""
                    color: page.status.jellyfinRuns ? Theme.ok : Theme.err
                }
            }
            Item {
                width: parent.width
                height: upName.implicitHeight
                visible: page.telling && page.status.up !== undefined
                opacity: page.sure
                Words { id: upName; text: "Running For" }
                Muted {
                    anchors { right: parent.right; left: upName.right; leftMargin: 10; baseline: upName.baseline }
                    horizontalAlignment: Text.AlignRight
                    font.pixelSize: Theme.sp(14)
                    fontSizeMode: Text.HorizontalFit          // large text: a little smaller rather than cut off
                    minimumPixelSize: 11
                    text: page.status.up || ""
                    elide: Text.ElideRight
                }
            }
            Column {
                width: parent.width
                height: implicitHeight - 9        // the last one's own room is part of the card's edge
                visible: page.telling && (page.status.drives || []).length > 0
                opacity: page.sure
                Rectangle { width: parent.width; height: 1; color: Theme.border; visible: page.status.up !== undefined || page.status.jellyfin !== undefined }
                Repeater {
                    model: page.status.drives || []
                    Drive { required property var modelData; d: modelData }
                }
            }

            Flow {
                width: parent.width
                spacing: 10
                visible: page.state_ === "failed" || page.state_ === "off"
                PillButton {
                    visible: !!App.server.newKey.now
                    primary: true
                    text: "Compare the Keys"
                    onClicked: page.win.go("NewKeyPage")
                }
                PillButton {
                    primary: !App.server.newKey.now
                    text: page.state_ === "off" ? "Connect" : "Try Again"
                    onClicked: App.server.connectNow()
                }
                PillButton {
                    visible: App.network.tailscaleInstalled && !App.network.tailscaleOn && App.network.hasTailscaleAddress
                    enabled: !App.network.tailscaleBusy
                    text: App.network.tailscaleBusy ? "Turning On…" : "Turn On Tailscale"
                    onClicked: App.network.turnTailscale(true)
                }
                PillButton {
                    visible: page.state_ === "failed" && !App.server.offline
                    text: "Edit"
                    onClicked: page.win.go("ServerForm", { old: App.server.name })
                }
                PillButton {
                    visible: page.state_ === "failed" && !App.server.offline
                    text: "What Can I Do?"
                    onClicked: page.win.go("GuideArticle", { article: "server-wont" })
                }
            }
        }

        Card {
            width: parent.width
            gap: 14
            visible: page.state_ === "none"
            Words { width: parent.width; text: "Add Your Server"; font.pixelSize: Theme.sp(18); font.weight: Font.DemiBold; wrapMode: Text.Wrap }
            Words {
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.muted
                text: "Its files, config files, services and console are then a tap away, at home and, with Tailscale, anywhere else."
            }
            Flow {
                width: parent.width
                spacing: 10
                PillButton { primary: true; text: "Add a Server"; iconName: "plus"; onClicked: page.win.go("ServerForm") }
                PillButton { text: "Show Me How"; onClicked: page.win.go("GuideArticle", { article: "phone" }) }
            }
        }

        Grid {
            id: grid
            width: parent.width
            columns: width >= 520 ? 3 : 2
            spacing: 12
            Repeater {
                model: [
                    { text: "Overview", icon: "overview", page: "OverviewPage" },
                    { text: "Jellyfin", icon: "jellyfin", page: "JellyfinPage" },
                    { text: "Files", icon: "folder", page: "FilesPage" },
                    { text: "Config Files", icon: "text", page: "ConfigsPage" },
                    { text: "Console", icon: "console", page: "ConsolePage" },
                    { text: "Network", icon: "network", page: "NetworkPage" },
                    { text: "Docker", icon: "docker", page: "DockerPage" },
                    { text: "Services", icon: "activity", page: "ServicesPage" },
                    { text: "Tailscale", icon: "devices", page: "TailscalePage" },
                    { text: "Servers", icon: "servers", page: "ServersPage" }
                ]
                AbstractButton {
                    id: tile
                    required property var modelData
                    width: (grid.width - grid.spacing * (grid.columns - 1)) / grid.columns
                    height: Math.max(94, name.implicitHeight + 68)
                    text: modelData.text
                    onClicked: page.win.go(modelData.page)
                    background: Rectangle {
                        radius: Theme.radius
                        color: tile.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                        border.color: Theme.border
                    }
                    contentItem: Item {
                        Icon { x: 15; y: 14; width: 28; height: 28; name: tile.modelData.icon; color: Theme.link }
                        Words {
                            id: name
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 16; rightMargin: 8; bottomMargin: 14 }
                            text: tile.text
                            font.pixelSize: Theme.medium
                            font.weight: Font.DemiBold
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
        }
    }
}
