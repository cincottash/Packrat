// A button with words: the main one of a screen is filled (primary), a dangerous one is red.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: b
    property bool primary: false
    property bool danger: false
    property string iconName
    property string whyNot                    // it can't be done now (Read Only): it's grey, and a tap says why
    implicitHeight: Math.max(Theme.touch, label.implicitHeight + 18)
    implicitWidth: Math.max(72, row.implicitWidth + 36)
    focusPolicy: Qt.NoFocus
    opacity: enabled && !whyNot ? 1 : 0.45
    Accessible.description: whyNot
    MouseArea { anchors.fill: parent; z: 1; visible: b.whyNot.length > 0; onClicked: b.ApplicationWindow.window.say(b.whyNot) }

    readonly property color fill: danger ? Theme.err : primary ? Theme.accent : Theme.card
    readonly property color ink: danger ? Theme.errText : primary ? Theme.accentText : Theme.text

    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 8
            Icon {
                visible: b.iconName.length > 0
                width: visible ? 20 : 0
                height: 20
                anchors.verticalCenter: parent.verticalCenter
                name: b.iconName
                color: b.ink
            }
            Words {
                id: label
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, b.width - 24 - (b.iconName.length ? 28 : 0))
                text: b.text
                color: b.ink
                font.pixelSize: Theme.body
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap             // two lines before anything is cut
                maximumLineCount: 2
                elide: Text.ElideRight
            }
        }
    }
    property int slim: 0                      // how much lower than its touch it looks, for one in a bar
    topInset: slim / 2
    bottomInset: slim / 2
    background: Rectangle {
        radius: Math.min(height / 2, 26)
        color: b.pressed ? Qt.tint(b.fill, Qt.alpha(b.ink, 0.18)) : b.fill
        border.width: b.primary || b.danger ? 0 : 1
        border.color: Theme.border
    }
}
