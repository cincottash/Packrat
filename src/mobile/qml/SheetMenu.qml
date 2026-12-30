// What can be done, as a sheet from the bottom edge: easier to reach with a thumb than a menu.
import QtQuick
import QtQuick.Controls.Basic

Popup {
    id: sheet
    property string heading
    property string info
    property var actions: []                  // [{text, icon, info, wraps, danger, checked, off, locked, run}]; locked: it changes something, and Read Only is on
    readonly property bool anyLocked: actions.some(a => a.locked)
    property var after: null                  // run when it closed, whatever was chosen
    readonly property int safeBottom: App.safeBottom
    parent: Overlay.overlay
    modal: true
    // On release, not on press: a Back swipe starts with a press at the edge, and would close this and then go a step
    // back as well. Back itself: Main.qml closes it.
    closePolicy: Popup.CloseOnReleaseOutside
    dim: true
    padding: 0
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? parent.height - height + away : 0
    // How far below its place it is while it slides. Not y itself: an animation leaves its last value there, and the
    // same menu opened a second time would stay below the edge.
    property real away: 0
    width: parent ? Math.min(parent.width - App.safeLeft - App.safeRight, 560) : 400
    height: Math.min(implicitHeight, parent ? parent.height - App.safeTop - 24 : 600)
    implicitHeight: head.height + list.contentHeight + safeBottom + 12
    Overlay.modal: Rectangle { color: "#99000000" }

    function show(title, text, list, done) {
        heading = title
        info = text
        actions = list.filter(a => a)
        after = done || null
        open()
    }
    // What was tapped is done once this is gone: closing gives the focus back to the page, which would take it from a box
    // that opened in the meantime, and its keyboard with it.
    property var chosen: null
    onClosed: {
        const run = chosen
        const f = after
        chosen = null
        after = null
        if (run) run()
        if (f) f()
    }

    enter: Transition { NumberAnimation { property: "away"; from: sheet.height; to: 0; duration: 160; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "away"; from: 0; to: sheet.height; duration: 120; easing.type: Easing.InCubic } }

    background: Item {      // its lower corners are below the screen's edge
        Rectangle { width: parent.width; height: parent.height + 20; radius: 18; color: Theme.card; border.color: Theme.border }
    }
    contentItem: Item {
        Column {
            id: head
            width: parent.width
            topPadding: 16
            bottomPadding: 8
            spacing: 2
            Words {
                x: 20
                width: parent.width - 40
                text: sheet.heading
                font.pixelSize: Theme.medium
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            Muted {
                x: 20
                width: parent.width - 40
                visible: text.length > 0
                text: sheet.info
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }
            Item { width: 1; height: 8; visible: sheet.anyLocked }
            LockLine { x: 16; width: parent.width - 32; radius: 10; visible: sheet.anyLocked; text: App.server.readOnly }
        }
        ListView {
            id: list
            anchors { left: parent.left; right: parent.right; top: head.bottom; bottom: parent.bottom; bottomMargin: sheet.safeBottom + 8 }
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: sheet.actions
            ScrollBar.vertical: ScrollBar {}
            delegate: AbstractButton {
                id: item
                required property var modelData
                width: list.width
                implicitHeight: Math.max(52, words.implicitHeight + 16)
                enabled: !modelData.off && !modelData.locked
                opacity: enabled ? 1 : 0.4
                text: modelData.text
                readonly property bool wraps: !!modelData.off || !!modelData.wraps      // words, not a path or a command
                readonly property color ink: modelData.danger ? Theme.err : Theme.text
                background: Rectangle { color: item.pressed ? Qt.alpha(Theme.text, 0.08) : "transparent" }
                contentItem: Item {
                    Icon {
                        id: mark
                        x: 20
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !!item.modelData.icon
                        width: visible ? 24 : 0
                        name: item.modelData.icon || "check"
                        color: item.modelData.danger ? Theme.err : Theme.link
                    }
                    Column {
                        id: words
                        anchors { left: mark.right; leftMargin: 18; right: tick.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        Words { width: parent.width; text: item.text; color: item.ink; wrapMode: Text.Wrap }
                        Muted { width: parent.width; text: item.modelData.info || ""; visible: text.length > 0; elide: item.wraps ? Text.ElideRight : Text.ElideMiddle; wrapMode: item.wraps ? Text.Wrap : Text.NoWrap }
                    }
                    Icon {
                        id: tick
                        anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
                        width: item.modelData.checked ? 22 : 0
                        visible: width > 0
                        name: "check"
                        color: Theme.link
                    }
                }
                onClicked: {
                    sheet.chosen = item.modelData.run || null
                    sheet.close()
                }
            }
        }
    }
}
