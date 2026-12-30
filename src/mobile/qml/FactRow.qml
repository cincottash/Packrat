// One fact about a thing: its name on the left, the value on the right; tapping copies the value.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: row
    property var fact: ({})                   // name, value, copies, tone
    property bool line: true                  // a line under it
    signal copied(string text)
    width: parent ? parent.width : 0
    implicitHeight: Math.max(Theme.touch, name.implicitHeight + 18, value.implicitHeight + 18)
    enabled: !!fact.copies
    Accessible.name: fact.name + ": " + fact.value
    onClicked: copied(fact.value)
    background: Rectangle {
        color: row.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
        Rectangle { visible: row.line; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
    }
    contentItem: Item {
        Muted {
            id: name
            x: Theme.margin
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, parent.width * 0.42)
            text: row.fact.name || ""
            wrapMode: Text.Wrap
        }
        Words {
            id: value
            anchors { left: name.right; leftMargin: 14; right: copyMark.left; rightMargin: row.fact.copies ? 8 : 0; verticalCenter: parent.verticalCenter }
            horizontalAlignment: Text.AlignRight
            text: Theme.whole(row.fact.value)
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            color: ({ ok: Theme.ok, warn: Theme.warn, err: Theme.err })[row.fact.tone] || Theme.text
        }
        Icon {
            id: copyMark
            anchors { right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            visible: !!row.fact.copies
            width: visible ? 18 : 0
            height: 18
            name: "copy"
            color: Theme.muted
        }
    }
}
