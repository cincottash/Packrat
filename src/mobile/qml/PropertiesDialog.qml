// What the server knows about the selected files: size, how many are inside, owner, permissions.
import QtQuick
import QtQuick.Controls.Basic

Popup {
    id: dialog
    property var facts: ({})                  // name, rows: [{a, b}] (without rows: still being counted)
    function show(p) {
        facts = p
        if (!opened && !p.rows) open()        // the numbers of a dialog that was closed meanwhile don't bring it back
    }
    closePolicy: Popup.CloseOnReleaseOutside  // as SheetMenu.qml; Back: AppPage.qml calls stepBack()
    function stepBack() { close() }
    parent: Overlay.overlay
    modal: true
    padding: 20
    width: parent ? Math.min(parent.width - App.safeLeft - App.safeRight - 32, 460) : 360
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? App.safeTop + Math.max(12, (parent.height - App.safeTop - App.safeBottom - height) / 2) : 0
    height: Math.min(implicitHeight, parent ? parent.height - App.safeTop - App.safeBottom - 24 : 600)
    implicitHeight: column.implicitHeight + ok.height + 56
    Overlay.modal: Rectangle { color: "#99000000" }
    background: Rectangle { radius: 18; color: Theme.card; border.color: Theme.border }
    contentItem: Item {
        Flickable {
            anchors { left: parent.left; right: parent.right; top: parent.top; bottom: ok.top; bottomMargin: 14 }
            contentWidth: width
            contentHeight: column.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: column
                width: parent.width
                spacing: 10
                Words { width: parent.width; text: dialog.facts.name || ""; font.pixelSize: Theme.sp(18); font.weight: Font.DemiBold; wrapMode: Text.WrapAnywhere }
                Row {
                    spacing: 12
                    visible: !dialog.facts.rows
                    BusyIndicator { width: 28; height: 28; running: parent.visible; palette.dark: Theme.accent }
                    Muted { anchors.verticalCenter: parent.verticalCenter; text: "Counting..." }
                }
                Repeater {
                    model: dialog.facts.rows || []
                    Column {
                        required property var modelData
                        width: column.width
                        Muted { width: parent.width; text: modelData.a }
                        Words { width: parent.width; text: modelData.b; wrapMode: Text.WrapAnywhere }
                    }
                }
            }
        }
        PillButton {
            id: ok
            anchors { right: parent.right; bottom: parent.bottom }
            primary: true
            text: "Close"
            onClicked: dialog.close()
        }
    }
}
