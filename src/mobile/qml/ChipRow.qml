// Chips side by side that scroll sideways: at an edge where more of them follow they fade out, under a small arrow.
import QtQuick

ListView {
    id: row
    orientation: ListView.Horizontal
    boundsBehavior: Flickable.StopAtBounds
    leftMargin: Theme.margin
    rightMargin: Theme.margin
    spacing: 8
    // This one is wholly in view, and a part of the one after it (or before it) too.
    function reveal(index) {
        if (index < 0 || index >= count || width <= 0) return
        forceLayout()
        positionViewAtIndex(index, ListView.Contain)
        const chip = itemAtIndex(index)
        if (!chip) return
        const peek = 52, first = originX - leftMargin, last = Math.max(first, originX + contentWidth + rightMargin - width)
        let x = contentX
        if (chip.x + chip.width + peek > x + width) x = chip.x + chip.width + peek - width
        if (chip.x - peek < x) x = chip.x - peek
        contentX = Math.max(first, Math.min(x, last))
    }
    component Edge: Item {
        id: edge
        property bool last: false
        parent: row
        anchors { top: parent ? parent.top : undefined; bottom: parent ? parent.bottom : undefined }
        x: last && parent ? parent.width - width : 0
        width: 44
        z: 5
        opacity: last ? (row.contentX < row.originX + row.contentWidth + row.rightMargin - row.width - 6 ? 1 : 0) : (row.contentX > row.originX - row.leftMargin + 6 ? 1 : 0)
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 120 } }
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: edge.last ? 0 : 1; color: Qt.alpha(Theme.bg, 0) }
                GradientStop { position: edge.last ? 0.7 : 0.3; color: Theme.bg }
            }
        }
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            x: edge.last ? parent.width - width - 2 : 2
            width: 16
            height: 16
            name: edge.last ? "next" : "back"
            color: Theme.muted
        }
    }
    Edge {}
    Edge { last: true }
}
