// The server shows another key than the known one: what that means, both fingerprints, and the way back first.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    objectName: "newkey"
    property var key: App.server.newKey       // as it was when the page opened: it slides out with it
    readonly property bool there: !!App.server.newKey.now
    title: "Another Key"
    subtitle: App.server.name
    // Trusted, tried again, or another server is in use meanwhile.
    onThereChanged: {
        if (there) key = App.server.newKey
        else if (StackView.status === StackView.Active) win.goBack()
    }
    Component.onCompleted: key = App.server.newKey

    component Print: Column {
        property string name
        property string value
        property color ink: Theme.text
        width: parent ? parent.width : 0
        spacing: 4
        Muted { width: parent.width; text: name; wrapMode: Text.Wrap }
        Words {
            width: parent.width
            text: value
            color: ink
            font.family: "JetBrains Mono"
            font.pixelSize: Theme.sp(14)
            wrapMode: Text.WrapAnywhere
        }
    }

    Scroller {
        Card {
            width: parent.width
            gap: 12
            Item {
                width: parent.width
                height: Math.max(sign.height, head.implicitHeight)
                Icon { id: sign; width: 24; height: 24; anchors.verticalCenter: parent.verticalCenter; name: "alert"; color: Theme.warn }
                Words {
                    id: head
                    anchors { left: sign.right; leftMargin: 12; right: parent.right; verticalCenter: parent.verticalCenter }
                    text: "This server shows another key than before."
                    font.pixelSize: Theme.medium
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
            }
            Words {
                width: parent.width
                wrapMode: Text.Wrap
                lineHeight: 1.1
                text: "That is normal after it was set up anew. If you didn't do that, somebody may be in between: don't go on."
            }
            Words {
                width: parent.width
                visible: !page.key.tailscale
                wrapMode: Text.Wrap
                lineHeight: 1.1
                color: Theme.muted
                text: "Away from home, another machine can have the address " + (page.key.address || "") + " too. Don't go on then either."
            }
        }
        Card {
            width: parent.width
            heading: "Fingerprints at " + (page.key.address || "")
            gap: 14
            Print { name: "Before"; value: page.key.before || "" }
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            Print { name: "Now"; value: page.key.now || ""; ink: Theme.warn }
        }
        Flow {
            width: parent.width
            spacing: 10
            PillButton { primary: true; text: "Go Back"; onClicked: page.win.goBack() }
            PillButton { text: "Trust the New Key…"; onClicked: App.server.trustNewKey() }
        }
    }
}
