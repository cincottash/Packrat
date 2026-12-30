// One Compose stack: its containers, its file, and starting, stopping and updating it as a whole.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneDocker docker: App.docker
    readonly property var s: docker.stack
    readonly property string busy: docker.doings["stack:" + s.name] || ""
    title: s.name || ""
    subtitle: s.folder || ""
    elidePath: true
    needsServer: !docker.sample
    showsLock: true
    onSChanged: if (!s.name && StackView.status === StackView.Active) win.goBack()
    function act(what) { docker.act("stack", s.name, what) }
    function more() { win.openDockerSheet(s.name, s.folder, "stack", s.name) }
    function preview(what, where) { if (where === "more") more() }

    DockerWatch { page: page }
    actions: IconButton { iconName: "more"; text: "More"; onClicked: page.more() }

    Scroller {
        Card {
            width: parent.width
            gap: 12
            Words {
                width: parent.width
                wrapMode: Text.Wrap
                font.weight: Font.DemiBold
                text: page.busy || page.s.state || ""
                color: page.busy ? Theme.warn : page.s.running ? Theme.ok : Theme.text
            }
            Flow {
                width: parent.width
                spacing: 8
                visible: !!page.s.attention || !!page.s.update
                Tag { visible: !!page.s.attention; text: "Needs Attention"; tone: "warn" }
                Tag { visible: !!page.s.update; text: "Update Available"; tone: "info" }
            }
            Words { width: parent.width; visible: text.length > 0; wrapMode: Text.Wrap; color: Theme.muted; text: page.s.whyNot || "" }
        }
        Flow {
            width: parent.width
            spacing: 10
            PillButton { primary: !page.s.running; enabled: !page.busy && !page.s.whyNot; whyNot: App.server.readOnly; text: page.s.running ? "Stop" : "Start"; onClicked: page.act(page.s.running ? "stop" : "start") }
            PillButton { visible: !page.s.down; enabled: !page.busy && !page.s.whyNot; whyNot: App.server.readOnly; text: "Restart"; onClicked: page.act("restart") }
            PillButton { visible: !!page.s.file; enabled: !page.busy && !page.s.whyNot; whyNot: App.server.readOnly; text: "Update"; iconName: "down"; onClicked: page.act("update") }
            PillButton { visible: !!page.s.file; text: App.server.readOnly ? "View File" : "Edit File"; iconName: App.server.readOnly ? "eye" : "edit"; onClicked: page.act("edit") }
            PillButton { visible: !page.s.down; enabled: !page.s.whyNot; text: "Log"; iconName: "log"; onClicked: page.act("log") }
        }
        Card {
            width: parent.width
            heading: "Its Containers"
            padding: 0
            visible: (page.s.members || []).length > 0
            Repeater {
                id: members
                model: page.s.members || []
                ListRow {
                    required property var modelData
                    required property int index
                    width: parent ? parent.width : 0
                    text: modelData.name
                    state_: page.docker.doings[modelData.id] || modelData.state
                    stateColor: ({ ok: Theme.ok, warn: Theme.warn, err: Theme.err })[modelData.tone] || Theme.muted
                    line: index < members.count - 1
                    onClicked: { page.docker.openContainer(modelData.id); page.win.go("DockerContainer") }
                    Icon { width: 22; height: 22; name: "next"; color: Theme.muted }
                }
            }
        }
        Words { width: parent.width; visible: !!page.s.down; color: Theme.muted; wrapMode: Text.Wrap; text: "It has no containers now. Start makes them from its file." }
        Card {
            width: parent.width
            heading: "Details"
            padding: 0
            FactRow { visible: !!page.s.folder; fact: ({ name: "Folder", value: page.s.folder || "", copies: true }); line: !!page.s.files; onCopied: (text) => page.docker.copy(text) }
            FactRow { visible: !!page.s.files; fact: ({ name: "File", value: page.s.files || "" }); line: false }
        }
    }
}
