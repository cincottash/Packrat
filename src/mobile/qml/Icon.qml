// A line icon in any color and size: a picture painted by IconImages at the screen's own pixels.
import QtQuick

Item {
    id: icon
    property string name
    property color color: Theme.text
    property bool filled: false
    implicitWidth: 24
    implicitHeight: 24

    Image {
        readonly property int pixels: Math.ceil(width * Screen.devicePixelRatio)
        anchors.centerIn: parent
        width: Math.min(icon.width, icon.height)
        height: width
        sourceSize: Qt.size(pixels, pixels)
        source: icon.name && pixels > 0 ? "image://icons/" + icon.name + "/" + String(icon.color).substring(1) + (icon.filled ? "/filled" : "") : ""
    }
}
