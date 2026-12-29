// One of several: the whole row picks it.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: choice
    property string info
    property bool on: false
    property bool last: false
    width: parent ? parent.width : 0
    implicitHeight: Math.max(60, words.implicitHeight + 20)
    opacity: enabled ? 1 : 0.45
    Accessible.role: Accessible.RadioButton
    Accessible.checked: on
    Accessible.name: text + ". " + info
    background: Rectangle {
        color: choice.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
        Rectangle { visible: !choice.last; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
    }
    contentItem: Item {
        Rectangle {
            id: dot
            x: Theme.margin + 2   // in the middle of the icons below, the texts in one line with theirs
            anchors.verticalCenter: parent.verticalCenter
            width: 22
            height: 22
            radius: 11
            color: "transparent"
            border.width: 2
            border.color: choice.on ? Theme.accent : Theme.muted
            Rectangle { anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: Theme.accent; visible: choice.on }
        }
        Column {
            id: words
            anchors { left: dot.right; leftMargin: 16; right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            spacing: 2
            Words { width: parent.width; text: choice.text; wrapMode: Text.Wrap }
            Muted { width: parent.width; text: choice.info; visible: text.length > 0; wrapMode: Text.Wrap }
        }
    }
}
