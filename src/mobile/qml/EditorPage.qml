// One text file from the server, or Tailscale's access rules. Lines aren't wrapped (their indentation matters); Save keeps the old version beside it.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    property var configs: App.configs         // or App.tailscale.rulesFile, which has the same words
    readonly property bool onServer: configs === App.configs
    property string savedText                 // what the server has
    property bool dirty: false
    property bool finding: false
    title: configs.name || "File"
    titleIsFile: true
    readonly property string place: onServer ? configs.path.replace(/\/[^\/]*$/, "") || "/" : configs.path     // the folder: the name stands above it
    subtitle: configs.opening ? "Opening…" : configs.saving ? "Saving…" : dirty ? "Not saved" : configs.writable || locked ? place : "Read only: " + place
    readonly property bool locked: onServer && App.server.readOnly.length > 0
    elidePath: !dirty && !configs.opening && !configs.saving
    needsServer: !configs.path
    showsLock: onServer
    edgeGap: configs.writable ? 12 : 4

    function backClicked() { if (!handleBack()) win.goBack() }
    function handleBack() {
        if (finding) { closeFind(); return true }
        if (!dirty) { configs.close(); return false }
        Qt.inputMethod.hide()
        leaving.ask({ title: "Leave Without Saving?", text: onServer ? "The changes to " + configs.name + " aren't on the server yet." : "The changes don't count yet.", buttons: ["Save", "Leave Without Saving", "Stay"] })
        return true
    }
    dialogs: [leaving]
    QuestionDialog {
        id: leaving
        property bool then: false
        onAnswered: (button) => {
            if (button === 0) { then = !page.locked; page.save() }     // (with Read Only it's said why it isn't saved)
            else if (button === 1) { page.dirty = false; page.configs.close(); page.win.goBack() }
        }
    }

    function save() { if (dirty && !configs.saving) configs.save(edit.text) }
    function check() { dirty = edit.length !== savedText.length || edit.text !== savedText }

    Connections {
        target: page.configs
        function onTextReady(text) {
            page.savedText = text
            edit.text = text
            page.dirty = false
            edit.cursorPosition = 0
            scroll.contentX = 0
            scroll.contentY = 0
        }
        function onSaved(text) {
            page.savedText = text
            page.check()
            if (leaving.then) {
                leaving.then = false
                if (!page.dirty) { page.configs.close(); page.win.goBack() }
            }
        }
        function onOpenFailed() { page.win.goBack() }
    }

    actions: [
        IconButton {
            iconName: "undo"
            text: "Undo"
            enabled: edit.canUndo && !edit.readOnly
            onClicked: edit.step(true)
        },
        IconButton {
            iconName: "more"
            text: "More"
            onClicked: page.showMore()
        },
        PillButton {
            anchors.verticalCenter: parent.verticalCenter
            slim: 8
            primary: true
            text: "Save"
            visible: page.configs.writable
            enabled: page.dirty && !page.configs.saving && !page.configs.opening
            onClicked: page.save()
        }
    ]
    function showMore() {
        win.openSheet(configs.name, configs.path, [
            { text: "Find", icon: "search", run: () => { page.finding = true; findBox.forceActiveFocus(); Qt.inputMethod.show() } },
            { text: "Redo", icon: "redo", off: !edit.canRedo, run: () => edit.step(false) },
            { text: "Copy Everything", icon: "copy", run: () => { edit.selectAll(); edit.copy(); edit.deselect(); page.win.say(onServer ? "The whole file was copied." : "The rules were copied.") } },
            onServer ? null : { text: "Check", info: "Tailscale looks for mistakes; nothing changes", icon: "select", off: !configs.writable || configs.saving, run: () => configs.check(edit.text) },
            onServer ? null : { text: "How Rules Are Written", icon: "info", run: () => Qt.openUrlExternally("https://tailscale.com/kb/1337/policy-syntax") },
            !onServer || !App.docker.knows(configs.path) ? null : { text: "Check", info: "Docker looks for mistakes; nothing changes", icon: "select", off: configs.saving, run: () => App.docker.check(configs.path, edit.text) },
            !onServer ? null : { text: configs.pinnedFile ? "Unpin From Config Files" : "Pin to Config Files", icon: "bookmark", run: () => configs.togglePin(configs.path) },
            !onServer ? null : { text: "Undo the Last Save", info: "Brings the version before it back", icon: "undo", off: !configs.canUndoSave || configs.saving, locked: page.locked, run: () => configs.undoSave() }
        ])
    }
    function preview(what) {
        if (what === "more") showMore()
        else if (what === "leave") { edit.insert(0, "# "); handleBack() }
        else if (what === "changed") edit.insert(0, "# ")
        else if (what === "find") finding = true
    }

    function closeFind() {
        finding = false
        findBox.focus = false
        Qt.inputMethod.hide()
    }
    function findNext(again) {
        const t = findBox.text.toLowerCase()
        if (!t) return
        const all = edit.text.toLowerCase()
        let at = all.indexOf(t, edit.selectionStart + (again ? 1 : 0))
        if (at < 0) at = all.indexOf(t)
        findNone.visible = at < 0
        if (at >= 0) edit.select(at, at + t.length)
    }

    Rectangle {
        id: findBar
        width: parent.width
        height: page.finding ? Math.max(56, findBox.implicitHeight + 12) : 0
        visible: height > 0
        color: Theme.card
        TextField {
            id: findBox
            anchors { left: parent.left; right: findNone.visible ? findNone.left : nextButton.left; leftMargin: Theme.margin; rightMargin: 8; verticalCenter: parent.verticalCenter }
            implicitHeight: Math.max(Theme.touch, contentHeight + 20)
            leftPadding: 14
            font.pixelSize: Theme.medium
            color: Theme.text
            placeholderText: "Find in this file"
            placeholderTextColor: Theme.muted
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            EnterKey.type: Qt.EnterKeySearch
            Accessible.name: "Text to find"
            onTextChanged: page.findNext(false)
            onAccepted: page.findNext(true)
            background: Rectangle { radius: Theme.radius; color: Theme.input; border.color: findBox.activeFocus ? Theme.accent : Theme.border }
        }
        Muted { id: findNone; anchors { right: nextButton.left; rightMargin: 4; verticalCenter: parent.verticalCenter } visible: false; text: "Not found" }
        IconButton { id: nextButton; anchors { right: closeButton.left; verticalCenter: parent.verticalCenter } iconName: "down"; text: "Find Next"; onClicked: page.findNext(true) }
        IconButton { id: closeButton; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } iconName: "close"; text: "Close Find"; onClicked: page.closeFind() }
    }

    // Line numbers stay at the left while the text is pushed sideways.
    Rectangle {
        id: gutter
        anchors { left: parent.left; top: findBar.bottom; bottom: keys.top }
        width: numbers.implicitWidth + 18
        color: Theme.card
        clip: true
        Text {
            id: numbers
            anchors { right: parent.right; rightMargin: 9 }
            y: 10 - scroll.contentY
            horizontalAlignment: Text.AlignRight
            font: edit.font
            color: Theme.muted
            Accessible.ignored: true
            text: {
                let t = "1"
                for (let i = 2; i <= edit.lineCount; ++i) t += "\n" + i
                return t
            }
        }
        Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.border }
    }
    Flickable {
        id: scroll
        property Item beside: gutter                 // in a scrolling screenshot: the line numbers too
        anchors { left: gutter.right; right: parent.right; top: findBar.bottom; bottom: keys.top }
        contentWidth: Math.max(width, edit.implicitWidth + 40)
        contentHeight: Math.max(height, edit.implicitHeight + 40)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ScrollBar.horizontal: ScrollBar {}
        function follow() {
            const r = edit.cursorRectangle
            const x = r.x + edit.x, y = r.y + edit.y
            if (y < contentY + 4) contentY = Math.max(0, y - 10)
            else if (y + r.height > contentY + height - 12) contentY = Math.min(contentHeight - height, y + r.height - height + 12)
            if (x < contentX + 12) contentX = x < width - 24 ? 0 : x - 40     // back to the line's start when it fits
            else if (x > contentX + width - 24) contentX = Math.min(contentWidth - width, x - width + 48)
        }
        onHeightChanged: if (edit.activeFocus) follow()
        TextEdit {
            id: edit
            x: 10
            y: 10
            width: scroll.contentWidth - 20
            height: scroll.contentHeight - 20
            font.family: "JetBrains Mono"
            font.pixelSize: Theme.sp(App.textSize)
            color: Theme.text
            selectionColor: Theme.accent
            selectedTextColor: Theme.accentText
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.NoWrap
            selectByMouse: true
            persistentSelection: true
            readOnly: page.configs.opening || !page.configs.writable
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase | Qt.ImhMultiLine
            Accessible.name: "Text of " + page.configs.name
            // Enter begins the new line under the start of the one before it: in YAML the indentation is the meaning.
            property int lengthBefore: 0
            property bool stepping: false        // undo and redo bring their own text back
            onTextChanged: {
                if (length === lengthBefore + 1 && !stepping) Qt.callLater(indent)
                lengthBefore = length
                page.check()
            }
            function indent() {
                const at = cursorPosition
                if (at < 1 || getText(at - 1, at) !== "\n") return
                const above = getText(0, at - 1)
                const line = above.slice(above.lastIndexOf("\n") + 1)
                const deeper = /\.ya?ml$/.test(page.configs.name) && /:\s*$/.test(line) && !/^\s*#/.test(line)
                const room = line.match(/^[ \t]*/)[0] + (deeper ? "  " : "")
                if (room) insert(at, room)
            }
            function step(back) {
                stepping = true
                if (back) undo()
                else redo()
                stepping = false
            }
            onCursorRectangleChanged: if (activeFocus || page.finding) scroll.follow()
            cursorDelegate: Rectangle {
                width: 2
                color: Theme.link
                visible: edit.cursorVisible
                SequentialAnimation on opacity {
                    running: edit.cursorVisible
                    loops: Animation.Infinite
                    PropertyAnimation { to: 1; duration: 0 }
                    PauseAnimation { duration: 550 }
                    PropertyAnimation { to: 0; duration: 0 }
                    PauseAnimation { duration: 450 }
                }
            }
        }
    }
    BusyIndicator { anchors.centerIn: scroll; running: page.configs.opening; visible: running; palette.dark: Theme.accent }

    KeyRow {
        id: keys
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: edit.activeFocus && page.win.keyboardUp && !edit.readOnly
        height: visible ? usual : 0
        tight: page.tight
        keys: [
            { key: "tab", text: "Tab" }, { key: ":", text: ":" }, { key: "-", text: "-" }, { key: "\"", text: "\"" }, { key: "/", text: "/" },
            { key: "#", text: "#" }, { key: "=", text: "=" }, { key: "left", icon: "back", name: "Left" }, { key: "right", icon: "next", name: "Right" },
            { key: "up", icon: "up", name: "Up" }, { key: "down", icon: "down", name: "Down" }
        ]
        onPressed: (key) => {
            Qt.inputMethod.commit()
            if (key === "left") edit.cursorPosition = Math.max(0, edit.cursorPosition - 1)
            else if (key === "right") edit.cursorPosition = Math.min(edit.length, edit.cursorPosition + 1)
            else if (key === "up" || key === "down") {
                const r = edit.cursorRectangle
                edit.cursorPosition = edit.positionAt(r.x, r.y + (key === "up" ? -r.height / 2 : r.height * 1.5))
            } else {
                if (edit.selectedText.length) edit.remove(edit.selectionStart, edit.selectionEnd)
                // Two spaces: YAML allows no tab characters.
                edit.insert(edit.cursorPosition, key === "tab" ? (/\.ya?ml$/.test(page.configs.name) ? "  " : "    ") : key)
            }
        }
    }
}
