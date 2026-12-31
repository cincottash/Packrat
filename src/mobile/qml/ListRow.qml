// A row to tap: an icon, a name, a second line, and on the right a state and buttons.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: row
    property string info
    property string iconName
    property color iconColor: Theme.link
    property bool iconFilled: false
    property string state_                    // a short word on the right ("In use, 4 ms")
    property color stateColor: Theme.muted
    property bool line: true                  // a line under it
    property bool selected: false
    property bool elideMiddle: false          // a long file name keeps its ending
    property int least: 64                    // its height with one line
    default property alias buttons: side.data
    implicitHeight: Math.max(least, words.implicitHeight + 20)
    Accessible.name: text + (info ? ", " + info : "") + (state_ ? ", " + state_ : "")
    background: Rectangle {
        color: row.selected ? Qt.alpha(Theme.accent, 0.22) : row.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
        Rectangle {
            visible: row.line
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 1
            color: Theme.border
        }
    }
    contentItem: Item {
        Icon {
            id: mark
            anchors { left: parent.left; leftMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            visible: row.iconName.length > 0
            width: visible ? 26 : 0
            height: 26
            name: row.selected ? "check" : row.iconName
            color: row.iconColor
            filled: row.iconFilled && !row.selected
        }
        Column {
            id: words
            anchors {
                left: mark.right; leftMargin: row.iconName.length > 0 ? 14 : 0
                right: side.left; rightMargin: side.width > 0 ? 4 : Theme.margin
                verticalCenter: parent.verticalCenter
            }
            spacing: 2
            Words { width: parent.width; text: row.text; elide: row.elideMiddle ? Text.ElideMiddle : Text.ElideRight; wrapMode: row.elideMiddle ? Text.NoWrap : Text.Wrap; maximumLineCount: row.elideMiddle ? 1 : 2 }
            Muted { width: parent.width; text: Theme.whole(row.info); elide: Text.ElideRight; visible: text.length > 0; maximumLineCount: 2; wrapMode: Text.Wrap }
            Muted { width: parent.width; text: row.state_; color: row.stateColor; elide: Text.ElideRight; visible: text.length > 0 }
        }
        Row {
            id: side
            anchors { right: parent.right; rightMargin: width > 0 ? 4 : 0; verticalCenter: parent.verticalCenter }
        }
    }
}
