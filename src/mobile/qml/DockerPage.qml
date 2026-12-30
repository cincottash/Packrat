// Docker on the server: its containers, the Compose stacks they belong to, images, volumes and networks.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneDocker docker: App.docker
    property string tab: "containers"
    property bool searching: false
    title: "Docker"
    subtitle: docker.summary || App.server.name
    needsServer: !docker.sample
    showsLock: true
    covered: doing.visible ? doing.height : 0
    onShown: docker.look()
    Component.onCompleted: docker.search = ""

    function handleBack() {
        if (searching) { closeSearch(); return true }
        if (tab !== "containers") { tab = "containers"; return true }
        return false
    }
    function backClicked() { closeSearch(); win.goBack() }
    function closeSearch() { searching = false; docker.search = "" }
    function preview(what, more) {
        if (what === "search") { searching = true; docker.search = "arr"; return }
        if (what === "more") return win.openDockerSheet("Docker", docker.facts, "page", "")
        tab = what
        tabs.show(what)
        if (more) win.openDockerSheet(more, "", what.slice(0, -1), what === "stacks" ? more : what === "containers" ? docker.containers.find(c => c.name === more).id : more)
    }

    DockerWatch { page: page }

    actions: [
        IconButton {
            iconName: "search"
            text: "Search"
            visible: page.docker.ready
            onClicked: { if (page.searching) page.closeSearch(); else { page.searching = true; searchBox.focusBox(); Qt.inputMethod.show() } }
        },
        IconButton { iconName: "refresh"; text: "Refresh"; enabled: !page.docker.loading; onClicked: page.docker.refresh() },
        IconButton { iconName: "more"; text: "More"; onClicked: page.win.openDockerSheet("Docker", page.docker.facts, "page", "") }
    ]

    TabChips {
        id: tabs
        all: [
            { key: "containers", text: "Containers" }, { key: "stacks", text: "Stacks" }, { key: "images", text: "Images" },
            { key: "volumes", text: "Volumes" }, { key: "networks", text: "Networks" }
        ]
        current: page.tab
        width: parent.width
        height: visible ? Math.max(56, Theme.body + 40) : 0
        visible: !page.tight && page.docker.ready
        onChosen: (key) => { page.closeSearch(); page.tab = key }
    }
    Item {
        id: searchRow
        anchors.top: tabs.bottom
        width: parent.width
        height: page.searching ? searchBox.implicitHeight + 8 : 0
        visible: page.searching
        Field {
            id: searchBox
            x: Theme.margin
            width: parent.width - 2 * Theme.margin
            placeholder: page.tab === "containers" ? "Name, image, stack, port" : page.tab === "stacks" ? "Name, folder, service" : "Name, container"
            hints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            enterKey: Qt.EnterKeySearch
            text: page.docker.search
            onTextChanged: page.docker.search = text
            onAccepted: Qt.inputMethod.hide()
        }
    }
    Loader {
        anchors { left: parent.left; right: parent.right; top: searchRow.bottom; bottom: doing.top }
        sourceComponent: !page.docker.ready ? nothing : ({ containers: containersTab, stacks: stacksTab, images: imagesTab, volumes: volumesTab, networks: networksTab })[page.tab]
    }
    AskingBar { anchors { left: parent.left; right: parent.right; top: searchRow.bottom } on: page.docker.loading && !page.docker.containers.length || page.docker.checking || page.docker.measuring }

    Rectangle {      // what is being done now, and how far it is
        id: doing
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: page.docker.doingNow.length > 0 && !page.tight
        height: visible ? doingText.implicitHeight + 24 : 0
        color: Theme.card
        Rectangle { width: parent.width; height: 1; color: Theme.border }
        BusyIndicator { id: turning; x: Theme.margin; anchors.verticalCenter: parent.verticalCenter; width: 24; height: 24; running: doing.visible; palette.dark: Theme.accent }
        Words {
            id: doingText
            anchors { left: turning.right; leftMargin: 12; right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            text: page.docker.doingNow
            font.pixelSize: Theme.sp(14)
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
    }

    // Nothing to see yet, and what to do about it.
    Component {
        id: nothing
        Scroller {
            Card {
                width: parent.width
                gap: 14
                Row {
                    spacing: 12
                    visible: !page.docker.problem.length
                    BusyIndicator { width: 32; height: 32; running: parent.visible; palette.dark: Theme.accent }
                    Muted { anchors.verticalCenter: parent.verticalCenter; text: "Asking Docker…" }
                }
                Words { width: parent.width; visible: text.length > 0; wrapMode: Text.Wrap; lineHeight: 1.1; text: page.docker.problem }
                Flow {
                    width: parent.width
                    spacing: 10
                    visible: page.docker.problem.length > 0
                    PillButton { primary: true; text: "Try Again"; enabled: !page.docker.loading; onClicked: page.docker.refresh() }
                    PillButton { text: "Open Console"; iconName: "console"; onClicked: page.win.go("ConsolePage") }
                }
            }
        }
    }

    component NoneYet: Words { width: parent ? parent.width : 0; color: Theme.muted; wrapMode: Text.Wrap }
    component Trouble: Card {      // Docker stopped answering: what's below is from before
        width: parent ? parent.width : 0
        visible: page.docker.problem.length > 0
        Words { width: parent.width; wrapMode: Text.Wrap; color: Theme.warn; text: page.docker.problem }
    }
    component NewButton: PillButton { property string what; iconName: "plus"; whyNot: App.server.readOnly; onClicked: page.docker.act("page", "", what) }

    // Images, volumes and networks: rows in one card, each with its sheet.
    component Things: Card {
        id: things
        property var list: []
        property string kind
        width: parent ? parent.width : 0
        padding: 0
        visible: list.length > 0
        Repeater {
            id: rows
            model: things.list
            ListRow {
                required property var modelData
                required property int index
                width: parent ? parent.width : 0
                text: modelData.name
                elideMiddle: true
                info: page.docker.doings[things.kind + ":" + modelData.id] || modelData.info
                state_: modelData.state
                line: index < rows.count - 1
                onClicked: page.win.openDockerSheet(modelData.name, modelData.state, things.kind, modelData.id)
            }
        }
    }

    Component {
        id: containersTab
        Scroller {
            gap: 12
            Trouble {}
            Card {
                width: parent.width
                gap: 12
                visible: !page.searching
                Words { width: parent.width; text: page.docker.facts; wrapMode: Text.Wrap }
                Muted { width: parent.width; visible: text.length > 0; text: page.docker.updates; wrapMode: Text.Wrap }
                PillButton {
                    text: page.docker.checking ? "Checking for Updates…" : "Check for Updates"
                    enabled: !page.docker.checking
                    onClicked: page.docker.act("page", "", "updates")
                }
            }
            Repeater {
                model: page.docker.containers
                ThingCard {
                    required property var modelData
                    readonly property string busy: page.docker.doings[modelData.id] || ""
                    text: modelData.name
                    tone: busy ? "warn" : modelData.tone
                    chips: modelData.chips
                    info: modelData.info
                    state_: busy || modelData.state
                    more: (page.docker.loads[modelData.id] || {}).text || (modelData.running ? "CPU –, memory –" : "")     // its room from the start
                    onClicked: { page.docker.openContainer(modelData.id); page.win.go("DockerContainer") }
                    onPressAndHold: page.win.openDockerSheet(modelData.name, modelData.info, "container", modelData.id)
                }
            }
            NoneYet { visible: page.docker.containers.length === 0; text: page.docker.search ? "Nothing found." : "No containers yet. Under Stacks, New Stack makes the first ones." }
        }
    }
    Component {
        id: stacksTab
        Scroller {
            gap: 12
            Trouble {}
            Repeater {
                model: page.docker.stacks
                ThingCard {
                    required property var modelData
                    readonly property string busy: page.docker.doings["stack:" + modelData.id] || ""
                    text: modelData.name
                    tone: busy ? "warn" : modelData.tone
                    chips: modelData.chips
                    info: modelData.info
                    state_: busy || modelData.state
                    onClicked: { page.docker.openStack(modelData.id); page.win.go("DockerStack") }
                    onPressAndHold: page.win.openDockerSheet(modelData.name, "", "stack", modelData.id)
                }
            }
            NoneYet { visible: page.docker.stacks.length === 0; text: page.docker.search ? "Nothing found." : "No stacks yet. A stack is a compose file and the containers it describes." }
            NewButton { visible: !page.searching; what: "newStack"; text: "New Stack…" }
        }
    }
    Component {
        id: imagesTab
        Scroller {
            Trouble {}
            Things { list: page.docker.images; kind: "image" }
            NoneYet { visible: page.docker.images.length === 0; text: page.docker.search ? "Nothing found." : "No images yet." }
            NewButton { visible: !page.searching; what: "download"; iconName: "down"; text: "Download an Image…" }
        }
    }
    Component {
        id: volumesTab
        Scroller {
            Trouble {}
            Muted { width: parent.width; wrapMode: Text.Wrap; text: "A volume holds a program's own data: its settings, its database." }
            Things { list: page.docker.volumes; kind: "volume" }
            NoneYet { visible: page.docker.volumes.length === 0; text: page.docker.search ? "Nothing found." : "No volumes yet." }
            Flow {
                width: parent.width
                spacing: 10
                visible: !page.searching
                NewButton { what: "newVolume"; text: "New Volume…" }
                PillButton { text: page.docker.measuring ? "Measuring…" : "Measure Sizes"; enabled: !page.docker.measuring; onClicked: page.docker.act("page", "", "measure") }
            }
        }
    }
    Component {
        id: networksTab
        Scroller {
            Trouble {}
            Muted { width: parent.width; wrapMode: Text.Wrap; text: "Containers in the same network reach each other by name." }
            Things { list: page.docker.networks; kind: "network" }
            NoneYet { visible: page.docker.networks.length === 0; text: page.docker.search ? "Nothing found." : "No networks yet." }
            NewButton { visible: !page.searching; what: "newNetwork"; text: "New Network…" }
        }
    }
}
