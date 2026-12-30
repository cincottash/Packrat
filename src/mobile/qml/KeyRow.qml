// The keys a phone's keyboard lacks, in one row above it that can be pushed sideways. Held down, arrows repeat.
import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: row
    property var keys: []                     // [{key, text, icon, on}]
    property bool tight: false                // little room (held sideways): lower keys
    readonly property int usual: tight ? 40 : Math.max(52, Theme.sp(18) + 32)
    signal pressed(string key)
    height: usual
    color: Theme.card
    Rectangle { width: parent.width; height: 1; color: Theme.border }
    ListView {
        id: list
        anchors.fill: parent
        anchors.topMargin: 1
        orientation: ListView.Horizontal
        boundsBehavior: Flickable.StopAtBounds
        leftMargin: 6
        rightMargin: 6
        spacing: 4
        // Spread over the width when they all fit.
        readonly property real room: (width - leftMargin - rightMargin - spacing * (count - 1)) / Math.max(1, count)
        model: row.keys
        delegate: AbstractButton {
            id: k
            required property var modelData
            readonly property bool repeats: ["up", "down", "left", "right", "backspace"].includes(modelData.key)
            width: Math.max(Theme.touch, label.implicitWidth + 20, list.room)
            height: list.height
            focusPolicy: Qt.NoFocus
            autoRepeat: repeats
            autoRepeatDelay: 380
            autoRepeatInterval: 45
            text: modelData.name || modelData.text || modelData.key
            onClicked: row.pressed(modelData.key)
            contentItem: Item {
                Words {
                    id: label
                    anchors.centerIn: parent
                    visible: !k.modelData.icon
                    text: k.modelData.text || ""
                    font.pixelSize: Theme.sp(15)
                    font.weight: Font.Medium
                    color: k.modelData.on ? Theme.accentText : Theme.text
                }
                Icon {
                    anchors.centerIn: parent
                    visible: !!k.modelData.icon
                    width: 22
                    height: 22
                    name: k.modelData.icon || ""
                }
            }
            background: Item {
                Rectangle {
                    anchors.fill: parent
                    anchors.topMargin: row.tight ? 3 : 6
                    anchors.bottomMargin: row.tight ? 3 : 6
                    radius: 8
                    color: k.modelData.on ? Theme.accent : k.pressed ? Qt.alpha(Theme.text, 0.22) : Qt.alpha(Theme.text, 0.07)
                }
            }
        }
    }
}
