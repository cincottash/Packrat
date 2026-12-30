// A file or folder in the list: its picture or icon, its name and date, and a button for its menu (or a check mark).
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: row
    property string info
    property string kind
    property string picture
    property bool ready: false
    property bool tall: false                 // pictures in a poster's shape
    property bool choosing: false
    property bool selected: false
    signal more()
    implicitHeight: Math.max(thumb.height + 15, words.implicitHeight + 18)
    Accessible.name: text + (info ? ", " + info : "")
    Accessible.checkable: choosing
    Accessible.checked: selected
    background: Item {
        Rectangle {
            anchors { fill: parent; leftMargin: 10; rightMargin: 10; topMargin: 1; bottomMargin: 1 }
            radius: 16
            color: row.selected ? Qt.alpha(Theme.accent, 0.24) : row.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
        }
    }
    contentItem: Item {
        Thumb {
            id: thumb
            x: 20
            anchors.verticalCenter: parent.verticalCenter
            width: row.tall ? 36 : 44
            height: row.tall ? 54 : 44
            corner: row.tall ? 6 : 10
            kind: row.kind
            picture: row.picture
            ready: row.ready
        }
        Column {
            id: words
            anchors { left: thumb.right; leftMargin: 14; right: side.left; rightMargin: 4; verticalCenter: parent.verticalCenter }
            spacing: 3
            Words { width: parent.width; text: row.text; font.weight: Font.Medium; elide: Text.ElideMiddle; wrapMode: Text.NoWrap }
            Muted { width: parent.width; text: row.info; visible: text.length > 0; elide: Text.ElideRight }
        }
        Item {
            id: side
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            width: Theme.touch
            height: Theme.touch
            IconButton {
                visible: !row.choosing
                iconName: "more"
                iconColor: Theme.muted
                text: "More for " + row.text
                onClicked: row.more()
            }
            Tick { anchors.centerIn: parent; visible: row.choosing; on: row.selected }
        }
    }
}
