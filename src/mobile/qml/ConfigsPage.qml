// The server's config files: the pinned ones first, then those found in the usual places.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneConfigs configs: App.configs
    title: "Config Files"
    subtitle: App.server.name
    needsServer: true

    function lookOnce() { if (App.server.on && !configs.looked && !configs.loading) configs.look() }
    onShown: lookOnce()
    Connections {
        target: App.server
        function onConnected() { page.lookOnce() }
    }

    actions: IconButton {
        iconName: "refresh"
        text: "Look Again"
        enabled: !page.configs.loading
        onClicked: page.configs.look()
    }

    function edit(path) {
        configs.open(path)
        win.go("EditorPage")
    }

    function preview(what) { if (what === "open" && configs.found.length) edit(configs.found[0].path) }

    component FileRow: ListRow {
        id: row
        required property var modelData
        required property int index
        property bool isPinned: false
        property int total: 0
        width: parent ? parent.width : 0
        text: modelData.name
        info: modelData.info
        elideMiddle: true
        iconName: "text"
        line: index < total - 1
        onClicked: page.edit(modelData.path)
        IconButton {
            iconName: "bookmark"
            filled: row.isPinned
            iconColor: row.isPinned ? Theme.link : Theme.muted
            text: (row.isPinned ? "Unpin " : "Pin ") + row.modelData.name
            onClicked: page.configs.togglePin(row.modelData.path)
        }
    }

    Scroller {
        Card {
            width: parent.width
            heading: "Pinned"
            padding: 0
            visible: page.configs.pinned.length > 0
            Repeater {
                id: pinnedRows
                model: page.configs.pinned
                FileRow { isPinned: true; total: pinnedRows.count }
            }
        }
        Card {
            width: parent.width
            heading: "Found on the Server"
            padding: 0
            visible: page.configs.found.length > 0
            Repeater {
                id: foundRows
                model: page.configs.found
                FileRow { total: foundRows.count }
            }
        }
        Row {
            spacing: 12
            visible: page.configs.loading
            BusyIndicator { width: 32; height: 32; running: parent.visible; palette.dark: Theme.accent }
            Muted { anchors.verticalCenter: parent.verticalCenter; text: "Looking through the server…" }
        }
        Words {
            width: parent.width
            visible: page.configs.looked && !page.configs.loading && page.configs.found.length === 0 && page.configs.pinned.length === 0
            color: Theme.muted
            wrapMode: Text.Wrap
            text: "No config files were found in the usual places (docker-compose.yml, .env, .conf and the like in the home folder, /opt, /srv and /etc)."
        }
        PillButton {
            iconName: "plus"
            text: "Add a File…"
            onClicked: page.configs.addFile()
        }
        Muted {
            width: parent.width
            wrapMode: Text.Wrap
            text: "Tap a file to " + (App.server.readOnly ? "read" : "edit") + " it. Pinned files stay at the top. Any other text file opens from Files."
        }
    }
}
