// A finger-sized button with an icon. Its text is what a screen reader says.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: b
    property string iconName
    property color iconColor: Theme.text
    property bool filled: false
    property int iconSize: 24
    implicitWidth: Theme.touch
    implicitHeight: Theme.touch
    focusPolicy: Qt.NoFocus
    opacity: enabled ? 1 : 0.35
    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            width: b.iconSize
            height: b.iconSize
            name: b.iconName
            color: b.iconColor
            filled: b.filled
        }
    }
    background: Rectangle {
        radius: width / 2
        color: b.pressed ? Qt.alpha(Theme.text, 0.14) : "transparent"
    }
}
