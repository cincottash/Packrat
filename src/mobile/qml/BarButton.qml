// One of a few things to do with what's chosen, in the bar at the bottom: an icon over a word.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: b
    property string iconName
    property color ink: Theme.text
    property string whyNot                    // as in PillButton
    implicitHeight: Math.max(62, words.implicitHeight + 20)
    focusPolicy: Qt.NoFocus
    opacity: enabled && !whyNot ? 1 : 0.35
    Accessible.description: whyNot
    MouseArea { anchors.fill: parent; z: 1; visible: b.whyNot.length > 0; onClicked: b.ApplicationWindow.window.say(b.whyNot) }
    background: Rectangle {
        radius: 18
        color: b.pressed ? Qt.alpha(Theme.text, 0.12) : "transparent"
    }
    contentItem: Item {
        Column {
            id: words
            anchors.centerIn: parent
            width: parent.width
            spacing: 5
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 22
                height: 22
                name: b.iconName
                color: b.ink
            }
            Words {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: b.text
                color: b.ink
                font.pixelSize: Theme.sp(12)
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                elide: Text.ElideRight
            }
        }
    }
}
