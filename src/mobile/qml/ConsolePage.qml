// A console on the server. The session goes on while other screens are open.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneConsole session: App.console
    title: "Console"
    subtitle: App.server.offline && session.state !== "open" ? "This phone has no network" : ({ connecting: "Connecting…", open: App.server.name, ended: "The session ended", closed: App.server.name })[session.state] || ""
    needsServer: session.state === "closed"
    showsLock: false                          // it says more, over the terminal

    onShown: {
        App.setConsoleShown(true)
        if (App.server.on) session.start()
        term.forceActiveFocus()
    }
    StackView.onDeactivating: { App.setConsoleShown(false); term.settle() }
    Component.onDestruction: App.setConsoleShown(false)
    Connections {
        target: App.server
        function onConnected() { if (page.StackView.status === StackView.Active && page.session.state === "closed") page.session.start() }
    }

    actions: [
        IconButton {
            visible: page.session.hasSelection
            iconName: "copy"
            text: "Copy the Selected Text"
            onClicked: { page.session.copySelection(); term.selectNothing() }
        },
        IconButton {
            iconName: "bookmark"
            text: "Saved Commands"
            onClicked: page.showCommands()
        },
        IconButton {
            iconName: "more"
            text: "More"
            onClicked: page.win.openSheet("Console", App.server.name, [
                { text: "Paste", icon: "paste", off: page.session.state !== "open", run: () => page.session.paste() },
                { text: "Copy Everything", info: "What scrolled off the top too", icon: "copy", run: () => page.session.copyAll() },
                { text: "Larger Text", icon: "plus", off: App.textSize >= 24, run: () => App.textSize += 1 },
                { text: "Smaller Text", icon: "minus", off: App.textSize <= 9, run: () => App.textSize -= 1 },
                page.session.state === "open" ? { text: "End the Session", icon: "stop", danger: true, run: () => page.session.end() }
                                              : { text: "New Session", icon: "console", run: () => page.session.start() }
            ])
        }
    ]

    function showCommands() {
        const c = session.commands
        // Then the keyboard, for Enter.
        let used = false
        const list = c.map((x, i) => ({ text: x.name, info: x.command, icon: "console", off: session.state !== "open", run: () => { session.useCommand(i); used = true } }))
        list.push({ text: "Save a Command…", icon: "plus", run: () => session.addCommand() })
        if (c.length) list.push({ text: "Remove a Command…", icon: "trash", run: () => Qt.callLater(showRemove) })
        win.openSheet("Saved Commands", "They're typed in for you; Enter runs them.", list, () => {
            if (!used) return
            term.forceActiveFocus()
            Qt.inputMethod.show()
        })
    }
    function showRemove() {
        win.openSheet("Remove a Command", "", session.commands.map((x, i) => ({ text: x.name, info: x.command, icon: "trash", danger: true, run: () => session.removeCommand(i) })))
    }
    function preview(what, more) {
        if (what === "commands") showCommands()
        else if (what === "type") { for (const k of more) session.key(k); session.key("enter") }
    }

    LockLine {
        id: lockLine
        width: parent.width
        visible: App.server.readOnly.length > 0 && !page.tight
        height: visible ? implicitHeight : 0
        border.width: 0
        text: "Read Only doesn't cover what you type here."
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.lockEdge }
    }
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: lockLine.bottom; bottom: endBar.top }
        color: Theme.c.log_bg
        TerminalItem {
            id: term
            anchors { fill: parent; leftMargin: 8; rightMargin: 4; topMargin: 6; bottomMargin: 4 }
            console: page.session
            fontSize: Theme.sp(App.textSize)
            textColor: Theme.text
            backColor: Theme.c.log_bg
            selectionColor: Qt.alpha(Theme.accent, 0.55)
            focus: true
            Accessible.role: Accessible.Terminal
            Accessible.name: "Console"
        }
        Flickable {
            id: flick
            property bool selecting: false
            anchors.fill: term
            contentWidth: width + term.wider * term.cellWidth     // lines that came while the phone was held sideways
            contentHeight: height + term.scrollable * term.lineHeight
            boundsBehavior: Flickable.StopAtBounds
            interactive: !selecting && !term.wholeScreen
            clip: true
            // A finger's place becomes the nearest line; a screenshot piece must never begin below where it was asked to.
            onContentYChanged: {
                const back = term.scrollable - contentY / term.lineHeight
                if (moving) term.scrollTo(Math.round(back))
                else if (App.scrollShot.running) term.scrollTo(Math.ceil(back - 0.01))
            }
            onContentXChanged: if (moving) term.sideTo(Math.round(contentX / term.cellWidth))
            property Item beside: parent                     // in a scrolling screenshot: the edges too
            onMovementEnded: follow()
            function follow() {
                if (moving) return
                contentY = (term.scrollable - term.scrolled) * term.lineHeight
                contentX = term.side * term.cellWidth
            }
            onContentHeightChanged: follow()
            onContentWidthChanged: follow()
            Connections {
                target: term
                function onScrollChanged() { flick.follow() }
            }
            ScrollBar.vertical: ScrollBar {}
            ScrollBar.horizontal: ScrollBar { policy: term.wider > 0 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
            MouseArea {
                width: flick.contentWidth
                height: flick.contentHeight
                preventStealing: flick.selecting
                onClicked: {
                    term.selectNothing()
                    term.forceActiveFocus()
                    Qt.inputMethod.show()
                }
                onPressAndHold: (m) => { flick.selecting = true; term.selectWordAt(m.x - flick.contentX, m.y - flick.contentY) }
                onPositionChanged: (m) => { if (flick.selecting) term.extendSelectionTo(m.x - flick.contentX, m.y - flick.contentY) }
                onReleased: flick.selecting = false
                onCanceled: flick.selecting = false
            }
        }
        BusyIndicator { anchors.centerIn: parent; running: page.session.state === "connecting" && !App.server.offline; visible: running; palette.dark: Theme.accent }
    }

    Rectangle {
        id: endBar
        anchors { left: parent.left; right: parent.right; bottom: keys.top }
        visible: page.session.state === "ended"
        height: visible ? 64 : 0
        color: Theme.card
        Words { anchors { left: parent.left; leftMargin: Theme.margin; right: again.left; verticalCenter: parent.verticalCenter } text: "The session ended."; elide: Text.ElideRight }
        PillButton {
            id: again
            anchors { right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
            primary: true
            text: "New Session"
            onClicked: page.session.start()
        }
    }
    KeyRow {
        id: keys
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        tight: page.tight
        keys: [
            { key: "esc", text: "Esc" }, { key: "tab", text: "Tab" }, { key: "ctrl", text: "Ctrl", on: page.session.ctrl },
            { key: "up", icon: "up", name: "Up" }, { key: "down", icon: "down", name: "Down" }, { key: "left", icon: "left", name: "Left" }, { key: "right", icon: "right", name: "Right" },
            { key: "|", text: "|" }, { key: "/", text: "/" }, { key: "-", text: "-" }, { key: "~", text: "~" },
            { key: "home", text: "Home" }, { key: "end", text: "End" }, { key: "pageup", text: "PgUp" }, { key: "pagedown", text: "PgDn" }
        ]
        enabled: page.session.state === "open"
        opacity: enabled ? 1 : 0.5
        onPressed: (key) => { term.settle(); page.session.key(key) }
    }
}
