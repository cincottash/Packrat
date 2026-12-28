// The end of a service's log, the newest line at the bottom.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneServices services: App.services
    readonly property var lines: services.log.length ? services.log.split("\n") : []
    title: services.logTitle || "Log"
    subtitle: services.logLoading ? "Loading..." : lines.length ? "The last " + lines.length + " lines" : ""

    actions: [
        IconButton { iconName: "copy"; text: "Copy the Log"; enabled: page.lines.length > 0; onClicked: page.services.copyLog() },
        IconButton { iconName: "refresh"; text: "Refresh"; enabled: !page.services.logLoading; onClicked: page.services.refreshLog() }
    ]

    ListView {
        id: list
        anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
        topMargin: 10
        bottomMargin: 10
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: page.lines
        ScrollBar.vertical: ScrollBar {}
        onCountChanged: Qt.callLater(positionViewAtEnd)
        delegate: Words {
            required property string modelData
            width: list.width
            text: modelData
            wrapMode: Text.WrapAnywhere
            font.family: "JetBrains Mono"
            font.pixelSize: Theme.sp(Math.max(10, App.textSize - 2))
        }
    }
    Words {
        anchors.centerIn: parent
        width: parent.width - 64
        horizontalAlignment: Text.AlignHCenter
        visible: !page.services.logLoading && page.lines.length === 0
        color: Theme.muted
        text: "The log is empty."
    }
    BusyIndicator { anchors.centerIn: parent; running: page.services.logLoading && page.lines.length === 0; visible: running; palette.dark: Theme.accent }
}
