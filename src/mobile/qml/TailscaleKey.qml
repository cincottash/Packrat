// Connecting to Tailscale, once: which kind of key, how it's made on the website, and the box it's pasted into.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneTailscale ts: App.tailscale
    property int kind: 0
    readonly property var chosen: ts.keyKinds[kind]
    title: "Connect to Tailscale"
    subtitle: "Once, with a key from the website"
    function preview(what) { if (what === "look") kind = 1; else if (what === "end") scroller.contentY = scroller.contentHeight - scroller.height }
    Connections {
        target: page.ts
        function onKeyTaken() { page.win.goBack() }
    }
    // The website shows a key only once: a pasted one isn't lost by a wrong tap.
    function handleBack() {
        if (!keyBox.text.trim().length || ts.keyBusy) return false
        leaving.ask({ title: "Leave Without Connecting?", text: "The key isn't kept, and the website shows it only once.", buttons: ["Stay", "Leave Without Connecting"] })
        return true
    }
    function backClicked() { if (!handleBack()) win.goBack() }
    dialogs: [leaving]
    QuestionDialog {
        id: leaving
        onAnswered: (button) => { if (button === 1) page.win.goBack() }
    }
    function connect() {
        Qt.inputMethod.commit()
        Qt.inputMethod.hide()
        ts.useKey(keyBox.text)
    }

    Scroller {
        id: scroller
        Words {
            width: parent.width
            wrapMode: Text.Wrap
            color: Theme.muted
            lineHeight: 1.1
            text: "Without a key you see your machines, their addresses and who is connected. With one, this app shows and does what Tailscale's website can."
        }
        Card {
            width: parent.width
            heading: "What the Key May Do"
            padding: 0
            Repeater {
                id: kinds
                model: page.ts.keyKinds
                Choice {
                    required property var modelData
                    required property int index
                    text: modelData.title
                    info: modelData.about
                    on: page.kind === index
                    last: index === kinds.count - 1
                    onClicked: page.kind = index
                }
            }
        }
        Card {
            width: parent.width
            heading: "How It's Made"
            gap: 12
            Repeater {
                model: page.chosen.steps
                Item {
                    id: step
                    required property string modelData
                    required property int index
                    width: parent ? parent.width : 0
                    height: Math.max(ball.height, stepText.implicitHeight)
                    Rectangle {
                        id: ball
                        width: number.implicitHeight + 8
                        height: width
                        radius: width / 2
                        color: Qt.alpha(Theme.accent, 0.2)
                        Words { id: number; anchors.centerIn: parent; text: step.index + 1; color: Theme.link; font.weight: Font.DemiBold; font.pixelSize: Theme.small }
                    }
                    Words {
                        id: stepText
                        anchors { left: ball.right; leftMargin: 12; right: parent.right; verticalCenter: lines > 1 ? undefined : ball.verticalCenter }
                        readonly property int lines: lineCount
                        y: 3
                        text: step.modelData
                        wrapMode: Text.Wrap
                    }
                }
            }
            PillButton {
                iconName: "open"
                text: page.chosen.button
                onClicked: page.ts.openSite(page.chosen.page)
            }
        }
        Card {
            width: parent.width
            heading: "The Key"
            Field {
                id: keyBox
                width: parent.width
                echo: TextInput.Password
                hints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                placeholder: "tskey-…"
                info: "Android locks it away on this phone, and it's sent only to api.tailscale.com. You can take it back on the same page of the website at any time."
                enterKey: Qt.EnterKeyDone
                onAccepted: if (connectButton.enabled) page.connect()
            }
            Words {
                width: parent.width
                visible: text.length > 0
                wrapMode: Text.Wrap
                text: page.ts.keyBusy ? "Asking Tailscale…" : page.ts.keyError
                color: page.ts.keyBusy ? Theme.muted : Theme.err
            }
            Flow {
                width: parent.width
                spacing: 10
                PillButton {
                    id: connectButton
                    primary: true
                    text: "Connect"
                    enabled: !page.ts.keyBusy && keyBox.text.trim().length > 0
                    onClicked: page.connect()
                }
                PillButton { text: "Paste"; iconName: "paste"; onClicked: keyBox.pasteInto() }
            }
        }
    }
}
