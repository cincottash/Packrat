// What stands for a file or a folder: its picture from the server (a film's poster), or an icon on a plain card.
import QtQuick

Item {
    id: thumb
    property string kind
    property string picture                   // the model's; empty: there is none
    property bool ready: false                // it's here, not still on its way
    property int corner: 8
    property int iconSize: 24
    Rectangle {
        anchors.fill: parent
        visible: !thumb.ready
        radius: thumb.corner
        color: Theme.card
        Icon {
            anchors.centerIn: parent
            width: thumb.iconSize
            height: thumb.iconSize
            name: thumb.kind
            color: Theme.kindColor(thumb.kind)
            filled: thumb.kind === "folder"
        }
    }
    Image {
        anchors.fill: parent
        cache: false                          // Thumbs keeps them, up to its limit
        sourceSize: Qt.size(width, height)    // (Qt asks for the screen's own pixels of it)
        source: thumb.picture && width > 0 && height > 0 ? "image://thumbs/" + Math.round(thumb.corner * Screen.devicePixelRatio) + "/" + thumb.picture : ""
    }
}
