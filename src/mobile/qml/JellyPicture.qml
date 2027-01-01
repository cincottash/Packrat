// A picture of Jellyfin's in its place: a poster, an album's cover, an episode's still. Until it is here, or when there is
// none, the place is a plain card with an icon.
import QtQuick

Item {
    id: place
    property string picture                   // as PhoneJellyfin gives it; empty: there is none
    property string iconName: "video"
    property int corner: 8
    Rectangle {
        anchors { fill: parent; margins: 0.5 }      // (its edge doesn't show around the picture)
        radius: place.corner
        color: Theme.card
        border.color: Theme.border
        Icon {
            anchors.centerIn: parent
            width: Math.min(44, Math.round(Math.min(place.width, place.height) * 0.42))
            height: width
            name: place.iconName
            color: Theme.muted
        }
    }
    Image {
        anchors.fill: parent
        cache: false                          // the client keeps them, up to its limit
        sourceSize: Qt.size(width, height)    // (Qt asks for the screen's own pixels of it)
        source: place.picture && width > 0 && height > 0 ? "image://jellyfin/" + Math.round(place.corner * Screen.devicePixelRatio) + "/" + App.jellyfin.pictures + "/" + place.picture : ""
    }
}
