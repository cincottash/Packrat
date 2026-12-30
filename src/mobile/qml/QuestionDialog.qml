// One question: a title, what it means, sometimes a box to type in, and its buttons. The first button is the "yes".
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Popup {
    id: dialog
    property var question: ({})               // title, text, input ("", "text", "password"), typed, buttons, danger, checked, trouble
    property var check: null                  // what's wrong with what was typed (a function), when the question is a checked one
    property bool answered_: false
    signal answered(int button, string typed)
    readonly property int below: Math.max(App.safeBottom, App.keyboard)
    readonly property real space: parent ? parent.height - App.safeTop - below : 624
    readonly property int edge: space < 190 ? 4 : 12       // above and below it
    readonly property real room: space - 2 * edge
    // Held sideways the keyboard leaves room for the box alone; its Done is the "yes", and without it all is back.
    readonly property bool tight: !!question.input && room < 190

    parent: Overlay.overlay
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.NoAutoClose           // Back: Main.qml and AppPage.qml call stepBack()
    function stepBack() { give(-1) }
    width: parent ? Math.min(parent.width - App.safeLeft - App.safeRight - 32, 460) : 360
    height: Math.min(implicitHeight, room)
    implicitHeight: tight ? words.implicitHeight + 28 : words.implicitHeight + buttonGrid.implicitHeight + 60
    x: parent ? (parent.width - width) / 2 : 0
    y: App.safeTop + edge + Math.max(0, (room - height) / 2)
    Overlay.modal: Rectangle { color: "#99000000" }

    function ask(q) {
        question = q
        answered_ = false
        box.text = q.typed || ""
        box.wrong = q.trouble || ""
        // Before it opens: the box of an earlier question still has the focus in here, and would bring the keyboard up.
        if (!q.input) words.focus = true
        open()
        if (q.input) {
            box.focusBox()
            Qt.inputMethod.show()
        } else {
            Qt.inputMethod.hide()
        }
    }
    function give(button) {
        if (answered_) return
        if (button === 0 && question.checked && check) {
            box.wrong = check(box.text)
            if (box.wrong) return box.focusBox()
        }
        answered_ = true
        const typed = box.text
        box.text = ""
        close()
        answered(button, typed)
    }
    function dismiss() {
        answered_ = true
        close()
    }
    onClosed: give(-1)

    background: Rectangle { radius: 18; color: Theme.card; border.color: Theme.border }
    contentItem: Item {
        Flickable {
            id: scroll
            anchors { left: parent.left; right: parent.right; top: parent.top; bottom: buttonGrid.top; margins: 20; topMargin: dialog.tight ? 14 : 20; bottomMargin: dialog.tight ? 0 : 16 }
            contentHeight: words.implicitHeight
            contentWidth: width
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Column {
                id: words
                width: scroll.width
                spacing: 12
                Words {
                    width: parent.width
                    visible: !dialog.tight
                    text: dialog.question.title || ""
                    font.pixelSize: Theme.sp(18)
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
                Words {
                    width: parent.width
                    visible: text.length > 0 && !dialog.tight
                    text: dialog.question.text || ""
                    color: Theme.muted
                    wrapMode: Text.Wrap
                    lineHeight: 1.1
                }
                Field {
                    id: box
                    width: parent.width
                    visible: !!dialog.question.input
                    checked: !!dialog.question.checked && !dialog.tight
                    placeholder: dialog.tight ? dialog.question.title || "" : ""
                    echo: dialog.question.input === "password" ? TextInput.Password : TextInput.Normal
                    hints: dialog.question.input === "password" ? Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                                                               : Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    enterKey: Qt.EnterKeyDone
                    onAccepted: dialog.give(0)
                }
            }
        }
        GridLayout {
            id: buttonGrid
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 20; rightMargin: 20; bottomMargin: dialog.tight ? 14 : 18 }
            visible: !dialog.tight
            height: visible ? implicitHeight : 0
            columnSpacing: 10
            rowSpacing: 8
            readonly property var texts: dialog.question.buttons || []
            readonly property real widest: {
                let w = 0
                for (let i = 0; i < repeater.count; ++i) if (repeater.itemAt(i)) w = Math.max(w, repeater.itemAt(i).implicitWidth)
                return w
            }
            columns: texts.length <= 2 && widest * texts.length + columnSpacing * (texts.length - 1) <= width ? Math.max(1, texts.length) : 1
            Repeater {
                id: repeater
                model: buttonGrid.texts
                PillButton {
                    required property int index
                    required property string modelData
                    // Side by side the "yes" is on the right, where the thumb is; one above the other it's on top.
                    Layout.column: buttonGrid.columns === 1 ? 0 : buttonGrid.columns - 1 - index
                    Layout.row: buttonGrid.columns === 1 ? index : 0
                    Layout.fillWidth: true
                    Layout.preferredWidth: 10
                    text: modelData
                    primary: index === 0 && !dialog.question.danger
                    danger: index === 0 && !!dialog.question.danger
                    onClicked: dialog.give(index)
                }
            }
        }
    }
}
