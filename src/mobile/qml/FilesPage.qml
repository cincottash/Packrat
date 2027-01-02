// The server's folders, as a list or as pictures (two fingers go from one to the other, as does the button in the search
// box). Tapping opens; holding something chooses it, and then more can be tapped.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

AppPage {
    id: page
    readonly property PhoneFiles files: App.files
    readonly property bool choosing: files.selected > 0 && !oneOff
    readonly property bool showsEnded: true   // why a transfer broke off (elsewhere the window says it)
    property bool oneOff: false               // what the open menu is about is the "selection"
    readonly property bool finding: findBox.text.length > 0 || findBox.activeFocus
    readonly property string whyNot: App.server.readOnly      // nothing can be changed here, or empty
    readonly property bool locked: whyNot.length > 0
    needsServer: true
    title: choosing ? files.selected + " Chosen" : files.title
    subtitle: choosing ? files.selectedInfo : files.placeText
    titleDoes: !choosing && (files.above.length > 0 || !chips.visible) ? files.title + ", the folders above" : ""
    onTitleClicked: showAbove()
    barLine: false
    backIcon: choosing ? "close" : "back"
    backText: choosing ? "Choose Nothing" : "Back"
    covered: bottomBars.height + (newButton.visible ? newButton.height + Theme.margin : 0) + (bottomBars.height > 0 ? 12 : 0)

    // (A drive on Home is on its way already.)
    function startOnce() { if (App.server.on && !files.folder && !files.loading) files.start() }
    onShown: startOnce()
    Connections {
        target: App.server
        function onChanged() { page.startOnce() }
    }

    Component.onDestruction: {
        files.clearSelection()
        files.filter = ""
    }

    function backClicked() {
        if (!handleBack()) win.goHome()
    }
    function handleBack() {
        if (choosing) { files.clearSelection(); return true }
        if (files.searching) { files.endSearch(); findBox.focus = false; return true }
        if (finding) { closeFind(); return true }
        return App.server.on && files.back()
    }
    function closeFind() {
        const all = files.searching
        findBox.text = ""
        findBox.focus = false
        if (all) files.endSearch()
        else files.filter = ""
        Qt.inputMethod.hide()
    }
    // Larger pictures or smaller ones, and at the end the list; what's at the top stays there.
    function step(by) {
        const at = view.item.first()
        if (files.stepView(by)) Qt.callLater(() => { if (view.item) view.item.show(at) })
    }

    actions: [
        IconButton {
            visible: page.choosing
            iconName: "select"
            text: "Select All"
            onClicked: page.files.selectAll()
        },
        IconButton {
            iconName: "more"
            text: "More"
            onClicked: page.choosing ? page.showMany() : page.showFolder()
        }
    ]

    // ---- Menus ----
    function showAbove() {
        // Held sideways there's no room for the row of drives and pinned folders: they follow here.
        const more = chips.visible ? [] : files.places.filter(p => p.path !== files.folder && !files.above.some(a => a.path === p.path))
        win.openSheet(files.above.length ? "Folders Above" : "Drives and Folders", files.folder,
                      files.above.concat(more).map(a => ({ text: a.name, icon: a.kind, run: () => files.open(a.path) })))
    }
    function showFolder() {
        win.openSheet(files.title, files.folder, [
            { text: "Refresh", icon: "refresh", run: () => files.refresh() },
            { text: "Select All", icon: "select", off: files.count === 0, run: () => files.selectAll() },
            { text: files.pinned ? "Unpin This Folder" : "Pin This Folder", icon: files.pinned ? "close" : "bookmark", run: () => files.togglePin() },
            { text: "Console in This Folder", icon: "console", run: () => { App.console.startAt(files.folder); win.go("ConsolePage") } },
            { text: "Show Hidden Files", icon: "eye", checked: files.hiddenFiles, run: () => files.hiddenFiles = !files.hiddenFiles },
            { text: "Home Screen", icon: "home", run: () => win.goHome() }
        ])
    }
    function showSort() {
        const by = (key, text) => ({ text: text, icon: ({ name: "letters", date: "clock", size: "sizes" })[key], checked: files.sortBy === key, run: () => files.sortBy = key })
        win.openSheet("Sort By", "", [by("name", "Name"), by("date", "Newest First"), by("size", "Largest First")])
    }
    function remove() { return App.allowDelete ? { text: "Move to the Server's Trash…", icon: "trash", danger: true, locked: locked, run: () => files.trash() } : null }
    function showMany() {
        win.openSheet(files.selected + (files.selected === 1 ? " Item Chosen" : " Items Chosen"), files.selectedInfo, [
            { text: "Duplicate", icon: "plus", locked: locked, run: () => { files.duplicate(); files.clearSelection() } },
            { text: "Properties", icon: "info", run: () => files.properties() },
            { text: files.selected === 1 ? "Copy the Path" : "Copy the Paths", icon: "text", run: () => files.copyPath() },
            { text: "Choose Nothing", icon: "close", run: () => files.clearSelection() }
        ])
    }
    function showOne(row, name, info, path, isDir, editable) {
        oneOff = true
        files.selectOnly(row)
        win.openSheet(name, info, [
            isDir ? { text: "Open", icon: "folder", run: () => files.open(path) } : null,
            !isDir && files.isPicture(name) && !App.picture.path ? { text: "View", icon: "eye", run: () => page.look(path) } : null,
            App.picture.path && App.picture.hasNext ? { text: "Next Picture", icon: "next", run: () => App.picture.step(1) } : null,
            App.picture.path && App.picture.hasPrevious ? { text: "Previous Picture", icon: "back", run: () => App.picture.step(-1) } : null,
            editable ? { text: locked ? "View" : "Edit", icon: locked ? "eye" : "edit", run: () => page.edit(path) } : null,
            { text: "Download to This Phone", icon: "download", run: () => files.download() },
            isDir ? null : { text: "Save Somewhere Else…", icon: "phone", run: () => { saveDialog.selectedFile = "file:///" + encodeURIComponent(name); saveDialog.open() } },
            { text: "Copy", icon: "copy", locked: locked, run: () => files.copy(false) },
            { text: "Move", icon: "cut", locked: locked, run: () => files.copy(true) },
            { text: "Rename…", icon: "rename", locked: locked, run: () => files.rename() },
            { text: "Duplicate", icon: "plus", locked: locked, run: () => files.duplicate() },
            { text: "Copy the Path", icon: "text", run: () => files.copyPath() },
            { text: "Properties", icon: "info", run: () => files.properties() },
            remove()
        ], () => { if (page && saveDialog && !saveDialog.visible) page.letGo() })
    }
    function letGo() {
        files.clearSelection()
        oneOff = false
    }
    function edit(path) {
        App.configs.open(path)
        win.go("EditorPage")
    }
    function showNew() {
        win.openSheet("New or Upload", "In " + files.folder, [
            { text: "Upload Files From This Phone…", icon: "upload", locked: locked, run: () => uploadDialog.open() },
            { text: "New Folder…", icon: "folder", locked: locked, run: () => files.newFolder() },
            { text: "New File…", icon: "file", locked: locked, run: () => files.newFile() }
        ])
    }
    function tapped(row, name, info, path, isDir, editable) {
        if (choosing) files.toggleSelected(row)
        else if (isDir) files.open(path)
        else if (editable) edit(path)
        else if (files.isPicture(name)) look(path)
        else showOne(row, name, info, path, isDir, editable)
    }
    function look(path) {
        findBox.focus = false
        App.picture.open(path)
        win.go("PicturePage", { more: path => page.showOne(page.files.rowOf(path), path.substring(path.lastIndexOf("/") + 1), App.picture.info, path, false, false) })
    }
    function held(row) {
        oneOff = false
        findBox.focus = false
        files.toggleSelected(row)
    }
    function preview(what) {
        if (what === "sheet") showOne(0, "docker", "Today", files.folder + "/docker", true, false)
        else if (what === "above") showAbove()
        else if (what === "new") showNew()
        else if (what === "view") showFolder()
        else if (what === "sort") showSort()
        else if (what === "find") findBox.text = "a"
        else if (what === "list") files.grid = false
        else if (what === "grid") files.grid = true
        else if (what === "selected") { files.toggleSelected(1); files.toggleSelected(3) }
        else if (what === "clip") { files.selectOnly(0); files.copy(false); files.clearSelection() }
        else if (what === "properties") { files.selectOnly(0); files.properties() }
        else if (what === "picture") look(files.folder + "/Poster.jpg")
        else if (what.startsWith("/")) files.open(what)
    }

    FileDialog {
        id: uploadDialog
        fileMode: FileDialog.OpenFiles
        onAccepted: page.files.upload(selectedFiles)
    }
    FileDialog {
        id: saveDialog
        fileMode: FileDialog.SaveFile
        onAccepted: { page.files.saveToPhone(selectedFile); page.letGo() }
        onRejected: page.letGo()
    }

    dialogs: [properties]
    PropertiesDialog { id: properties }
    Connections {
        target: page.files
        function onPropertiesReady(p) { if (page.StackView.status === StackView.Active) properties.show(p) }
        function onFilterChanged() { if (findBox.text !== page.files.filter) findBox.text = page.files.filter }
    }

    // ---- Search, and the folders to go to ----
    Column {
        id: top
        width: parent.width
        visible: !page.tight || findBox.activeFocus     // held sideways, too: what is typed is seen
        // While files are chosen it keeps its place, or the list would jump away from under the finger.
        enabled: !page.choosing
        opacity: enabled ? 1 : 0.35
        height: visible ? implicitHeight : 0
        bottomPadding: 4
        Rectangle {
            x: Theme.margin
            width: parent.width - 2 * Theme.margin
            height: Math.max(Theme.touch, findBox.contentHeight + 22)
            radius: height / 2
            color: Theme.card
            border.width: findBox.activeFocus ? 2 : 0
            border.color: Theme.accent
            Icon {
                id: glass
                anchors { left: parent.left; leftMargin: 15; verticalCenter: parent.verticalCenter }
                width: 20
                height: 20
                name: "search"
                color: Theme.muted
            }
            TextField {
                id: findBox
                anchors { left: glass.right; leftMargin: 4; right: boxButtons.left; top: parent.top; bottom: parent.bottom }
                leftPadding: 8
                rightPadding: 4
                verticalAlignment: TextInput.AlignVCenter
                font.pixelSize: Theme.body
                color: Theme.text
                placeholderText: "Search in " + page.files.title
                placeholderTextColor: Theme.muted
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                EnterKey.type: Qt.EnterKeySearch
                Accessible.name: "Name to look for"
                onTextChanged: page.files.filter = text
                onAccepted: page.lookBelow()
                background: Item {}
            }
            Row {
                id: boxButtons
                anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                IconButton {
                    visible: findBox.text.length > 0
                    iconSize: 20
                    iconName: "close"
                    iconColor: Theme.muted
                    text: "Clear the Search"
                    onClicked: page.closeFind()
                }
                IconButton {
                    visible: !findBox.text.length
                    iconSize: 20
                    iconName: "sort"
                    text: "Sort"
                    onClicked: page.showSort()
                }
                IconButton {
                    visible: !findBox.text.length
                    iconSize: 20
                    iconName: page.files.grid ? "list" : "grid"
                    text: page.files.grid ? "Show as a List" : "Show as Pictures"
                    onClicked: page.files.grid = !page.files.grid
                }
            }
        }
        AbstractButton {
            id: below
            visible: findBox.text.trim().length > 0 && !page.files.searching && !page.tight    // (the keyboard's Search does the same)
            width: parent.width
            height: visible ? Math.max(Theme.touch, belowText.implicitHeight + 18) : 0
            text: "Look in the Folders Below"
            onClicked: page.lookBelow()
            contentItem: Item {
                Icon { id: belowIcon; x: Theme.margin + 15; anchors.verticalCenter: parent.verticalCenter; width: 20; height: 20; name: "folder"; color: Theme.link }
                Words { id: belowText; anchors { left: belowIcon.right; leftMargin: 12; right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter } text: below.text; color: Theme.link; elide: Text.ElideRight }
            }
        }
        ChipRow {
            id: chips
            // Held sideways the files need the room more; typing, there's nothing to go to.
            visible: !page.finding && !page.files.searching && page.height > 460
            width: parent.width
            height: visible ? Math.max(Theme.touch + 4, Theme.sp(15) + 34) : 0
            onModelChanged: Qt.callLater(showChosen)
            onVisibleChanged: if (visible) Qt.callLater(showChosen)
            function showChosen() { reveal(model.findIndex(p => p.path === page.files.folder)) }
            model: (page.files.canGoUp ? [{ up: true, name: "", kind: "up", path: "" }] : []).concat(page.files.places)
            delegate: AbstractButton {
                id: chip
                required property var modelData
                readonly property bool on: modelData.path === page.files.folder
                height: chips.height
                width: Math.max(Theme.touch, chipRow.width + (modelData.up ? 24 : 30))
                text: modelData.up ? "The Folder Above" : modelData.name
                Accessible.selected: on
                onClicked: modelData.up ? page.files.up() : page.files.open(modelData.path)
                contentItem: Item {
                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width
                        height: parent.height - 12
                        radius: height / 2
                        color: chip.on ? Theme.chosenBg : chip.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                        Row {
                            id: chipRow
                            anchors.centerIn: parent
                            spacing: 7
                            Icon { anchors.verticalCenter: parent.verticalCenter; width: 18; height: 18; name: chip.modelData.kind; color: chip.on ? Theme.chosenText : Theme.text }
                            Words { visible: !chip.modelData.up; text: chip.modelData.name; color: chip.on ? Theme.chosenText : Theme.text; font.weight: Font.Medium; font.pixelSize: Theme.sp(14) }
                        }
                    }
                }
            }
        }
    }
    function lookBelow() {
        if (!findBox.text.trim().length || files.searching) return
        findBox.focus = false
        Qt.inputMethod.hide()
        files.searchBelow()
    }

    // ---- The files ----
    Loader {
        id: view
        anchors { left: parent.left; right: parent.right; top: top.bottom; bottom: parent.bottom }
        sourceComponent: page.files.grid ? pictures : rows
    }
    // Two fingers apart: larger. A mouse at the phone: Ctrl and its wheel, as on the PC.
    TwoFingers {
        anchors.fill: view
        enabled: !!page.win && !page.win.covered && !properties.visible && page.StackView.status === StackView.Active
        onApart: page.step(1)
        onTogether: page.step(-1)
        WheelHandler {
            acceptedModifiers: Qt.ControlModifier
            onWheel: e => page.step(e.angleDelta.y > 0 ? 1 : -1)
        }
    }
    Component {
        id: rows
        ListView {
            id: list
            function first() { return Math.max(0, indexAt(20, contentY + 20)) }
            function show(row) { positionViewAtIndex(row, ListView.Beginning) }
            clip: true
            model: page.files
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            topMargin: 4
            bottomMargin: page.covered + 16
            ScrollBar.vertical: ScrollBar {}
            delegate: FileRow {
                id: item
                required property int index
                required property string name
                required property bool isDir
                required property string path
                required property bool editable
                required property var model
                width: list.width
                text: name
                info: model.info
                kind: model.kind
                picture: model.picture
                ready: model.ready
                tall: page.files.tall
                choosing: page.choosing
                selected: model.selected && !page.oneOff
                onClicked: page.tapped(index, name, model.info, path, isDir, editable)
                onPressAndHold: page.held(index)
                onMore: page.showOne(index, name, model.info, path, isDir, editable)
            }
        }
    }
    Component {
        id: pictures
        GridView {
            id: grid
            // As many as fit at this size: more on a tablet, or on a phone held sideways.
            readonly property int across: Math.max(page.files.columns, Math.round(page.files.columns * width / 412))
            readonly property int gap: across > 3 && width < 600 ? 10 : 14
            function first() { return Math.max(0, indexAt(20, contentY + 20)) }
            function show(row) { positionViewAtIndex(row, GridView.Beginning) }
            clip: true
            model: page.files
            boundsBehavior: Flickable.StopAtBounds
            leftMargin: Theme.margin
            topMargin: 8
            bottomMargin: page.covered + 16
            cellWidth: Math.floor((width - 2 * Theme.margin + gap) / across)
            cellHeight: Math.round((cellWidth - gap) * (page.files.tall ? 1.5 : 0.8)) + Theme.sp(13) + 24
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: cell
                required property int index
                required property string name
                required property bool isDir
                required property string path
                required property bool editable
                required property var model
                width: grid.cellWidth
                height: grid.cellHeight
                FileTile {
                    width: grid.cellWidth - grid.gap
                    height: grid.cellHeight - 6
                    text: cell.name
                    title: cell.model.title
                    info: cell.model.info
                    kind: cell.model.kind
                    picture: cell.model.picture
                    ready: cell.model.ready
                    tall: page.files.tall
                    choosing: page.choosing
                    selected: cell.model.selected && !page.oneOff
                    onClicked: page.tapped(cell.index, cell.name, cell.model.info, cell.path, cell.isDir, cell.editable)
                    onPressAndHold: page.held(cell.index)
                }
            }
        }
    }
    // A folder that was opened starts at its top; going up or back, at the folder it was in. A look for news leaves the
    // list where it is.
    Connections {
        id: place
        target: page.files
        property string folder
        property string filter
        property real y: 0
        function onModelAboutToBeReset() { if (view.item) y = view.item.contentY - view.item.originY }
        function onModelReset() {
            const f = page.files
            if (!view.item || f.folder !== folder || f.searching || f.filter !== filter) { filter = f.filter; return }
            Qt.callLater(stay, y)             // after the list itself has gone to its start
        }
        function stay(y) {
            const list = view.item
            if (!list) return
            list.forceLayout()
            list.contentY = Math.max(list.originY - list.topMargin, Math.min(list.originY + y, list.originY + list.contentHeight + list.bottomMargin - list.height))
        }
        function onFolderChanged() {
            const f = page.files
            if (!view.item || (f.folder === folder && !f.searching)) return
            folder = f.searching ? "" : f.folder
            const row = f.rowOf(f.cameFrom)
            if (row > 0 && !f.searching) {
                view.item.positionViewAtIndex(row, ListView.Center)
            } else {
                view.item.positionViewAtBeginning()
                view.item.contentY = view.item.originY - view.item.topMargin      // with its first gap
            }
        }
    }
    BusyIndicator {
        anchors.centerIn: view
        running: page.files.loading && page.files.count === 0
        visible: running
        palette.dark: Theme.accent
    }
    Column {
        anchors.centerIn: view
        width: parent.width - 64
        spacing: 12
        visible: !page.files.loading && page.files.count === 0
        Icon {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: view.height > 260
            width: 52
            height: 52
            name: page.files.error ? "info" : page.finding || page.files.searching ? "search" : "folder"
            color: Qt.alpha(Theme.muted, 0.7)
        }
        Words {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: page.files.error ? Theme.err : Theme.muted
            text: page.files.error || (page.files.searching ? "Nothing with that name in the folders below." : page.files.filter ? "Nothing in this folder has that in its name." : "This folder is empty.")
        }
        Muted {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            visible: !page.files.error && page.files.hiddenCount > 0 && !page.files.searching
            text: page.files.hiddenCount + (page.files.hiddenCount === 1 ? " hidden file isn't shown." : " hidden files aren't shown.")
            wrapMode: Text.Wrap
        }
    }

    // ---- Over the files, at the bottom ----
    AbstractButton {
        id: newButton
        visible: !page.choosing && !page.files.searching && page.files.folder.length > 0 && !page.win?.keyboardUp && !App.scrollShot.running
        anchors { right: parent.right; rightMargin: Theme.margin; bottom: parent.bottom; bottomMargin: bottomBars.height + bottomBars.anchors.bottomMargin + Theme.margin }
        width: 58
        height: 58
        focusPolicy: Qt.NoFocus
        text: "New or Upload"
        onClicked: page.showNew()
        Accessible.description: page.whyNot
        readonly property color fill: page.locked ? Theme.track : Theme.accent       // (locked: its sheet says why)
        readonly property color ink: page.locked ? Theme.quiet : Theme.accentText
        background: Rectangle { radius: 18; color: newButton.pressed ? Qt.tint(newButton.fill, Qt.alpha(newButton.ink, 0.18)) : newButton.fill }
        contentItem: Item { Icon { anchors.centerIn: parent; width: 26; height: 26; name: "plus"; color: newButton.ink } }
    }

    // Between a bar at the bottom and the screen's edge no slice of a file shows.
    Rectangle {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: bottomBars.visible && bottomBars.any
        height: bottomBars.anchors.bottomMargin + 24
        color: Theme.bg
    }

    // (The page's own, not its content's: that goes away while the server isn't connected, and a transfer that waits for
    // the connection still shows how far it is and can be stopped.)
    Column {
        id: bottomBars
        parent: page
        readonly property bool any: chosenBar.visible || clipBar.visible || endedBar.visible || heldBar.visible || workBar.visible
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 12; bottomMargin: any ? 12 : 0 }
        visible: !App.scrollShot.running
        spacing: 8
        component Bar: Rectangle {
            width: parent.width
            radius: 24
            color: Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.05))
            border.color: Theme.border
        }
        Bar {
            id: clipBar
            visible: App.server.on && page.files.clipboard.length > 0 && !page.files.work && !page.choosing
            height: visible ? Math.max(64, clipText.implicitHeight + 22) : 0
            Words {
                id: clipText
                anchors { left: parent.left; leftMargin: 18; right: pasteButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                text: page.files.clipboard
                elide: Text.ElideRight
                maximumLineCount: 2
                wrapMode: Text.Wrap
            }
            PillButton {
                id: pasteButton
                anchors { right: forget.left; verticalCenter: parent.verticalCenter }
                primary: true
                text: "Paste Here"
                whyNot: page.whyNot
                enabled: !page.files.searching
                onClicked: page.files.paste()
            }
            IconButton {
                id: forget
                anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                iconName: "close"
                iconColor: Theme.muted
                text: "Don't Paste"
                onClicked: page.files.forgetClipboard()
            }
        }
        Bar {
            id: endedBar
            visible: page.files.ended.length > 0 && !page.files.work
            height: visible ? Math.max(68, endedText.implicitHeight + 28) : 0
            Words {
                id: endedText
                anchors { left: parent.left; leftMargin: 18; right: endedClose.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                text: page.files.ended
                wrapMode: Text.Wrap
                maximumLineCount: 5
                elide: Text.ElideRight
            }
            PillButton {
                id: endedClose
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Close"
                onClicked: page.files.closeEnded()
            }
        }
        Bar {      // an upload that isn't done, and Read Only is on
            id: heldBar
            visible: page.files.held.length > 0 && !page.files.work && !page.choosing
            height: visible ? Math.max(68, heldText.implicitHeight + heldWhy.implicitHeight + 32) : 0
            Words {
                id: heldText
                anchors { left: parent.left; leftMargin: 18; right: heldStop.left; rightMargin: 10; top: parent.top; topMargin: 14 }
                text: page.files.held
                elide: Text.ElideMiddle
            }
            Muted {
                id: heldWhy
                anchors { left: heldText.left; right: heldText.right; top: heldText.bottom; topMargin: 4 }
                text: page.whyNot
                wrapMode: Text.Wrap
                maximumLineCount: 4
                elide: Text.ElideRight
            }
            PillButton {
                id: heldStop
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Stop"
                Accessible.name: "Don't Go On With the Upload"
                onClicked: page.files.giveUpHeld()
            }
        }
        Bar {
            id: workBar
            visible: page.files.work.length > 0
            height: visible ? Math.max(68, workText.implicitHeight + 38 + (workInfo.visible ? workInfo.implicitHeight + 5 : 0)) : 0
            Words {
                id: workText
                anchors { left: parent.left; leftMargin: 18; right: stop.left; rightMargin: 10; top: parent.top; topMargin: 14 }
                text: page.files.waiting || page.files.work
                elide: page.files.waiting ? Text.ElideNone : Text.ElideMiddle
                wrapMode: page.files.waiting ? Text.Wrap : Text.NoWrap   // (a sentence, with large text)
            }
            ProgressBar {
                id: workLine
                anchors { left: workText.left; right: workText.right; top: workText.bottom; topMargin: 8 }
                from: 0
                to: 1
                value: Math.max(0, page.files.progress)
                indeterminate: page.files.progress < 0
                palette.dark: Theme.accent
                palette.midlight: Theme.track
            }
            Muted {
                id: workInfo
                anchors { left: workText.left; right: workText.right; top: workLine.bottom; topMargin: 7 }
                visible: text.length > 0
                text: page.files.workInfo
                font.pixelSize: Theme.sp(13)
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 11
                elide: Text.ElideRight
            }
            PillButton {
                id: stop
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Stop"
                onClicked: page.files.stopWork()
            }
        }
        Bar {
            id: chosenBar
            visible: App.server.on && page.choosing
            height: visible ? chosenRow.height + 8 : 0
            Row {
                id: chosenRow
                readonly property real each: width / (App.allowDelete ? 5 : 4)
                anchors { left: parent.left; right: parent.right; margins: 6; verticalCenter: parent.verticalCenter }
                BarButton { width: chosenRow.each; iconName: "download"; text: "Download"; onClicked: page.files.download() }
                BarButton { width: chosenRow.each; iconName: "copy"; text: "Copy"; whyNot: page.whyNot; onClicked: page.files.copy(false) }
                BarButton { width: chosenRow.each; iconName: "cut"; text: "Move"; whyNot: page.whyNot; onClicked: page.files.copy(true) }
                BarButton { width: chosenRow.each; iconName: "rename"; text: "Rename…"; whyNot: page.whyNot; enabled: page.locked || page.files.selected === 1; onClicked: page.files.rename() }
                BarButton { width: chosenRow.each; visible: App.allowDelete; iconName: "trash"; text: "Trash…"; ink: Theme.err; whyNot: page.whyNot; onClicked: page.files.trash() }
            }
        }
    }
}
