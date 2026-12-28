// Over everything until the phone's fingerprint, face or PIN was given.
import QtQuick

Rectangle {
    color: Theme.bg
    // Nothing under it can be touched.
    MouseArea { anchors.fill: parent }
    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 380)
        spacing: 18
        Icon {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 56
            height: 56
            name: "lock"
            color: Theme.link
        }
        Words {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: Qt.application.name + " Is Locked"
            font.pixelSize: Theme.title
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
        }
        Muted {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: "It can sign in to your server, so it asks for this phone's fingerprint or PIN."
        }
        PillButton {
            anchors.horizontalCenter: parent.horizontalCenter
            primary: true
            text: "Unlock"
            onClicked: App.unlock()
        }
    }
}
