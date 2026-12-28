// A screen's content as one column that scrolls when it's longer than the screen.
import QtQuick
import QtQuick.Controls.Basic

Flickable {
    id: scroller
    default property alias content: column.data
    property int gap: 16
    anchors.fill: parent
    contentWidth: width
    contentHeight: column.implicitHeight + 2 * Theme.margin
    // It stops at its ends, but still takes the drag there: otherwise a swipe at the end that starts on a box counts
    // as a tap on it, and the keyboard comes up.
    boundsBehavior: Flickable.DragOverBounds
    boundsMovement: Flickable.StopAtBounds
    clip: true
    ScrollBar.vertical: ScrollBar { policy: scroller.contentHeight > scroller.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

    // The box that's typed in stays above the keyboard.
    readonly property Item typing: Window.activeFocusItem
    function showTyping() {
        if (!typing || !(typing instanceof TextInput)) return
        const y = typing.mapToItem(column, 0, 0).y + Theme.margin
        if (y < 0 || y > contentHeight) return
        if (y - 40 < contentY) contentY = Math.max(0, y - 40)
        else if (y + typing.height + 24 > contentY + height) contentY = Math.min(contentHeight - height, y + typing.height + 24 - height)
    }
    onTypingChanged: showTyping()
    onHeightChanged: showTyping()

    Column {
        id: column
        x: Math.max(Theme.margin, (scroller.width - Theme.widest) / 2)
        y: Theme.margin
        width: Math.min(scroller.width - 2 * Theme.margin, Theme.widest)
        spacing: scroller.gap
    }
}
