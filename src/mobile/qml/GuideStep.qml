// A step of an article: its number, or a tick when it's done. What the app can't see by itself is ticked by the user.
import QtQuick
import QtQuick.Controls.Basic

Item {
    id: root
    property var step: ({})
    property var progress: ({ state: "later", text: "", seen: false })
    signal ticked(bool on)
    readonly property bool done: progress.state === "done"
    property bool unfolded: false
    implicitHeight: words.implicitHeight + 24

    AbstractButton {
        id: mark
        // The circle is smaller than what a finger needs.
        x: -9
        y: 9
        width: Theme.touch
        height: Theme.touch
        focusPolicy: Qt.NoFocus
        enabled: !root.progress.seen
        text: "Step " + (root.step.step + 1) + ", " + root.step.text
        Accessible.role: Accessible.CheckBox
        Accessible.checked: root.done
        onClicked: root.ticked(!root.done)
        contentItem: Item {
            Rectangle {
                anchors.centerIn: parent
                width: 30
                height: 30
                radius: 15
                color: root.done ? Theme.okBg : root.progress.state === "now" ? Theme.accent : mark.pressed ? Qt.alpha(Theme.text, 0.12) : "transparent"
                border.width: root.progress.state === "now" ? 0 : 1.5
                border.color: root.done ? Theme.ok : Qt.alpha(Theme.muted, 0.7)
                Icon { anchors.centerIn: parent; width: 17; height: 17; visible: root.done; name: "check"; color: Theme.ok }
                Words {
                    anchors.centerIn: parent
                    visible: !root.done
                    text: root.step.step + 1
                    font.pixelSize: 14
                    font.weight: Font.Bold
                    color: root.progress.state === "now" ? Theme.accentText : Theme.muted
                }
            }
        }
        background: Item {}
    }
    Column {
        id: words
        anchors { left: parent.left; leftMargin: 46; right: parent.right }
        y: 22
        Words {
            id: title
            width: parent.width
            text: root.step.text
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
        GuideWords {
            id: how
            width: parent.width
            topPadding: 5
            visible: root.done
            words: "Done." + (root.progress.text ? " " + root.progress.text : "")
            more: root.unfolded ? "Hide" : "Show&nbsp;How"
        }
        Column {
            width: parent.width
            visible: !root.done || root.unfolded
            Repeater {
                model: root.step.blocks
                GuideBlock {
                    required property var modelData
                    width: words.width
                    block: modelData
                    // The server's address in Tailscale is known by now: it's taken from here.
                    offer: modelData.kind === "open" && root.step.done === "server-address" && App.network.offer.length > 0
                }
            }
        }
        // Only on the next one: a page full of buttons would hide what to do.
        AbstractButton {
            id: say
            visible: root.progress.state === "now" && !root.step.done
            x: -8
            width: sayText.implicitWidth + 16
            height: Math.max(Theme.touch, sayText.implicitHeight + 12)
            text: "Mark as Done"
            onClicked: root.ticked(true)
            background: Rectangle { radius: 14; color: say.pressed ? Qt.alpha(Theme.text, 0.08) : "transparent" }
            contentItem: Item { Words { id: sayText; anchors.centerIn: parent; text: say.text; color: Theme.link; font.pixelSize: Theme.sp(14); font.weight: Font.DemiBold } }
        }
    }
    // A step that's done opens and closes with a tap on its name or the line under it.
    AbstractButton {
        id: fold
        x: words.x - 8
        y: words.y - 8
        width: words.width + 16
        height: title.implicitHeight + how.implicitHeight + 16
        visible: root.done
        text: root.unfolded ? "Hide" : "Show How"
        Accessible.name: root.step.text + ", " + text
        onClicked: root.unfolded = !root.unfolded
        background: Rectangle { radius: 14; color: fold.pressed ? Qt.alpha(Theme.text, 0.08) : "transparent" }
        contentItem: Item {}
    }
}
