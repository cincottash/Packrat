// One setting that is on or off: the whole row is the switch.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: row
    property string info
    property string iconName
    property color iconColor: Theme.text
    property bool on: false                 // what the app has; tapping only asks for the other (toggledTo)
    signal toggledTo(bool on)
    checkable: false
    Accessible.role: Accessible.CheckBox
    Accessible.name: text + (info ? ". " + info : "")
    Accessible.checked: on
    Accessible.onPressAction: row.clicked()
    onClicked: toggledTo(!on)
    implicitHeight: Math.max(60, words.implicitHeight + 22)
    opacity: enabled ? 1 : 0.5
    background: Rectangle { color: row.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent" }
    contentItem: Item {
        Icon {
            id: mark
            x: Theme.margin
            anchors.verticalCenter: parent.verticalCenter
            visible: row.iconName.length > 0
            width: visible ? 24 : 0
            height: 24
            name: row.iconName
            color: row.iconColor
        }
        Column {
            id: words
            anchors { left: mark.right; right: track.left; leftMargin: mark.visible ? 14 : 0; rightMargin: 14; verticalCenter: parent.verticalCenter }
            spacing: 2
            Words { width: parent.width; text: row.text; font.weight: mark.visible ? Font.DemiBold : Font.Normal; wrapMode: Text.Wrap }
            Muted { width: parent.width; text: row.info; wrapMode: Text.Wrap; visible: text.length > 0 }
        }
        Rectangle {
            id: track
            anchors { right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            width: 48
            height: 28
            radius: 14
            color: row.on ? Theme.accent : "transparent"
            border.width: 2
            border.color: row.on ? Theme.accent : Theme.muted
            Rectangle {
                width: row.on ? 20 : 14
                height: width
                radius: width / 2
                y: (parent.height - height) / 2
                x: row.on ? parent.width - width - 4 : 7
                color: row.on ? Theme.accentText : Theme.muted
                Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
            }
        }
    }
}
