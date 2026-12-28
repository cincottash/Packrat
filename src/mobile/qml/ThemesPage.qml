// The same themes as in the PC app. A tap changes the look at once.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    title: "Theme"
    subtitle: App.themeName

    ListView {
        id: list
        anchors.fill: parent
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: App.themes
        ScrollBar.vertical: ScrollBar {}
        readonly property int shownIndex: {
            for (let i = 0; i < App.themes.length; ++i) if (App.themes[i].key === App.theme) return i
            return 0
        }
        Component.onCompleted: Qt.callLater(() => { if (shownIndex > 6) positionViewAtIndex(shownIndex, ListView.Center) })
        delegate: Column {
            id: entry
            required property var modelData
            required property int index
            width: list.width
            Words {
                readonly property bool first: entry.modelData.group && (entry.index === 0 || App.themes[entry.index - 1].group !== entry.modelData.group)
                visible: first
                height: first ? implicitHeight : 0
                leftPadding: Theme.margin + 4
                topPadding: 18
                bottomPadding: 8
                text: entry.modelData.group
                font.pixelSize: Theme.small
                font.weight: Font.DemiBold
                color: Theme.muted
            }
            AbstractButton {
                id: button
                readonly property bool on: App.theme === entry.modelData.key
                width: parent.width
                height: Math.max(56, name.implicitHeight + 24)
                text: entry.modelData.name
                Accessible.role: Accessible.RadioButton
                Accessible.checked: on
                onClicked: App.theme = entry.modelData.key
                background: Rectangle { color: button.pressed ? Qt.alpha(Theme.text, 0.07) : button.on ? Qt.alpha(Theme.accent, 0.14) : "transparent" }
                contentItem: Item {
                    Rectangle {
                        id: swatch
                        x: Theme.margin
                        anchors.verticalCenter: parent.verticalCenter
                        width: 52
                        height: 34
                        radius: 8
                        color: entry.modelData.bg || Theme.bg
                        border.color: entry.modelData.border || Theme.border
                        Rectangle { x: 7; y: 8; width: 24; height: 4; radius: 2; color: entry.modelData.text || Theme.text }
                        Rectangle { x: 7; y: 17; width: 16; height: 4; radius: 2; color: entry.modelData.text || Theme.text; opacity: 0.55 }
                        Rectangle { x: 34; y: 15; width: 11; height: 11; radius: 5.5; color: entry.modelData.accent || Theme.accent }
                    }
                    Words {
                        id: name
                        anchors { left: swatch.right; leftMargin: 14; right: tick.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        text: button.text
                        elide: Text.ElideRight
                    }
                    Icon { id: tick; anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter } visible: button.on; name: "check"; color: Theme.link }
                }
            }
        }
    }
}
