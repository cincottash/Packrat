// A small label beside a name: "This Phone", "Sign-In Ends Apr 9".
import QtQuick

Rectangle {
    id: tag
    property alias text: words.text
    property string tone: "idle"              // info, ok, warn, err, idle
    readonly property color ink: ({ info: Theme.link, ok: Theme.ok, warn: Theme.warn, err: Theme.err })[tone] || Theme.muted
    implicitWidth: words.implicitWidth + 18
    implicitHeight: words.implicitHeight + 6
    width: parent ? Math.min(implicitWidth, parent.width) : implicitWidth
    radius: height / 2
    color: ({ info: Qt.alpha(Theme.accent, 0.2), ok: Theme.okBg, warn: Theme.warnBg, err: Theme.errBg })[tone] || Theme.track
    Words {
        id: words
        anchors.centerIn: parent
        width: Math.min(implicitWidth, tag.width - 18)
        color: tag.ink
        font.pixelSize: Theme.small
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
}
