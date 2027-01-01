// Adding a server (by hand, or with the code the PC app shows), or changing one.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    property string old                       // the server being changed; empty: a new one
    property var fields: ({})
    property bool fromCode: false
    property string trouble
    property bool saving: false
    title: old ? "Edit " + old : "Add a Server"

    Component.onCompleted: {
        const f = old ? App.serverFields(old) : fields
        nameBox.text = f.name || ""
        host.text = f.host || ""
        tailscale.text = f.tailscale || ""
        user.text = f.user || ""
        port.text = f.port || "22"
        for (const m of f.media || []) folders.append({ path: m.path, holds: m.holds, chosen: true })
        if (folders.count === 0) folders.append({ path: "", holds: "", chosen: false })
        before = typed()
    }

    // Leaving with something typed asks first.
    property string before
    function typed() { return [nameBox, host, tailscale, user, password, port].map(b => b.text).join("\n") + "\n" + JSON.stringify(mediaNow()) }
    function mediaNow() {
        const l = []
        for (let i = 0; i < folders.count; ++i) l.push({ path: folders.get(i).path, holds: folders.get(i).holds })
        return l
    }
    ListModel { id: folders }                 // its media folders: path, holds, and whether what it holds was chosen
    function handleBack() {
        if (typed() === before) return false
        leaving.ask({ title: "Leave Without Saving?", text: old ? "The changes to " + old + " aren't saved yet." : "The new server isn't saved yet.", buttons: [old ? "Save" : "Connect", "Leave Without Saving", "Stay"] })
        return true
    }
    function backClicked() { if (!handleBack()) win.goBack() }
    dialogs: [leaving, holding]
    SheetMenu { id: holding }
    QuestionDialog {
        id: leaving
        onAnswered: (button) => {
            if (button === 0) page.save()
            else if (button === 1) page.win.goBack()
        }
    }

    function save() {
        const f = {
            name: nameBox.text, host: host.text, tailscale: tailscale.text, user: user.text, port: port.text, media: mediaNow(),
            password: password.text, trusted: old ? "" : (fields.trusted || "")
        }
        // Each box says what's wrong with it; the first one is gone to.
        const wrong = App.checkServer(f)
        const boxes = { host: host, tailscale: tailscale, user: user, port: port }
        for (let i = 0; i < folders.count; ++i) mediaBoxes.itemAt(i).say(i === (wrong.mediaAt || 0) ? (wrong.media || "") : "")
        let first = null
        for (const k in boxes) {
            boxes[k].wrong = wrong[k] || ""
            if (wrong[k] && !first) first = boxes[k]
        }
        if (!first && wrong.media) first = mediaBoxes.itemAt(wrong.mediaAt || 0)
        if (first) return first.focusBox()
        saving = true                         // with another name it isn't there under the old one: that's no reason to leave twice
        trouble = App.saveServer(f, old)
        saving = false
        if (trouble) return
        password.text = ""
        if (old) win.goBack()
        else win.goHome()
    }

    readonly property int plain: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase

    // Its Read Only switch counts at once, without Save: what protects the server doesn't wait for a button further down.
    readonly property bool locked: old.length > 0 && App.servers.some(s => s.name === old && s.readOnly)

    Scroller {
        gap: 14
        Card {
            width: parent.width
            padding: 0
            visible: page.old.length > 0
            Toggle {
                width: parent.width
                iconName: "lock"
                iconColor: Theme.warn
                text: "Read Only"
                info: page.locked ? "Nothing on this server can be changed from this phone." : "Then nothing on this server can be changed from this phone."
                on: page.locked
                onToggledTo: (on) => App.setReadOnly(page.old, on)
            }
        }
        Muted {
            width: parent.width
            visible: page.old.length > 0
            wrapMode: Text.Wrap
            text: "Looking, opening and downloading work as usual. The PC app has a switch of its own."
        }
        PillButton {
            visible: !page.old && !page.fromCode
            iconName: "scan"
            text: "Scan the Code From the PC"
            onClicked: App.scan()
        }
        Muted {
            width: parent.width
            wrapMode: Text.Wrap
            visible: !page.old
            text: page.fromCode ? "Filled in from the PC app's code. Check it, type your password on the server, and tap Connect."
                                : "The PC app shows the code under Files, Add to Phone. Or fill it in here:"
        }
        Field { id: nameBox; width: parent.width; label: "Name (Optional)"; placeholder: host.text || tailscale.text || "Media Server"; enterKey: Qt.EnterKeyNext; onAccepted: host.focusBox() }
        Field { id: host; width: parent.width; label: "Address at Home"; placeholder: "192.168.1.20"; hints: page.plain | Qt.ImhUrlCharactersOnly; enterKey: Qt.EnterKeyNext; onAccepted: tailscale.focusBox() }
        Field {
            id: tailscale
            width: parent.width
            label: "Tailscale Address (Optional)"
            placeholder: "100.101.102.103"
            hints: page.plain | Qt.ImhUrlCharactersOnly
            enterKey: Qt.EnterKeyNext
            info: "For when you aren't at home. The Network screen finds it automatically once the server has Tailscale."
            onAccepted: user.focusBox()
        }
        Field { id: user; width: parent.width; label: "User Name on the Server"; hints: page.plain; enterKey: Qt.EnterKeyNext; onAccepted: password.focusBox() }
        Field {
            id: password
            width: parent.width
            label: page.old ? "Password (Optional)" : "Password"
            echo: TextInput.Password
            hints: page.plain | Qt.ImhSensitiveData
            enterKey: Qt.EnterKeyDone
            enabled: !page.locked
            opacity: enabled ? 1 : 0.45
            info: page.locked ? "Only for adding this phone's key to the server, which Read Only doesn't allow."
                : page.old ? "Only for a server that doesn't have this phone's key yet. It's used once and isn't kept."
                           : "Used once, to add this phone's key to the server. It isn't kept."
            onAccepted: page.save()
        }
        Field { id: port; width: parent.width; label: "Port"; hints: Qt.ImhDigitsOnly; enterKey: Qt.EnterKeyNext; onAccepted: mediaBoxes.itemAt(0).focusBox() }
        // Films on one drive, shows on two: as many folders as there are.
        Repeater {
            id: mediaBoxes
            model: folders
            delegate: Column {
                id: one
                required property int index
                required property string path
                required property string holds
                required property bool chosen
                function focusBox() { box.focusBox() }
                function say(what) { box.wrong = what }
                width: parent ? parent.width : 0
                spacing: 8
                Field {
                    id: box
                    width: parent.width
                    label: folders.count > 1 ? "Media Folder " + (one.index + 1) : "Media Folder (Optional)"
                    placeholder: "/srv/media/TV"
                    hints: page.plain
                    enterKey: Qt.EnterKeyDone
                    checked: true
                    info: one.index === 0 ? "Files opens there." : "A button in Files leads there."
                    Component.onCompleted: text = one.path
                    onTextChanged: {
                        if (text === one.path) return
                        folders.setProperty(one.index, "path", text)
                        if (!one.chosen) folders.setProperty(one.index, "holds", App.guessHolds(text))
                    }
                    onAccepted: page.save()
                }
                Flow {
                    width: parent.width
                    spacing: 10
                    PillButton {
                        text: "Holds: " + App.holdsText(one.holds)
                        onClicked: holding.show("What It Holds", one.path, ["movies", "tv", "music", ""].map(h => ({
                            text: App.holdsText(h), checked: h === one.holds,
                            run: () => { folders.setProperty(one.index, "holds", h); folders.setProperty(one.index, "chosen", true) } })))
                    }
                    PillButton {
                        visible: folders.count > 1
                        text: "Remove"
                        Accessible.name: "Remove " + (one.path || "This Folder")
                        onClicked: folders.remove(one.index)
                    }
                }
            }
        }
        PillButton {
            text: "Add a Media Folder"
            onClicked: {
                folders.append({ path: "", holds: "", chosen: false })
                Qt.callLater(() => mediaBoxes.itemAt(folders.count - 1).focusBox())
            }
        }

        Words { width: parent.width; visible: page.trouble.length > 0; text: page.trouble; color: Theme.err; wrapMode: Text.Wrap }
        Flow {
            width: parent.width
            spacing: 10
            PillButton { primary: true; text: page.old ? "Save" : "Connect"; onClicked: page.save() }
            PillButton { text: "Cancel"; onClicked: page.backClicked() }
            PillButton { visible: page.old.length > 0; text: "Remove From This Phone…"; onClicked: App.removeServer(page.old) }
        }
    }
    Connections {
        target: App
        // Removed: there's nothing left to edit.
        function onServersChanged() { if (page.old && !page.saving && page.StackView.status === StackView.Active && !App.servers.some(s => s.name === page.old)) page.win.goBack() }
    }
}
