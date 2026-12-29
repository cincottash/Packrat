// A text box with its name above it.
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: field
    property string label
    property string info
    property alias text: box.text
    property alias placeholder: box.placeholderText
    property alias hints: box.inputMethodHints
    property alias echo: box.echoMode
    property int enterKey: Qt.EnterKeyDefault
    signal accepted()
    function focusBox() { box.forceActiveFocus() }
    function pasteInto() { box.selectAll(); box.paste() }
    spacing: 6

    Muted {
        width: parent.width
        text: field.label
        visible: text.length > 0
        wrapMode: Text.Wrap
    }
    TextField {
        id: box
        width: parent.width
        implicitHeight: Math.max(Theme.touch, contentHeight + 24)
        leftPadding: 14
        rightPadding: 14
        font.pixelSize: Theme.medium
        color: Theme.text
        placeholderTextColor: Qt.alpha(Theme.muted, 0.75)
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentText
        selectByMouse: true
        EnterKey.type: field.enterKey
        Accessible.name: field.label
        onAccepted: field.accepted()
        background: Rectangle {
            radius: Theme.radius
            color: Theme.input
            border.color: box.activeFocus ? Theme.accent : Theme.border
            border.width: box.activeFocus ? 2 : 1
        }
    }
    Muted {
        width: parent.width
        text: field.info
        visible: text.length > 0
        wrapMode: Text.Wrap
    }
}
