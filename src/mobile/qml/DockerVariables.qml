// The settings a container was started with. Passwords and tokens stay hidden until they're tapped.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneDocker docker: App.docker
    property var shown_: ({})                 // the hidden ones that were tapped, by name
    title: "Variables"
    subtitle: docker.container.name || ""
    needsServer: !docker.sample

    Scroller {
        Muted { width: parent.width; visible: page.docker.variables.length > 0; wrapMode: Text.Wrap; text: "They're set in the stack's file, under environment. A tap copies one; a hidden one is shown first." }
        Words { width: parent.width; visible: text.length > 0; wrapMode: Text.Wrap; color: Theme.muted; text: page.docker.variablesNote }
        Card {
            width: parent.width
            padding: 0
            visible: page.docker.variables.length > 0
            Repeater {
                id: rows
                model: page.docker.variables
                ListRow {
                    required property var modelData
                    required property int index
                    readonly property bool hidden: modelData.secret && !page.shown_[modelData.name]
                    width: parent ? parent.width : 0
                    text: modelData.name
                    info: hidden ? "Hidden" : modelData.value || "(empty)"
                    line: index < rows.count - 1
                    onClicked: {
                        if (!hidden) return page.docker.copy(modelData.value)
                        const all = Object.assign({}, page.shown_)
                        all[modelData.name] = true
                        page.shown_ = all
                    }
                    Icon { width: 20; height: 20; name: parent && parent.parent && hidden ? "eye" : "copy"; color: Theme.muted }
                }
            }
        }
    }
}
