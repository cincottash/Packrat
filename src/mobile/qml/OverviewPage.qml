// How the server is: what needs attention, with a button for what helps, how busy it is, and how full its drives are.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneOverview overview: App.overview
    title: "Overview"
    subtitle: overview.server + (overview.server && overview.summary ? ", " : "") + overview.summary
    needsServer: !overview.sample
    showsLock: true
    onShown: overview.look()
    Connections {
        target: App.server
        function onConnected() { page.overview.look() }
    }
    Timer {      // only while it is looked at
        interval: 5000
        repeat: true
        running: page.StackView.status === StackView.Active && App.server.on && !App.locked && Qt.application.state === Qt.ApplicationActive
        onTriggered: page.overview.tick()
        onRunningChanged: if (running) page.overview.look()       // back in front
    }

    actions: [
        IconButton {
            iconName: "refresh"
            text: "Refresh"
            enabled: !page.overview.looking
            onClicked: page.overview.refresh()
        },
        IconButton {
            iconName: "more"
            text: "More"
            onClicked: page.win.openSheet("Overview", "", [
                { text: "Docker", icon: "docker", run: () => page.win.go("DockerPage") },
                { text: "Services", icon: "activity", run: () => page.win.go("ServicesPage") },
                { text: "Guide: What Is Watched", icon: "guide", run: () => page.win.go("GuideArticle", { article: "phone-overview" }) }
            ])
        }
    ]

    // One thing: its sign, what it is, since when, and what can be done.
    component Entry: Item {
        id: entry
        property string icon
        property color tone: Theme.muted
        property string title
        property string info
        property bool waits: false
        default property alias buttons: does.data
        width: parent ? parent.width : 0
        readonly property int slim: Math.max(0, 12 - (Theme.body - 15))      // the pills look lower than their touch
        height: words.implicitHeight + (does.visible ? does.implicitHeight + 10 - slim : 0)
        Icon { width: 22; height: 22; y: 1 + (Theme.sp(20) - 20) / 2; visible: !entry.waits; name: entry.icon; color: entry.tone }
        BusyIndicator { x: -3; y: -3; width: 28; height: 28; visible: entry.waits; running: visible; palette.dark: Theme.accent }
        Column {
            id: words
            x: 34
            width: parent.width - x
            spacing: 1
            Words { width: parent.width; text: entry.title; font.weight: Font.DemiBold; wrapMode: Text.Wrap }
            Muted { width: parent.width; text: Theme.whole(entry.info); visible: text.length > 0; wrapMode: Text.Wrap }
        }
        Flow {
            id: does
            anchors { top: words.bottom; topMargin: 10 - entry.slim / 2 }
            x: 34
            width: parent.width - x
            spacing: 8
            visible: children.length > 1          // (the Repeater is one)
        }
    }

    Scroller {
        gap: 14

        Card {
            width: parent.width
            heading: "Needs Attention"
            padding: 14
            gap: 12
            Entry {
                visible: page.overview.alerts.length === 0
                waits: !page.overview.looked && !page.overview.problem
                icon: page.overview.problem ? "alert" : "check"
                tone: page.overview.problem ? Theme.warn : Theme.ok
                title: page.overview.looked ? "Nothing needs attention" : page.overview.problem ? "It isn't known" : "Asking the server…"
                info: page.overview.looked ? page.overview.fine : page.overview.problem || "It takes a few seconds"
            }
            Repeater {
                model: page.overview.alerts
                Column {
                    id: one
                    required property var modelData
                    required property int index
                    readonly property bool starting: page.overview.starting === modelData.key
                    width: parent ? parent.width : 0
                    spacing: 12
                    Rectangle { width: parent.width; height: 1; color: Theme.border; visible: one.index > 0 }
                    Entry {
                        id: thing
                        icon: one.modelData.icon
                        tone: one.modelData.tone === "err" ? Theme.err : Theme.warn
                        title: one.modelData.title
                        info: one.modelData.text
                        Repeater {
                            model: one.modelData.does
                            PillButton {
                                required property var modelData
                                readonly property bool busy: modelData.key === "start" && one.starting
                                slim: thing.slim
                                text: busy ? "Starting…" : modelData.text
                                enabled: !busy
                                whyNot: modelData.changes ? App.server.readOnly : ""
                                Accessible.name: text + ", " + one.modelData.title
                                onClicked: page.overview.act(one.modelData.key, modelData.key)
                            }
                        }
                    }
                }
            }
            Muted {
                width: parent.width
                visible: page.overview.problem.length > 0 && page.overview.alerts.length > 0
                text: page.overview.problem
                color: Theme.warn
                wrapMode: Text.Wrap
            }
        }

        Card {
            width: parent.width
            heading: "Load"
            padding: 14
            gap: 12
            Meter { width: parent.width; text: "Processor"; value: page.overview.load.cpu || ""; share: page.overview.load.cpuShare || 0 }
            Meter { width: parent.width; text: "Memory"; value: page.overview.load.memory || ""; share: page.overview.load.memoryShare || 0; tone: share > 92 ? Theme.warn : Theme.accent }
        }

        Card {
            width: parent.width
            heading: "Drives"
            padding: 14
            visible: page.overview.drives.length > 0
            Item {
                width: parent.width
                height: rows.implicitHeight - 12      // the rows' own room is part of the card's edge
                Column {
                    id: rows
                    y: -6
                    width: parent.width
                    Repeater {
                        model: page.overview.drives
                        Meter {
                            required property var modelData
                            width: parent ? parent.width : 0
                            text: modelData.name
                            value: modelData.free
                            share: modelData.used
                            tone: modelData.full ? Theme.err : modelData.used > 85 ? Theme.warn : Theme.accent
                            opens: true
                            onClicked: { App.files.open(modelData.path); page.win.go("FilesPage") }
                        }
                    }
                }
            }
        }
    }
}
