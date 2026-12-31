// One container: how it is, how busy, what can be done with it, and what's known about it.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneDocker docker: App.docker
    readonly property var c: docker.container
    readonly property string busy: docker.doings[c.id] || docker.doings["stack:" + c.stack] || ""
    readonly property var load: docker.loads[c.id] || null
    readonly property bool measured: !!load || !!c.running
    title: c.name || ""
    subtitle: c.image || ""
    needsServer: !docker.sample
    showsLock: true
    // Removed, or made again under another id meanwhile.
    onCChanged: if (!c.name && StackView.status === StackView.Active) win.goBack()
    function more() { win.openDockerSheet(c.name, c.image, "container", c.id) }
    function act(what) { docker.act("container", c.id, what) }
    function preview(what, where) { if (where === "more") more(); else if (where === "end") scroller.contentY = Math.max(0, scroller.contentHeight - scroller.height) }

    DockerWatch { page: page }
    actions: IconButton { iconName: "more"; text: "More"; onClicked: page.more() }

    component Meter: Column {
        property string name
        property string value
        property real part: 0
        property bool bar: false               // there from the start, also at 0%: what stands below keeps its place
        width: parent ? parent.width : 0
        spacing: 6
        Item {
            width: parent.width
            height: Math.max(meterName.implicitHeight, meterValue.implicitHeight)
            Muted { id: meterName; text: name }
            Words { id: meterValue; anchors { right: parent.right; left: meterName.right; leftMargin: 12 } horizontalAlignment: Text.AlignRight; text: Theme.whole(value); wrapMode: Text.Wrap }
        }
        Rectangle {
            width: parent.width
            height: 6
            radius: 3
            color: Theme.track
            visible: bar
            Rectangle { visible: part > 0; width: Math.max(6, parent.width * part); height: 6; radius: 3; color: part > 0.9 ? Theme.warn : Theme.accent }
        }
    }

    Scroller {
        id: scroller
        Card {
            width: parent.width
            gap: 12
            Words {
                width: parent.width
                wrapMode: Text.Wrap
                font.weight: Font.DemiBold
                text: page.busy || page.c.state || ""
                color: page.busy ? Theme.warn : ({ ok: Theme.ok, warn: Theme.warn, err: Theme.err })[page.c.tone] || Theme.text
            }
            Flow {
                width: parent.width
                spacing: 8
                visible: (page.c.chips || []).length > 0
                Repeater { model: page.c.chips || []; Tag { required property var modelData; text: modelData.text; tone: modelData.tone } }
            }
            Meter { visible: page.measured; bar: true; name: "CPU"; value: page.load ? page.load.cpu : "–"; part: page.load ? page.load.cpuPart : 0 }
            Meter { visible: page.measured; bar: true; name: "Memory"; value: page.load ? page.load.memory : "–"; part: page.load ? page.load.memoryPart : 0 }
            Meter { visible: page.measured && (!page.load || !!page.load.network); name: "Network In / Out"; value: page.load ? page.load.network : "–" }
            Meter { visible: page.measured && (!page.load || !!page.load.disk); name: "Disk Read / Written"; value: page.load ? page.load.disk : "–" }
        }
        Flow {
            width: parent.width
            spacing: 10
            PillButton { visible: !!page.c.web; primary: true; iconName: "open"; text: "Open Web Page"; onClicked: page.act("web") }
            PillButton {
                primary: !page.c.alive && !page.c.web
                whyNot: App.server.readOnly
                enabled: !page.busy
                text: page.c.paused ? "Resume" : page.c.alive ? "Stop" : "Start"
                onClicked: page.act(page.c.paused ? "resume" : page.c.alive ? "stop" : "start")
            }
            PillButton { visible: !!page.c.alive; enabled: !page.busy; whyNot: App.server.readOnly; text: "Restart"; onClicked: page.act("restart") }
            PillButton { text: "Log"; iconName: "log"; onClicked: page.act("log") }
            PillButton { visible: !!page.c.running; text: "Console Inside"; iconName: "console"; onClicked: page.act("inside") }
            PillButton { visible: !page.c.whyNotUpdate; enabled: !page.busy; whyNot: App.server.readOnly; text: "Update"; iconName: "down"; onClicked: page.act("update") }
        }
        Card {
            width: parent.width
            padding: 0
            visible: !!page.c.stack
            ListRow {
                width: parent.width
                text: page.c.stack || ""
                info: "Its stack"
                iconName: "docker"
                line: false
                onClicked: { page.docker.openStack(page.c.stack); page.win.go("DockerStack") }
                Icon { width: 22; height: 22; name: "next"; color: Theme.muted }
            }
        }
        Card {
            width: parent.width
            heading: "Details"
            padding: 0
            Repeater {
                id: facts
                model: page.c.facts || []
                FactRow {
                    required property var modelData
                    required property int index
                    fact: modelData
                    line: index < facts.count - 1
                    onCopied: (text) => page.docker.copy(text)
                }
            }
        }
        PillButton { width: parent.width; text: "Variables"; iconName: "text"; onClicked: page.act("variables") }
    }
}
