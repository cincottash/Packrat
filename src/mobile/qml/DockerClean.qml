// What nothing uses any more, to choose what goes. Volumes are never in this list.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneDocker docker: App.docker
    title: "Clean Up"
    subtitle: docker.ticked || "Nothing is ticked"
    needsServer: !docker.sample
    Component.onCompleted: docker.prepareClean()
    Connections {
        target: page.docker
        function onCleaned() { page.win.goBack() }
    }

    Scroller {
        Muted { width: parent.width; wrapMode: Text.Wrap; text: "Only what's ticked goes. Volumes, which hold your programs' data, are never in this list." }
        Words {
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: Theme.muted
            text: page.docker.measuring ? "Looking for what's left over from building images…" : page.docker.leftovers.length ? "" : "There's nothing to clean up."
        }
        Card {
            width: parent.width
            padding: 0
            visible: page.docker.leftovers.length > 0
            Repeater {
                id: rows
                model: page.docker.leftovers
                AbstractButton {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool on: !!page.docker.ticks[modelData.key]
                    width: parent ? parent.width : 0
                    implicitHeight: Math.max(60, words.implicitHeight + 22)
                    Accessible.role: Accessible.CheckBox
                    Accessible.name: modelData.text + ", " + modelData.info
                    Accessible.checked: on
                    Accessible.onPressAction: row.clicked()
                    onClicked: page.docker.setTick(modelData.key, !on)
                    background: Rectangle {
                        color: row.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
                        Rectangle { visible: row.index < rows.count - 1; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
                    }
                    contentItem: Item {
                        Rectangle {
                            id: box
                            x: Theme.margin
                            anchors.verticalCenter: parent.verticalCenter
                            width: 24
                            height: 24
                            radius: 6
                            color: row.on ? Theme.accent : "transparent"
                            border.width: 2
                            border.color: row.on ? Theme.accent : Theme.muted
                            Icon { anchors.centerIn: parent; width: 18; height: 18; visible: row.on; name: "check"; color: Theme.accentText }
                        }
                        Column {
                            id: words
                            anchors { left: box.right; leftMargin: 14; right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
                            spacing: 2
                            Words { width: parent.width; text: row.modelData.text; elide: Text.ElideMiddle }
                            Muted { width: parent.width; text: Theme.whole(row.modelData.info); wrapMode: Text.Wrap }
                            Muted { width: parent.width; visible: text.length > 0; text: row.modelData.note; wrapMode: Text.Wrap }
                        }
                    }
                }
            }
        }
        PillButton {
            width: parent.width
            danger: true
            visible: page.docker.leftovers.length > 0
            enabled: page.docker.ticked.length > 0
            whyNot: App.server.readOnly
            text: page.docker.ticked ? "Remove " + page.docker.ticked : "Remove"
            onClicked: page.docker.clean()
        }
    }
}
