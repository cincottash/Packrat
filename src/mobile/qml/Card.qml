// A framed box with an optional heading above it; what's in it is stacked.
import QtQuick

Column {
    id: card
    property string heading
    property int padding: Theme.margin        // 0 for rows that go to the edges
    property int gap: 10
    default property alias content: inner.data
    spacing: 8

    Words {
        width: parent.width
        leftPadding: 4
        visible: text.length > 0
        text: card.heading
        color: Theme.muted
        font.pixelSize: Theme.small
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
        Accessible.role: Accessible.Heading
    }
    Rectangle {
        width: parent.width
        height: inner.implicitHeight + card.padding * 2
        radius: Theme.radius
        color: Theme.card
        border.color: Theme.border
        clip: card.padding === 0
        Column {
            id: inner
            x: card.padding === 0 ? 1 : card.padding
            y: card.padding === 0 ? 0 : card.padding
            width: parent.width - 2 * x
            spacing: card.padding === 0 ? 0 : card.gap
        }
    }
}
