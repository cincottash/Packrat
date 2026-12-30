// A command for the server: to copy, or to be typed into the app's own console, where Enter is left to the user.
import QtQuick

Rectangle {
    id: frame
    property string command
    property bool run: true                   // it's for the server's console
    width: parent ? parent.width : 0
    height: code.implicitHeight + 28 + buttons.implicitHeight + 10
    implicitHeight: height
    radius: Theme.radius
    color: Theme.c.log_bg
    border.color: Theme.border
    Text {
        id: code
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 14 }
        text: frame.command
        textFormat: Text.PlainText
        wrapMode: Text.Wrap       // between words, and inside a long address
        font.family: "JetBrains Mono"
        font.pixelSize: Theme.sp(14)
        color: Theme.text
    }
    Flow {
        id: buttons
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 10 }
        spacing: 8
        PillButton {
            visible: frame.run
            text: "Type Into the Console"
            iconName: "console"
            width: Math.min(implicitWidth, parent.width)
            onClicked: { App.console.typeLater(frame.command); Window.window.go("ConsolePage") }
        }
        PillButton { text: "Copy"; iconName: "copy"; onClicked: App.guide.copy(frame.command) }
    }
}
