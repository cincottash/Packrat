// One thing of a list as a card of its own: a dot for how it is, its name, labels, and what's known about it. A tap
// opens it, holding it shows what can be done with it.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: one
    property string tone: "idle"              // ok, warn, err, idle: the dot's color, and the state's
    property var chips: []                    // [{text, tone}]
    property string info                      // under the name, cut in its middle
    property string state_                    // "Running, 3 weeks"
    property string more                      // "CPU 1.2%, memory 340 MB"
    readonly property color ink: ({ ok: Theme.ok, warn: Theme.warn, err: Theme.err })[tone] || Theme.muted
    width: parent ? parent.width : 0
    implicitHeight: inside.implicitHeight + 26
    Accessible.name: [text, state_, info].filter(t => t).join(", ")
    background: Rectangle {
        radius: Theme.radius
        color: one.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
        border.color: Theme.border
    }
    contentItem: Item {
        Rectangle { id: dot; x: Theme.margin; y: 13 + (name.implicitHeight - height) / 2; width: 10; height: 10; radius: 5; color: one.tone === "idle" ? Qt.alpha(Theme.muted, 0.6) : one.ink }
        Column {
            id: inside
            anchors { left: dot.right; leftMargin: 12; right: arrow.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            spacing: 6
            Words { id: name; width: parent.width; text: one.text; font.pixelSize: Theme.medium; font.weight: Font.DemiBold; elide: Text.ElideRight }
            Flow {
                width: parent.width
                spacing: 6
                visible: one.chips.length > 0
                Repeater { model: one.chips; Tag { required property var modelData; text: modelData.text; tone: modelData.tone } }
            }
            Muted { width: parent.width; visible: text.length > 0; text: one.info; elide: Text.ElideMiddle }
            Muted { width: parent.width; visible: text.length > 0; text: one.state_; color: one.ink; wrapMode: Text.Wrap }
            Muted { width: parent.width; visible: text.length > 0; text: Theme.whole(one.more); wrapMode: Text.Wrap }
        }
        Icon { id: arrow; anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } width: 20; height: 20; name: "next"; color: Theme.muted }
    }
}
