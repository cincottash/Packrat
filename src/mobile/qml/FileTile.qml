// A file or folder among the pictures: a film's poster, or a card with its icon, and its name.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: tile
    property string title                     // under the picture; text: its whole name, for a screen reader
    property string info
    property string kind
    property string picture
    property bool ready: false
    property bool tall: false
    property bool choosing: false
    property bool selected: false
    Accessible.name: text + (info ? ", " + info : "")
    Accessible.checkable: choosing
    Accessible.checked: selected
    contentItem: Item {
        Thumb {
            id: thumb
            width: parent.width
            height: Math.round(width * (tile.tall ? 1.42 : 0.8))
            corner: 12
            iconSize: Math.min(60, Math.round(width * 0.36))
            kind: tile.kind
            picture: tile.picture
            ready: tile.ready
        }
        Rectangle {
            anchors.fill: thumb
            visible: tile.selected || tile.pressed
            radius: thumb.corner
            color: tile.selected ? Qt.alpha(Theme.accent, 0.3) : Qt.alpha(Theme.text, 0.1)
            border.width: tile.selected ? 2 : 0
            border.color: Theme.link
        }
        Tick {
            anchors { right: thumb.right; top: thumb.top; margins: 7 }
            visible: tile.choosing
            on: tile.selected
            overPicture: tile.ready
        }
        Words {
            anchors { left: parent.left; right: parent.right; top: thumb.bottom; topMargin: 6 }
            text: tile.title
            font.pixelSize: Theme.sp(13)
            elide: tile.kind === "folder" ? Text.ElideRight : Text.ElideMiddle
            wrapMode: Text.NoWrap
        }
    }
}
