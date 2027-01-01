// Titles of Jellyfin's as posters: a library's, what is new, or those with a name that is searched for.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneJellyfin jelly: App.jellyfin
    property bool searching: false
    title: jelly.listTitle
    subtitle: jelly.listInfo
    needsServer: !jelly.sample
    Component.onCompleted: if (jelly.listSearches && jelly.listNote.length > 0 && !jelly.listLoading) searching = true     // (nothing without a name)
    onShown: if (searching && !box.text.length) { box.focusBox(); Qt.inputMethod.show() }

    function handleBack() {
        if (!searching || box.text.length === 0) return false
        closeSearch()
        return true
    }
    function backClicked() { win.goBack() }
    function closeSearch() { box.text = ""; searching = false }
    function preview(what, more) { if (more) { searching = true; box.text = more } }

    actions: IconButton {
        iconName: "search"
        text: "Search"
        visible: page.jelly.listSearches
        onClicked: { if (page.searching && box.text.length) page.closeSearch(); else { page.searching = true; box.focusBox(); Qt.inputMethod.show() } }
    }

    Item {
        id: searchRow
        width: parent.width
        height: page.searching ? box.implicitHeight + 16 : 0
        visible: page.searching
        Field {
            id: box
            x: Theme.margin
            y: 8
            width: parent.width - 2 * Theme.margin
            placeholder: "Name"
            hints: Qt.ImhNoPredictiveText
            enterKey: Qt.EnterKeySearch
            onTextChanged: page.jelly.setSearch(text)
            onAccepted: Qt.inputMethod.hide()
        }
    }
    AskingBar { anchors { left: parent.left; right: parent.right; top: searchRow.bottom } z: 1; on: page.jelly.listLoading }
    Words {
        anchors { left: parent.left; right: parent.right; top: searchRow.bottom; margins: Theme.margin }
        visible: grid.count === 0 && text.length > 0
        text: page.jelly.listNote || (page.jelly.listLoading ? "Asking Jellyfin…" : "")
        color: Theme.muted
        wrapMode: Text.Wrap
    }
    GridView {
        id: grid
        anchors { left: parent.left; right: parent.right; top: searchRow.bottom; bottom: parent.bottom }
        readonly property int gap: 14
        readonly property int across: Math.max(App.fontScale > 1.25 ? 2 : 3, Math.floor((width - 2 * Theme.margin + gap) / (Theme.sp(130) + gap)))
        clip: true
        model: page.jelly.titles
        boundsBehavior: Flickable.StopAtBounds
        leftMargin: Theme.margin
        topMargin: page.searching ? 4 : Theme.margin
        bottomMargin: Theme.margin
        cellWidth: Math.floor((width - 2 * Theme.margin + gap) / across)
        cellHeight: Math.round((cellWidth - gap) * (page.jelly.listSquare ? 1 : 1.42)) + 8 + lines.height + 16
        cacheBuffer: 600
        ScrollBar.vertical: ScrollBar {}
        onMovementStarted: Qt.inputMethod.hide()
        delegate: Item {
            id: cell
            required property string itemId
            required property string name
            required property string info
            required property string picture
            required property string iconName
            required property bool square
            width: grid.cellWidth
            height: grid.cellHeight
            JellyPoster {
                width: grid.cellWidth - grid.gap
                text: cell.name
                info: cell.info
                picture: cell.picture
                iconName: cell.iconName
                square: cell.square
                low: page.jelly.listSquare
                onClicked: page.win.go("JellyfinTitle", { titleId: cell.itemId })
            }
        }
    }
    Column {      // as high as the two lines under a poster
        id: lines
        visible: false
        spacing: 2
        Words { text: "A"; font.pixelSize: Theme.sp(14) }
        Muted { text: "A" }
    }
}
