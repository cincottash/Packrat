// A screen's parts, side by side at its top: the chosen one is filled. They scroll sideways when they don't fit.
import QtQuick
import QtQuick.Controls.Basic

ChipRow {
    id: tabs
    property var all: []                      // [{key, text}]
    property string current
    signal chosen(string key)
    function show(key) { reveal(all.findIndex(t => t.key === key)) }
    model: all
    delegate: AbstractButton {
        id: chip
        required property var modelData
        required property int index
        readonly property bool on: tabs.current === modelData.key
        height: tabs.height
        width: chipText.implicitWidth + 32
        text: modelData.text
        Accessible.role: Accessible.PageTab
        Accessible.name: modelData.text
        Accessible.selected: on
        onClicked: { tabs.chosen(modelData.key); tabs.reveal(index) }
        contentItem: Item {
            Rectangle {
                anchors.centerIn: parent
                width: parent.width
                height: Math.min(parent.height - 14, chipText.implicitHeight + 18)
                radius: height / 2
                color: chip.on ? Theme.accent : chip.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                border.width: chip.on ? 0 : 1
                border.color: Theme.border
                Words { id: chipText; anchors.centerIn: parent; text: chip.modelData.text; color: chip.on ? Theme.accentText : Theme.text; font.weight: Font.DemiBold; font.pixelSize: Theme.sp(14) }
            }
        }
    }
}
