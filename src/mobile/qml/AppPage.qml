// What every screen has: the bar at the top (back, title, buttons) and room for its content. A screen that needs the
// server says so itself when the server isn't connected.
import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: screen
    color: Theme.bg
    property string title
    property string subtitle
    property bool elidePath: false            // the subtitle is a path: its end matters most
    property bool titleIsFile: false          // its ending stays in view
    property string titleDoes                 // what a tap on the title does, for a screen reader; empty: nothing
    signal titleClicked()
    property bool barLine: true               // a line under the bar
    property string backIcon: "back"
    property string backText: "Back"
    property bool showBack: true
    property bool needsServer: false
    property bool showsLock: needsServer      // Read Only is on for the server: it's always in view, and a tap goes to its switch
    default property alias content: body.data
    property alias actions: actionRow.data
    property real covered: 0                  // the height of the buttons over the page's bottom: messages stay above them
    property int edgeGap: 4                   // beside the last button: more when it's a filled one, not an icon
    readonly property var win: ApplicationWindow.window
    // Held sideways the keyboard leaves room for a few lines only: the bar makes way for them.
    readonly property bool tight: height < 240 && !!win && win.keyboardUp
    signal shown()

    // The phone's Back: true when the screen used it itself (closed a search, went a folder back).
    function handleBack() { return false }
    // The page's own dialogs: Back closes an open one first. They leave the Back key itself alone, or a phone that has
    // both the key and the system's Back (three buttons at the bottom) would take two steps at once.
    property var dialogs: []
    function closePopup() {
        for (const d of dialogs) {
            if (!d.visible) continue
            d.stepBack()
            return true
        }
        return false
    }
    // The button at the top left.
    function backClicked() { win.goBack() }

    StackView.onActivated: shown()

    Item {
        id: bar
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: screen.tight ? 0 : Math.max(56, words.implicitHeight + 12)
        visible: !screen.tight
        IconButton {
            id: backButton
            anchors { left: parent.left; leftMargin: 4; verticalCenter: parent.verticalCenter }
            visible: screen.showBack
            width: visible ? implicitWidth : 0
            iconName: screen.backIcon
            text: screen.backText
            onClicked: screen.backClicked()
        }
        Column {
            id: words
            anchors { left: backButton.right; leftMargin: screen.showBack ? 4 : Theme.margin; right: lock.left; rightMargin: 4; verticalCenter: parent.verticalCenter }
            Words {
                width: parent.width
                text: screen.title
                font.pixelSize: Theme.title
                font.weight: Font.DemiBold
                fontSizeMode: Text.HorizontalFit      // "docker-compose.yml" whole, beside the editor's three buttons
                minimumPixelSize: Math.round(Theme.title * 0.72)
                verticalAlignment: Text.AlignVCenter
                elide: screen.titleIsFile ? Text.ElideMiddle : Text.ElideRight
                Accessible.role: Accessible.Heading
            }
            Muted {
                width: parent.width
                text: screen.subtitle
                visible: text.length > 0
                elide: screen.elidePath ? Text.ElideLeft : Text.ElideRight
            }
        }
        AbstractButton {
            anchors { left: words.left; right: words.right; leftMargin: -4; verticalCenter: parent.verticalCenter }
            height: parent.height
            enabled: screen.titleDoes.length > 0
            visible: enabled
            text: screen.titleDoes
            onClicked: screen.titleClicked()
            background: Rectangle { radius: 14; color: parent.pressed ? Qt.alpha(Theme.text, 0.08) : "transparent" }
        }
        AbstractButton {
            id: lock
            anchors { right: actionRow.left; verticalCenter: parent.verticalCenter }
            visible: screen.showsLock && App.server.readOnly.length > 0
            width: visible ? Math.max(pill.implicitWidth + 8, 40) : 0
            height: Math.max(Theme.touch, pill.implicitHeight)
            focusPolicy: Qt.NoFocus
            text: "Read Only"
            Accessible.description: App.server.readOnly
            onClicked: screen.win.go("ServerForm", { old: App.server.name })
            background: Item {}
            contentItem: Item {
                LockPill {
                    id: pill
                    anchors.centerIn: parent
                    // The title comes first, and what stands under it.
                    words: bar.width - backButton.width - actionRow.width - screen.edgeGap - whole - 20 >= Theme.sp(screen.subtitle.length > 0 ? 150 : 120)
                    opacity: lock.pressed ? 0.6 : 1
                }
            }
        }
        Row {
            id: actionRow
            anchors { right: parent.right; rightMargin: screen.edgeGap; verticalCenter: parent.verticalCenter }
        }
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            visible: screen.barLine
            height: 1
            color: Theme.border
        }
    }

    Item {
        id: body
        anchors { left: parent.left; right: parent.right; top: bar.bottom; bottom: parent.bottom }
        visible: !away.visible
    }

    Column {
        id: away
        visible: screen.needsServer && !App.server.on
        anchors.centerIn: body
        width: Math.min(body.width - 48, 420)
        spacing: 14
        BusyIndicator {
            anchors.horizontalCenter: parent.horizontalCenter
            running: App.server.state === "connecting"
            visible: running
            palette.dark: Theme.accent
        }
        Words {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: App.server.state === "connecting" ? "Connecting to " + App.server.name + "…"
                : App.server.state === "none" ? "There is no server yet." : App.server.error || "Not connected to " + App.server.name + "."
        }
        PillButton {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: !!App.server.newKey.now
            primary: true
            text: "Compare the Keys"
            onClicked: screen.win.go("NewKeyPage")
        }
        PillButton {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: App.server.state !== "connecting"
            primary: !App.server.newKey.now
            text: App.server.state === "none" ? "Add a Server" : App.server.state === "failed" ? "Try Again" : "Connect"
            onClicked: App.server.state === "none" ? screen.win.go("ServerForm") : App.server.connectNow()
        }
    }
}
