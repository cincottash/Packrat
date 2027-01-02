// One picture of the server on the whole screen: two fingers or a double tap go closer, a swipe goes to the next one of the
// folder.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property var picture: App.picture
    property var more: null                   // the Files screen's sheet for a file, by its path
    title: picture.name
    titleIsFile: true
    subtitle: picture.info
    barLine: false

    actions: [
        IconButton { iconName: "more"; text: "More"; visible: !!page.more; onClicked: page.more(page.picture.path) }
    ]
    Component.onDestruction: App.picture.close()
    Connections {
        target: page.picture
        function onGone() { if (page.StackView.status === StackView.Active) page.win.goBack() }
    }

    Item {
        anchors.fill: parent
        clip: true
        Image {
            x: hands.shown.x
            y: hands.shown.y
            width: hands.shown.width
            height: hands.shown.height
            source: page.picture.source
            cache: false
            smooth: true
            mipmap: true
            Accessible.role: Accessible.Graphic
            Accessible.name: page.picture.name
        }
        PictureHands {
            id: hands
            anchors.fill: parent
            picture: page.picture.size
            hasNext: page.picture.hasNext
            hasPrevious: page.picture.hasPrevious
            onStep: by => page.picture.step(by)
        }
    }
    BusyIndicator { anchors.centerIn: parent; running: page.picture.loading; visible: running; palette.dark: Theme.accent }
    Words {
        anchors.centerIn: parent
        width: parent.width - 64
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        visible: page.picture.error.length > 0
        color: Theme.muted
        text: page.picture.error
    }
}
