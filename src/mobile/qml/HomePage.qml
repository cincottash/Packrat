// The first screen: how the server is, and one large button for each part of the app.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    title: App.server.name || Qt.application.name
    showBack: false
    onShown: if (App.server.on) App.server.refreshStatus()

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

    Scroller {
        gap: 12

        Card {
            width: parent.width
            gap: 12
            visible: page.state_ !== "none"
            Item {
                width: parent.width
                height: Math.max(pill.height, again.visible ? again.height : 0)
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
                        text: ({ on: "Connected", connecting: "Connecting...", failed: "Not Connected", off: "Disconnected" })[page.state_] || ""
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
                    anchors { right: parent.right; rightMargin: -10; verticalCenter: parent.verticalCenter }
                    visible: page.state_ === "on"
                    width: visible ? 40 : 0
                    height: 36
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

            Column {
                width: parent.width
                spacing: 10
                visible: page.state_ === "on" && page.status.used !== undefined
                Item {
                    width: parent.width
                    height: Math.max(driveName.implicitHeight, space.implicitHeight)
                    Words { id: driveName; text: page.status.drive || "" }
                    Muted {
                        id: space
                        anchors { right: parent.right; left: driveName.right; leftMargin: 10; baseline: driveName.baseline }
                        horizontalAlignment: Text.AlignRight
                        text: page.status.space || ""
                        font.pixelSize: Theme.sp(14)
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 11
                        elide: Text.ElideRight
                    }
                }
                Rectangle {
                    width: parent.width
                    height: 8
                    radius: 4
                    color: Theme.track
                    Rectangle {
                        width: parent.width * Math.min(100, page.status.used || 0) / 100
                        height: 8
                        radius: 4
                        color: (page.status.used || 0) >= 90 ? Theme.err : Theme.accent
                    }
                }
            }
            Item {
                width: parent.width
                height: jelly.implicitHeight
                visible: page.state_ === "on" && page.status.jellyfin !== undefined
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
                visible: page.state_ === "on" && page.status.up !== undefined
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

            Flow {
                width: parent.width
                spacing: 10
                visible: page.state_ === "failed" || page.state_ === "off"
                PillButton {
                    primary: true
                    text: page.state_ === "off" ? "Connect" : "Try Again"
                    onClicked: App.server.connectNow()
                }
                PillButton {
                    visible: App.network.tailscaleInstalled && !App.network.tailscaleOn && App.network.hasTailscaleAddress
                    enabled: !App.network.tailscaleBusy
                    text: App.network.tailscaleBusy ? "Turning On..." : "Turn On Tailscale"
                    onClicked: App.network.turnTailscale(true)
                }
                PillButton {
                    visible: page.state_ === "failed"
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
                    { text: "Files", icon: "folder", page: "FilesPage" },
                    { text: "Config Files", icon: "text", page: "ConfigsPage" },
                    { text: "Console", icon: "console", page: "ConsolePage" },
                    { text: "Network", icon: "network", page: "NetworkPage" },
                    { text: "Docker", icon: "docker", page: "DockerPage" },
                    { text: "Services", icon: "refresh", page: "ServicesPage" },
                    { text: "Tailscale", icon: "devices", page: "TailscalePage" },
                    { text: "Servers", icon: "servers", page: "ServersPage" }
                ]
                AbstractButton {
                    id: tile
                    required property var modelData
                    width: (grid.width - grid.spacing * (grid.columns - 1)) / grid.columns
                    height: Math.max(116, name.implicitHeight + 76)
                    text: modelData.text
                    onClicked: page.win.go(modelData.page)
                    background: Rectangle {
                        radius: Theme.radius
                        color: tile.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                        border.color: Theme.border
                    }
                    contentItem: Item {
                        Icon { x: 16; y: 16; width: 28; height: 28; name: tile.modelData.icon; color: Theme.link }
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
