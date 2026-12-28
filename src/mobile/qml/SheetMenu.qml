// What can be done, as a sheet from the bottom edge: easier to reach with a thumb than a menu.
import QtQuick
import QtQuick.Controls.Basic

Popup {
    id: sheet
    property string heading
    property string info
    property var actions: []                  // [{text, icon, info, danger, checked, off, run}]
    property var after: null                  // run when it closed, whatever was chosen
    readonly property int safeBottom: App.safeBottom
    parent: Overlay.overlay
    modal: true
    dim: true
    padding: 0
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? parent.height - height : 0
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
    onClosed: {
        const f = after
        after = null
        if (f) f()
    }

    enter: Transition { NumberAnimation { property: "y"; from: sheet.parent.height; duration: 160; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "y"; to: sheet.parent.height; duration: 120; easing.type: Easing.InCubic } }

    background: Item {
        Rectangle { anchors.fill: parent; radius: 18; color: Theme.card; border.color: Theme.border }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 1; rightMargin: 1 } height: 18; color: Theme.card }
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
                elide: Text.ElideMiddle
            }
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
                enabled: !modelData.off
                opacity: enabled ? 1 : 0.4
                text: modelData.text
                readonly property color ink: modelData.danger ? Theme.err : Theme.text
                background: Rectangle { color: item.pressed ? Qt.alpha(Theme.text, 0.08) : "transparent" }
                contentItem: Item {
                    Icon {
                        id: mark
                        x: 20
                        anchors.verticalCenter: parent.verticalCenter
                        name: item.modelData.icon || ""
                        color: item.modelData.danger ? Theme.err : Theme.link
                    }
                    Column {
                        id: words
                        anchors { left: mark.right; leftMargin: 18; right: tick.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        Words { width: parent.width; text: item.text; color: item.ink; wrapMode: Text.Wrap }
                        Muted { width: parent.width; text: item.modelData.info || ""; visible: text.length > 0; elide: Text.ElideMiddle }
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
                    const run = item.modelData.run
                    if (run) run()
                    sheet.close()
                }
            }
        }
    }
}
