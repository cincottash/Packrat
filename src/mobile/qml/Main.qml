// The window: one screen at a time over Home, the question dialog, the menu sheet, the messages, and the lock.
import QtQuick
import QtQuick.Controls.Basic

ApplicationWindow {
    id: win
    width: 412
    height: 892
    visible: true
    title: Qt.application.name
    color: Theme.bg

    // A window keeps clear of the phone's bars by itself (since Qt 6.9). The screens here do that already, the keyboard
    // included: together it would be twice the room.
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0

    font.pixelSize: Theme.body
    palette.window: Theme.bg
    palette.windowText: Theme.text
    palette.base: Theme.input
    palette.text: Theme.text
    palette.button: Theme.card
    palette.buttonText: Theme.text
    palette.dark: Theme.accent
    palette.mid: Theme.border
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentText
    palette.placeholderText: Theme.muted

    // Before Android 15 the system makes the window smaller for the keyboard: its height isn't known there.
    readonly property bool keyboardUp: App.keyboard > 0 || Qt.inputMethod.visible

    // The layer the dialogs and sheets are in has the window's size. When the phone's resolution or display size changes while
    // the app runs, Qt leaves it in the old one, and they would open beside the screen or under the keyboard.
    readonly property Item layer: Overlay.overlay
    function fitLayer() {
        if (!layer || (layer.width === width && layer.height === height && layer.x === 0 && layer.y === 0)) return
        layer.x = 0
        layer.y = 0
        layer.width = width
        layer.height = height
    }
    // The size and the dots of a pixel change one after the other: looked at at once, and once more when both are there.
    function sizeChanged_() { Qt.callLater(fitLayer); settled.restart() }
    Timer { id: settled; interval: 300; onTriggered: win.fitLayer() }
    readonly property real dots: Screen.devicePixelRatio
    onDotsChanged: sizeChanged_()
    onWidthChanged: sizeChanged_()
    onHeightChanged: sizeChanged_()
    Connections {
        target: win.layer
        function onWidthChanged() { win.sizeChanged_() }
        function onHeightChanged() { win.sizeChanged_() }
    }

    // Something lies over the open screen.
    readonly property bool covered: sheet.visible || question.visible || App.locked

    // ---- Going from screen to screen ----
    function go(page, properties) {
        Qt.inputMethod.hide()
        return stack.push(Qt.resolvedUrl(page + ".qml"), properties || {})
    }
    // A dialog that closes gives the focus back to the box it came from: when its page goes, the keyboard would stay up
    // over the page before, which has nothing to type into.
    property bool leaving: false
    function goBack() {
        Qt.inputMethod.hide()
        leaving = stack.depth > 1
        if (stack.depth > 1) stack.pop()
        else App.leave()
    }
    function goHome() {
        Qt.inputMethod.hide()
        if (stack.depth > 1) stack.pop(null)
    }
    // The phone's Back button: the topmost thing answers it.
    function back() {
        if (sheet.visible) return sheet.close()
        if (question.visible) return question.stepBack()
        if (App.locked) return App.leave()
        if (stack.busy) return
        if (stack.currentItem.closePopup()) return
        if (!stack.currentItem.handleBack()) goBack()
    }
    function openSheet(title, info, actions, after) {
        fitLayer()
        Qt.inputMethod.hide()
        sheet.show(title, info, actions, after)
    }
    function say(text) { toast.say(text) }
    // What can be done with one thing of the Tailscale network or of Docker, or one of several to choose.
    function openTailscaleSheet(title, info, kind, id) { openThing(App.tailscale, title, info, kind, id) }
    function openDockerSheet(title, info, kind, id) { openThing(App.docker, title, info, kind, id) }
    function openThing(part, title, info, kind, id) {
        const lock = App.server.readOnly
        const all = part.actions(kind, id).map(a => Object.assign({}, a, { locked: a.off && lock.length > 0 && a.info === lock }))
        // The same reason under every line is said once, at the top.
        const why = {}
        for (const a of all) if (a.off && !a.locked) why[a.info] = (why[a.info] || 0) + 1
        const often = Object.keys(why).find(w => why[w] > 2) || ""
        openSheet(title, often || info, all.map(a => ({
            text: a.text, icon: a.icon, info: !a.off || a.locked ? a.note || "" : a.info !== often ? a.info : "", wraps: true, off: !!a.off, locked: a.locked, danger: !!a.danger, checked: !!a.checked,
            run: () => part.act(kind, id, a.key)
        })))
    }

    StackView {
        id: stack
        anchors {
            fill: parent
            topMargin: App.safeTop; leftMargin: App.safeLeft; rightMargin: App.safeRight
            bottomMargin: Math.max(App.safeBottom, App.keyboard)
        }
        visible: App.ready && !App.locked
        initialItem: HomePage {}
        onBusyChanged: {
            if (busy || !win.leaving) return
            win.leaving = false
            if (!question.visible) Qt.inputMethod.hide()
        }
        pushEnter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 130 }
            NumberAnimation { property: "x"; from: 40; to: 0; duration: 160; easing.type: Easing.OutCubic }
        }
        pushExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 90 } }
        popEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 130 } }
        popExit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 110 }
            NumberAnimation { property: "x"; from: 0; to: 40; duration: 130; easing.type: Easing.InCubic }
        }
    }

    LockPage {
        anchors.fill: parent
        visible: App.ready && App.locked
    }

    SheetMenu { id: sheet }

    QuestionDialog {
        id: question
        objectName: "question"
        property int asked: 0
        check: typed => App.wrongWith(asked, typed)
        onAnswered: (button, typed) => App.answer(asked, button, typed)
    }

    Connections {
        target: App.files
        function onEndedChanged() { if (App.files.ended && !(stack.currentItem && stack.currentItem.showsEnded)) toast.say(App.files.ended) }
    }
    // The server shows another key than before: said at once, one time. Afterwards the way there stands beside the reason.
    Connections {
        target: App.server
        function onKeyChanged() { if (stack.currentItem.objectName !== "newkey") win.go("NewKeyPage") }
    }
    Toast {
        id: toast
        z: 10
        anchors.horizontalCenter: parent.horizontalCenter
        y: win.height - Math.max(App.safeBottom, App.keyboard) - height - Math.max(84, (stack.currentItem ? stack.currentItem.covered : 0) + 12)
    }

    function showQuestion() {
        const q = App.question
        // Answered or taken back somewhere else: it doesn't stay on the screen.
        if (question.opened && question.asked && q.id !== question.asked) question.dismiss()
        // While the app is locked nothing is asked: a question says something about the server.
        if (App.locked || !q.id || q.id === question.asked) return
        question.asked = q.id
        fitLayer()
        question.ask(q)
    }

    Connections {
        target: App
        // Later: the dialog that was just answered closes first.
        function onQuestionChanged() { Qt.callLater(win.showQuestion) }
        function onLockedChanged() {
            if (App.locked) {
                // Dialogs are drawn over the lock: none stays open. The server's question is asked again afterwards.
                Qt.inputMethod.hide()
                sheet.close()
                stack.currentItem.closePopup()
                question.dismiss()
                question.asked = 0
            } else {
                Qt.callLater(win.showQuestion)
            }
        }
        function onSaid(text) { toast.say(text) }
        function onBackPressed() { win.back() }
        function onCodeRead(fields) {
            stack.pop(null, StackView.Immediate)
            stack.push(Qt.resolvedUrl("ServerForm.qml"), { fields: fields, fromCode: true })
        }
    }

    Connections {
        target: App.tailscale
        function onSheetWanted(title, info, kind, id) { win.openTailscaleSheet(title, info, kind, id) }
        function onFormOpened() { win.go("TailscaleForm") }
        function onKeyWanted() { win.go("TailscaleKey") }
        function onConsoleWanted() { win.goHome(); win.go("ConsolePage") }
    }

    Connections {
        target: App.docker
        function onSheetWanted(title, info, kind, id) { win.openDockerSheet(title, info, kind, id) }
        function onPageWanted(page) { win.go(page, page === "LogPage" ? { source: App.docker } : {}) }
        function onFileWanted(path) { App.configs.open(path); win.go("EditorPage") }
        function onWebWanted(address) { Qt.openUrlExternally(address) }
    }

    Connections {
        target: App.overview
        function onPageWanted(page) { win.go(page) }
        function onFolderWanted(path) { App.files.open(path); win.go("FilesPage") }
    }

    // For the pictures main.cpp takes of each screen (--screenshot).
    function showScreen(name) {
        const pages = {
            overview: "OverviewPage", files: "FilesPage", configs: "ConfigsPage", editor: "EditorPage", console: "ConsolePage", network: "NetworkPage", services: "ServicesPage",
            log: "LogPage", servers: "ServersPage", addserver: "ServerForm", server: "ServerForm", settings: "SettingsPage", themes: "ThemesPage",
            tailscale: "TailscalePage", tsmachine: "TailscaleMachine", tskey: "TailscaleKey",
            guide: "GuidePage", article: "GuideArticle", topic: "GuideTopic",
            docker: "DockerPage", container: "DockerContainer", stack: "DockerStack", variables: "DockerVariables", clean: "DockerClean",
            jellyfin: "JellyfinPage", jellylist: "JellyfinList", jellytitle: "JellyfinTitle", newkey: "NewKeyPage"
        }
        const part = name.split(":")
        if (part[0] === "lock" || part[0] === "unlock") { App.setReadOnly(App.server.name, part[0] === "lock"); return true }
        sheet.close()
        if (part[0] !== "same") stack.pop(null, StackView.Immediate)
        if (part[0] === "services" || part[0] === "log") App.services.refresh()
        if (part[0] === "log") App.services.openLog(0)
        if (part[0] === "tsmachine") App.tailscale.openMachine(part[1])
        if (part[0] === "container" || part[0] === "variables") App.docker.openContainer(part[1])
        if (part[0] === "stack") App.docker.openStack(part[1])
        if (part[0] === "jellylist") part[1] === "new" ? App.jellyfin.openNew() : part[1] === "search" ? App.jellyfin.openSearch() : App.jellyfin.openLibrary(part[1])
        const how = part[0] === "article" ? { article: part[1], part: part[2] || "" } : part[0] === "topic" ? { topic: App.guide.topics[parseInt(part[1])] } : part[0] === "server" ? { old: App.server.name } : part[0] === "jellytitle" ? { titleId: part[1] } : {}
        if (pages[part[0]]) stack.push(Qt.resolvedUrl(pages[part[0]] + ".qml"), how, StackView.Immediate)
        else if (part[0] !== "home" && part[0] !== "same" && part[0] !== "question") return false
        if (part[0] === "question") question.ask({ title: "Restart Jellyfin?", text: "Whoever is watching something now is interrupted for a moment.", buttons: ["Restart", "Cancel"] })
        if (part.length > 1 && stack.currentItem.preview) return stack.currentItem.preview(part[1], part.slice(2).join(":")) !== false
        return true
    }
}
