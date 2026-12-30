// A text box with its name above it, and under it what it's for or, in red, what's wrong with what's in it.
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: field
    property string label
    property string info
    property string wrong
    property bool checked: false              // it may have to say what's wrong: the line for that is there from the start
    property alias text: box.text
    property alias placeholder: box.placeholderText
    property alias hints: box.inputMethodHints
    property alias echo: box.echoMode
    property int enterKey: Qt.EnterKeyDefault
    signal accepted()
    signal edited()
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
        Accessible.description: field.wrong || field.info
        passwordCharacter: "\u2022"
        font.letterSpacing: echoMode === TextInput.Password && length > 0 ? 2 : 0      // its dots don't touch
        onTextEdited: {
            field.wrong = ""
            field.edited()
        }
        onAccepted: field.accepted()
        background: Rectangle {
            radius: Theme.radius
            color: Theme.input
            border.color: field.wrong ? Theme.err : box.activeFocus ? Theme.accent : Theme.border
            border.width: box.activeFocus || field.wrong ? 2 : 1
        }
    }
    Muted {
        width: parent.width
        text: field.wrong || field.info || (field.checked ? " " : "")
        color: field.wrong ? Theme.err : Theme.muted
        visible: text.length > 0
        wrapMode: Text.Wrap
    }
}
