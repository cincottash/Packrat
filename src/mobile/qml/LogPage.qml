// The end of a log, the newest line at the bottom: a service's (App.services) or a container's (App.docker).
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    property var source: App.services
    readonly property var lines: source.log.length ? source.log.split("\n") : []
    title: source.logTitle || "Log"
    subtitle: source.logLoading ? "Loading…" : lines.length > 1 ? "The last " + lines.length + " lines" : lines.length ? "One line" : ""

    actions: [
        IconButton { iconName: "copy"; text: "Copy the Log"; enabled: page.lines.length > 0; onClicked: page.source.copyLog() },
        IconButton { iconName: "refresh"; text: "Refresh"; enabled: !page.source.logLoading; onClicked: page.source.refreshLog() }
    ]

    ListView {
        id: list
        anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
        property Item beside: parent                 // in a scrolling screenshot: the edges too
        topMargin: 10
        bottomMargin: 10
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: page.lines
        ScrollBar.vertical: ScrollBar {}
        // At its end until somebody scrolls: lines that wrap are higher than thought at first, and push the last one out.
        property bool atEnd: true
        function toEnd() { if (atEnd && !moving && !App.scrollShot.running) positionViewAtEnd() }
        onMovementStarted: atEnd = false
        onMovementEnded: atEnd = atYEnd
        onCountChanged: { atEnd = true; Qt.callLater(toEnd) }
        onContentHeightChanged: Qt.callLater(toEnd)
        onHeightChanged: Qt.callLater(toEnd)
        delegate: Words {
            required property string modelData
            width: list.width
            text: modelData
            wrapMode: Text.Wrap
            font.family: "JetBrains Mono"
            font.pixelSize: Theme.sp(Math.max(10, App.textSize - 2))
        }
    }
    Words {
        anchors.centerIn: parent
        width: parent.width - 64
        horizontalAlignment: Text.AlignHCenter
        visible: !page.source.logLoading && page.lines.length === 0
        color: Theme.muted
        text: "The log is empty."
    }
    BusyIndicator { anchors.centerIn: parent; running: page.source.logLoading && page.lines.length === 0; visible: running; palette.dark: Theme.accent }
}
