// One title among others: its poster, its name, and one thing about it. A square cover stands on the same line as the
// posters beside it.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: tile
    property string info
    property string iconName
    property string picture
    property bool square: false
    property bool low: false                  // all of them are square: the place is too
    readonly property real place: Math.round(width * (low ? 1 : 1.42))
    implicitHeight: place + 8 + name.implicitHeight + 2 + about.implicitHeight
    focusPolicy: Qt.NoFocus
    Accessible.name: text + (info ? ", " + info : "")
    background: Item {}
    contentItem: Item {
        JellyPicture {
            id: poster
            width: parent.width
            height: tile.square ? width : tile.place
            y: tile.place - height
            corner: 10
            picture: tile.picture
            iconName: tile.iconName
        }
        Rectangle { anchors.fill: poster; radius: poster.corner; visible: tile.pressed; color: Qt.alpha(Theme.text, 0.14) }
        Words {
            id: name
            anchors { left: parent.left; right: parent.right }
            y: tile.place + 8
            text: tile.text
            font.pixelSize: Theme.sp(14)
            elide: Text.ElideRight
            wrapMode: Text.NoWrap
        }
        Muted {
            id: about
            anchors { left: parent.left; right: parent.right; top: name.bottom; topMargin: 2 }
            text: tile.info || " "
            elide: Text.ElideRight
        }
    }
}
