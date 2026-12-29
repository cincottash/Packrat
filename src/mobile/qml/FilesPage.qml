// The server's folders. Tapping opens; holding a row selects it, and then more can be tapped.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

AppPage {
    id: page
    readonly property PhoneFiles files: App.files
    readonly property bool choosing: files.selected > 0 && !oneOff
    property bool oneOff: false               // the row whose menu is open is the "selection"
    property bool finding: false
    needsServer: true
    title: choosing ? files.selected + " Selected" : files.title
    subtitle: choosing ? "" : files.folder
    elidePath: true
    backIcon: choosing ? "close" : "home"
    backText: choosing ? "Select Nothing" : "Home"
    covered: bottomBars.height + (newButton.visible ? newButton.height + Theme.margin : 0)

    onShown: if (App.server.on && !files.folder) files.start()
    Connections {
        target: App.server
        function onChanged() { if (App.server.on && !page.files.folder) page.files.start() }
    }

    Component.onDestruction: {
        files.clearSelection()
        files.filter = ""
    }

    function backClicked() {
        if (choosing) files.clearSelection()
        else win.goHome()
    }
    function handleBack() {
        if (choosing) { files.clearSelection(); return true }
        if (files.searching) { files.endSearch(); return true }
        if (finding) { closeFind(); return true }
        return App.server.on && files.back()
    }
    function closeFind() {
        finding = false
        findBox.text = ""
        files.filter = ""
        Qt.inputMethod.hide()
    }

    actions: [
        IconButton {
            visible: !page.choosing
            iconName: "search"
            text: "Search"
            iconColor: page.finding ? Theme.link : Theme.text
            onClicked: {
                if (page.finding) return page.closeFind()
                page.finding = true
                findBox.forceActiveFocus()
                Qt.inputMethod.show()
            }
        },
        IconButton {
            visible: !page.choosing
            iconName: "bookmark"
            text: "Places"
            filled: page.files.pinned
            onClicked: page.showPlaces()
        },
        IconButton {
            visible: page.choosing
            iconName: "copy"
            text: "Copy"
            onClicked: { page.files.copy(false); page.files.clearSelection() }
        },
        IconButton {
            visible: page.choosing
            iconName: "cut"
            text: "Cut"
            onClicked: { page.files.copy(true); page.files.clearSelection() }
        },
        IconButton {
            iconName: "more"
            text: "More"
            onClicked: page.choosing ? page.showMany() : page.showView()
        }
    ]

    function showPlaces() {
        const list = files.places.map(p => ({ text: p.name, info: p.path, icon: p.kind === "pin" ? "bookmark" : p.kind, checked: p.path === files.folder, run: () => files.open(p.path) }))
        if (files.folder)
            list.push({ text: files.pinned ? "Unpin This Folder" : "Pin This Folder", icon: files.pinned ? "close" : "plus", run: () => files.togglePin() })
        win.openSheet("Places", "", list)
    }
    function showView() {
        const by = (key, text) => ({ text: "Sort by " + text, icon: "sort", checked: files.sortBy === key, run: () => files.sortBy = key })
        win.openSheet(files.title, files.folder, [
            { text: "Refresh", icon: "refresh", run: () => files.refresh() },
            { text: "Select All", icon: "select", off: files.count === 0, run: () => files.selectAll() },
            { text: "Console in This Folder", icon: "console", run: () => { App.console.startAt(files.folder); win.go("ConsolePage") } },
            { text: "Show Hidden Files", icon: "eye", checked: files.hiddenFiles, run: () => files.hiddenFiles = !files.hiddenFiles },
            by("name", "Name"), by("date", "Date"), by("size", "Size")
        ])
    }
    function remove() { return App.allowDelete ? { text: "Move to the Server's Trash", icon: "trash", danger: true, run: () => files.trash() } : null }
    function showMany() {
        win.openSheet(files.selected + (files.selected === 1 ? " Item Selected" : " Items Selected"), "", [
            { text: "Select All", icon: "select", run: () => files.selectAll() },
            { text: "Duplicate", icon: "plus", run: () => { files.duplicate(); files.clearSelection() } },
            files.selected === 1 ? { text: "Rename", icon: "edit", run: () => files.rename() } : null,
            { text: "Properties", icon: "info", run: () => files.properties() },
            { text: "Copy the Path", icon: "text", run: () => files.copyPath() },
            remove()
        ])
    }
    function showOne(row, name, info, path, isDir, editable) {
        oneOff = true
        files.selectOnly(row)
        win.openSheet(name, info, [
            isDir ? { text: "Open", icon: "folder", run: () => files.open(path) } : null,
            editable ? { text: "Edit", icon: "edit", run: () => page.edit(path) } : null,
            { text: "Copy", icon: "copy", run: () => files.copy(false) },
            { text: "Cut", icon: "cut", run: () => files.copy(true) },
            { text: "Rename", icon: "edit", run: () => files.rename() },
            { text: "Duplicate", icon: "plus", run: () => files.duplicate() },
            isDir ? null : { text: "Save to This Phone", icon: "phone", run: () => { saveDialog.selectedFile = "file:///" + encodeURIComponent(name); saveDialog.open() } },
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
            { text: "Upload Files From This Phone", icon: "upload", run: () => uploadDialog.open() },
            { text: "New Folder", icon: "folder", run: () => files.newFolder() },
            { text: "New File", icon: "file", run: () => files.newFile() }
        ])
    }
    function preview(what) {
        if (what === "sheet") showOne(0, "docker", "Today", files.folder + "/docker", true, false)
        else if (what === "places") showPlaces()
        else if (what === "new") showNew()
        else if (what === "view") showView()
        else if (what === "find") finding = true
        else if (what === "selected") { files.toggleSelected(0); files.toggleSelected(2) }
        else if (what === "clip") { files.selectOnly(0); files.copy(false); files.clearSelection() }
        else if (what === "properties") { files.selectOnly(0); files.properties() }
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
    }

    // ---- Search ----
    Item {
        id: findBar
        width: parent.width
        height: page.finding ? Math.max(56, findBox.implicitHeight + 12) : 0
        visible: height > 0
        TextField {
            id: findBox
            anchors { left: parent.left; right: below.left; leftMargin: Theme.margin; rightMargin: 8; verticalCenter: parent.verticalCenter }
            implicitHeight: Math.max(44, contentHeight + 20)
            leftPadding: 14
            font.pixelSize: Theme.medium
            color: Theme.text
            placeholderText: "Name in this folder"
            placeholderTextColor: Theme.muted
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            EnterKey.type:Qt.EnterKeySearch
            Accessible.name: "Name to look for"
            onTextChanged: page.files.filter = text
            onAccepted: below.clicked()
            background: Rectangle { radius: Theme.radius; color: Theme.input; border.color: findBox.activeFocus ? Theme.accent : Theme.border }
        }
        PillButton {
            id: below
            anchors { right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            text: "Search Below"
            enabled: findBox.text.trim().length > 0 && !page.files.searching
            onClicked: { Qt.inputMethod.hide(); page.files.searchBelow() }
        }
    }

    ListView {
        id: list
        anchors { left: parent.left; right: parent.right; top: findBar.bottom; bottom: bottomBars.top }
        clip: true
        model: page.files
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        ScrollBar.vertical: ScrollBar {}
        header: ListRow {
            width: list.width
            visible: page.files.canGoUp && !page.files.searching
            height: visible ? implicitHeight : 0
            text: ".."
            info: "The folder above"
            iconName: "folder"
            iconFilled: true
            iconColor: Theme.accent
            onClicked: page.files.up()
        }
        footer: Item { width: 1; height: 88 }            // the last row isn't under the button
        delegate: ListRow {
            id: item
            required property int index
            required property string name
            required property bool isDir
            required property string path
            required property bool editable
            required property string kind
            required property var model
            width: list.width
            text: name
            info: model.info
            elideMiddle: true
            selected: model.selected && !page.oneOff
            iconName: isDir ? "folder" : kind
            iconFilled: isDir
            iconColor: isDir ? Theme.accent : Theme.muted
            onClicked: {
                if (page.choosing) page.files.toggleSelected(index)
                else if (isDir) page.files.open(path)
                else if (editable) page.edit(path)
                else page.showOne(index, name, model.info, path, isDir, editable)
            }
            onPressAndHold: { page.oneOff = false; page.files.toggleSelected(index) }
            IconButton {
                visible: !page.choosing
                iconName: "more"
                iconColor: Theme.muted
                text: "More for " + item.name
                onClicked: page.showOne(item.index, item.name, item.model.info, item.path, item.isDir, item.editable)
            }
        }
        Connections {
            target: page.files
            function onFolderChanged() { list.positionViewAtBeginning() }
        }
    }
    BusyIndicator {
        anchors.centerIn: list
        running: page.files.loading && page.files.count === 0
        visible: running
        palette.dark: Theme.accent
    }
    Column {
        anchors.centerIn: list
        width: parent.width - 64
        spacing: 12
        visible: !page.files.loading && page.files.count === 0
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

    PillButton {
        id: newButton
        visible: !page.choosing && !page.files.searching && page.files.folder.length > 0 && !page.win?.keyboardUp && !App.scrollShot.running
        anchors { right: parent.right; rightMargin: Theme.margin; bottom: bottomBars.top; bottomMargin: Theme.margin }
        implicitHeight: Math.max(56, Theme.sp(16) + 38)
        primary: true
        iconName: "plus"
        text: "New or Upload"
        onClicked: page.showNew()
    }

    Column {
        id: bottomBars
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        Rectangle {
            width: parent.width
            height: visible ? Math.max(60, clipText.implicitHeight + 20) : 0
            visible: page.files.clipboard.length > 0 && !page.files.work
            color: Theme.card
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            Words {
                id: clipText
                anchors { left: parent.left; leftMargin: Theme.margin; right: pasteButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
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
        Rectangle {
            width: parent.width
            height: visible ? Math.max(64, workText.implicitHeight + 34) : 0
            visible: page.files.work.length > 0
            color: Theme.card
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            Words {
                id: workText
                anchors { left: parent.left; leftMargin: Theme.margin; right: stop.left; rightMargin: 8; top: parent.top; topMargin: 12 }
                text: page.files.work
                elide: Text.ElideMiddle
            }
            ProgressBar {
                anchors { left: workText.left; right: workText.right; top: workText.bottom; topMargin: 8 }
                from: 0
                to: 1
                value: Math.max(0, page.files.progress)
                indeterminate: page.files.progress < 0
                palette.dark: Theme.accent
                palette.midlight: Theme.track
            }
            PillButton {
                id: stop
                anchors { right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
                text: "Stop"
                onClicked: page.files.stopWork()
            }
        }
    }
}
