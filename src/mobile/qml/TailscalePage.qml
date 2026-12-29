// The user's Tailscale network, laid out as on Tailscale's website: machines, services, DNS, users, access rules, the
// change log and the settings.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneTailscale ts: App.tailscale
    property string tab: "machines"
    property bool searching: false
    title: "Tailscale"
    subtitle: ts.summary || ts.network
    onShown: ts.look(tab)
    Component.onCompleted: ts.search = ""
    onTabChanged: ts.look(tab)

    function handleBack() {
        if (searching) { closeSearch(); return true }
        if (tab !== "machines") { tab = "machines"; return true }
        return false
    }
    function backClicked() { closeSearch(); win.goBack() }
    function closeSearch() { searching = false; ts.search = "" }
    function preview(what, more) {
        if (what === "search") { searching = true; ts.search = "media"; return }
        tab = what
        tabs.positionViewAtIndex(tabs.all.findIndex(t => t.key === what), ListView.Contain)
        if (more === "end" && list.item.contentHeight > list.item.height) list.item.contentY = list.item.contentHeight - list.item.height
        if (more === "add") ts.act("add", "", what === "services" ? "service" : what === "users" ? "invite" : what === "dns" ? "nameserver" : "webhook")
        if (more === "key") ts.act("add", "", "authKey")
        if (more === "user") win.openTailscaleSheet("Sam Example", "", "user", "u1")
    }

    actions: [
        IconButton {
            iconName: "search"
            text: "Search"
            visible: ["machines", "users", "log"].includes(page.tab)
            onClicked: { if (page.searching) page.closeSearch(); else { page.searching = true; searchBox.focusBox(); Qt.inputMethod.show() } }
        },
        IconButton { iconName: "refresh"; text: "Refresh"; enabled: !page.ts.loading; onClicked: page.ts.refresh(page.tab) },
        IconButton {
            iconName: "key"
            text: page.ts.hasKey ? "Your Key" : "Connect With a Key"
            iconColor: page.ts.hasKey ? Theme.text : Theme.link
            onClicked: page.ts.hasKey ? page.win.openTailscaleSheet("Your Key", page.ts.keyText, "ownKey", "") : page.win.go("TailscaleKey")
        }
    ]

    ListView {
        id: tabs
        readonly property var all: [
            { key: "machines", text: "Machines" }, { key: "services", text: "Services" }, { key: "dns", text: "DNS" }, { key: "users", text: "Users" },
            { key: "rules", text: "Access Rules" }, { key: "log", text: "Log" }, { key: "settings", text: "Settings" }
        ]
        width: parent.width
        height: page.tight ? 0 : Math.max(56, Theme.body + 40)
        visible: !page.tight
        orientation: ListView.Horizontal
        boundsBehavior: Flickable.StopAtBounds
        leftMargin: Theme.margin
        rightMargin: Theme.margin
        spacing: 8
        model: all
        delegate: AbstractButton {
            id: chip
            required property var modelData
            readonly property bool on: page.tab === modelData.key
            height: tabs.height
            width: chipText.implicitWidth + 32
            text: modelData.text
            Accessible.role: Accessible.PageTab
            Accessible.name: modelData.text
            Accessible.selected: on
            onClicked: { page.closeSearch(); page.tab = modelData.key; tabs.positionViewAtIndex(index, ListView.Contain) }
            required property int index
            contentItem: Item {
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width
                    height: Math.min(parent.height - 14, chipText.implicitHeight + 18)
                    radius: height / 2
                    color: chip.on ? Theme.accent : chip.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                    border.width: chip.on ? 0 : 1
                    border.color: Theme.border
                    Words { id: chipText; anchors.centerIn: parent; text: chip.modelData.text; color: chip.on ? Theme.accentText : Theme.text; font.weight: Font.DemiBold; font.pixelSize: Theme.sp(14) }
                }
            }
        }
    }
    Item {
        id: searchRow
        anchors.top: tabs.bottom
        width: parent.width
        height: page.searching ? searchBox.implicitHeight + 8 : 0
        visible: page.searching
        Field {
            id: searchBox
            x: Theme.margin
            width: parent.width - 2 * Theme.margin
            placeholder: page.tab === "machines" ? "Name, address, system, tag" : page.tab === "users" ? "Name, email, role" : "Who, what, which machine"
            hints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            enterKey: Qt.EnterKeySearch
            text: page.ts.search
            onTextChanged: page.ts.search = text
            onAccepted: Qt.inputMethod.hide()
        }
    }
    Loader {
        id: list
        anchors { left: parent.left; right: parent.right; top: searchRow.bottom; bottom: parent.bottom }
        sourceComponent: ({ machines: machinesTab, services: servicesTab, dns: dnsTab, users: usersTab, rules: rulesTab, log: logTab, settings: settingsTab })[page.tab]
    }
    Rectangle {      // something is being asked for
        id: asking
        anchors { left: parent.left; right: parent.right; top: searchRow.bottom }
        height: 2
        color: Theme.accent
        visible: page.ts.busy || page.ts.loading
        SequentialAnimation on opacity {
            running: asking.visible
            loops: Animation.Infinite
            NumberAnimation { from: 1; to: 0.25; duration: 600 }
            NumberAnimation { from: 0.25; to: 1; duration: 600 }
        }
    }

    // What stands in a tab instead of its list: it needs a key, is being asked for, or didn't come.
    component Notice: Card {
        id: notice
        property string of
        readonly property string words: page.ts.notices[of] || ""
        width: parent ? parent.width : 0
        gap: 14
        visible: words.length > 0
        Words { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.1; text: notice.words; color: Theme.muted }
        PillButton {
            visible: !page.ts.hasKey && notice.of !== "machines"
            primary: true
            iconName: "key"
            text: "Connect With a Key"
            onClicked: page.win.go("TailscaleKey")
        }
        PillButton { visible: page.ts.hasKey && !page.ts.loading && notice.of !== "machines"; text: "Try Again"; onClicked: page.ts.refresh(page.tab) }
    }
    component AddButton: PillButton {
        property string what
        property string whyNot
        iconName: "plus"
        enabled: !whyNot && !page.ts.busy
        onClicked: page.ts.act("add", "", what)
    }
    component Why: Muted { width: parent ? parent.width : 0; visible: text.length > 0; wrapMode: Text.Wrap }

    component Rows: Repeater {
        id: rows
        property string kind
        property string what
        property bool lastLine: false          // a line under the last one too: something follows in the card
        ListRow {
            required property var modelData
            required property int index
            width: parent ? parent.width : 0
            text: modelData.text
            line: rows.lastLine || index < rows.count - 1
            onClicked: page.win.openTailscaleSheet(modelData.id, rows.what, rows.kind, modelData.id)
        }
    }
    component NoneRow: Words { width: parent ? parent.width : 0; padding: Theme.margin; color: Theme.muted; wrapMode: Text.Wrap }
    component Group: Card {
        id: group
        property string name
        width: parent ? parent.width : 0
        heading: name
        padding: 0
        visible: !page.ts.notices.settings
        Repeater {
            model: page.ts.options.filter(o => o.group === group.name)
            Column {
                id: option
                required property var modelData
                width: parent ? parent.width : 0
                Toggle {
                    width: parent.width
                    visible: !option.modelData.choice
                    text: option.modelData.title
                    info: option.modelData.whyNot && page.ts.mayChange ? option.modelData.whyNot : option.modelData.about
                    on: option.modelData.on
                    enabled: !option.modelData.whyNot && !page.ts.busy
                    onToggledTo: (on) => page.ts.set(option.modelData.name, on)
                }
                ListRow {
                    width: parent.width
                    visible: option.modelData.choice
                    line: false
                    text: option.modelData.title
                    info: option.modelData.shown || option.modelData.whyNot
                    enabled: !option.modelData.whyNot && !page.ts.busy
                    opacity: enabled ? 1 : 0.5
                    onClicked: page.win.openTailscaleSheet(option.modelData.title, "", "option", option.modelData.name)
                    Icon { width: 22; height: 22; name: "down"; color: Theme.muted }
                }
            }
        }
    }

    // ---- Machines ----
    Component {
        id: machinesTab
        Scroller {
            gap: 12
            Card {
                width: parent.width
                gap: 12
                visible: !page.searching
                Item {
                    width: parent.width
                    height: Math.max(phoneWords.implicitHeight, turn.height)
                    Column {
                        id: phoneWords
                        anchors { left: parent.left; right: turn.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                        spacing: 2
                        Words { width: parent.width; text: "This Phone"; font.weight: Font.DemiBold }
                        Muted { width: parent.width; wrapMode: Text.Wrap; text: App.network.tailscaleText; color: App.network.tailscaleOn ? Theme.ok : Theme.muted }
                    }
                    PillButton {
                        id: turn
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                        enabled: !App.network.tailscaleBusy
                        primary: !App.network.tailscaleOn
                        text: !App.network.tailscaleInstalled ? "Get It" : App.network.tailscaleOn ? "Turn Off" : "Turn On"
                        Accessible.name: text + ", Tailscale on this phone"
                        onClicked: App.network.tailscaleInstalled ? App.network.turnTailscale(!App.network.tailscaleOn) : App.network.openTailscale()
                    }
                }
            }
            Card {
                width: parent.width
                gap: 12
                visible: !page.searching && (!page.ts.hasKey || page.ts.keyNotice.length > 0)
                Words {
                    width: parent.width
                    wrapMode: Text.Wrap
                    lineHeight: 1.1
                    text: page.ts.hasKey ? page.ts.keyNotice : "With a key from Tailscale's website this screen does what the website does: rename and remove machines, turn key expiry off, change DNS, users and rules."
                    color: page.ts.hasKey ? Theme.warn : Theme.muted
                }
                PillButton { primary: !page.ts.hasKey; iconName: "key"; text: page.ts.hasKey ? "Use Another Key" : "Connect With a Key"; onClicked: page.win.go("TailscaleKey") }
            }
            Notice { of: "machines" }
            Repeater {
                model: page.ts.machines
                AbstractButton {
                    id: one
                    required property var modelData
                    width: parent ? parent.width : 0
                    implicitHeight: inside.implicitHeight + 26
                    Accessible.name: modelData.name + ", " + modelData.status + ", " + modelData.ip
                    onClicked: { page.ts.openMachine(modelData.id); page.win.go("TailscaleMachine") }
                    onPressAndHold: page.win.openTailscaleSheet(modelData.name, modelData.ip, "machine", modelData.id)
                    background: Rectangle {
                        radius: Theme.radius
                        color: one.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                        border.color: Theme.border
                    }
                    contentItem: Item {
                        Rectangle { id: dot; x: Theme.margin; y: 13 + (machineName.implicitHeight - height) / 2; width: 10; height: 10; radius: 5; color: one.modelData.online ? Theme.ok : Qt.alpha(Theme.muted, 0.6) }
                        Column {
                            id: inside
                            anchors { left: dot.right; leftMargin: 12; right: arrow.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                            spacing: 6
                            Words { id: machineName; width: parent.width; text: one.modelData.name; font.pixelSize: Theme.medium; font.weight: Font.DemiBold; elide: Text.ElideRight }
                            Flow {
                                width: parent.width
                                spacing: 6
                                visible: one.modelData.chips.length > 0
                                Repeater { model: one.modelData.chips; Tag { required property var modelData; text: modelData.text; tone: modelData.tone } }
                            }
                            Muted { width: parent.width; text: [one.modelData.ip, one.modelData.system, one.modelData.status].filter(t => t).join(", "); wrapMode: Text.Wrap }
                        }
                        Icon { id: arrow; anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } width: 20; height: 20; name: "next"; color: Theme.muted }
                    }
                }
            }
        }
    }

    // ---- Services ----
    Component {
        id: servicesTab
        Scroller {
            Notice { of: "services" }
            Muted { width: parent.width; visible: !page.ts.notices.services; wrapMode: Text.Wrap; text: "A service has a name and an address of its own, whichever machine runs it: jellyfin instead of media:8096." }
            Card {
                width: parent.width
                padding: 0
                visible: page.ts.services.length > 0
                Repeater {
                    id: serviceRows
                    model: page.ts.services
                    ListRow {
                        required property var modelData
                        required property int index
                        width: parent ? parent.width : 0
                        text: modelData.name
                        info: [modelData.address, modelData.ports ? "port " + modelData.ports : ""].filter(t => t).join(", ")
                        state_: modelData.comment
                        line: index < serviceRows.count - 1
                        onClicked: page.win.openTailscaleSheet(modelData.name, modelData.address, "service", modelData.id)
                    }
                }
            }
            Words { width: parent.width; visible: !page.ts.notices.services && page.ts.services.length === 0; text: "No services yet."; color: Theme.muted }
            AddButton { visible: !page.ts.notices.services; what: "service"; text: "Add a Service"; whyNot: page.ts.mayChange ? "" : "x" }
            Why { visible: !page.ts.notices.services && !page.ts.mayChange; text: "Your key may only look." }
        }
    }

    // ---- DNS ----
    Component {
        id: dnsTab
        Scroller {
            id: dnsScroll
            readonly property var d: page.ts.dns
            readonly property bool here: !page.ts.notices.dns
            Notice { of: "dns" }
            Card {
                width: parent.width
                heading: "Names"
                padding: 0
                visible: dnsScroll.here
                ListRow {
                    width: parent.width
                    text: page.ts.network || "Your network's name isn't known yet"
                    info: "Your network's name"
                    enabled: page.ts.network.length > 0
                    onClicked: page.ts.copy(page.ts.network)
                }
                Toggle {
                    width: parent.width
                    text: "MagicDNS"
                    info: "Reach machines by their names: http://media:8096 works on every machine, without its address."
                    on: !!dnsScroll.d.magic
                    enabled: !dnsScroll.d.whyNot && !page.ts.busy
                    onToggledTo: (on) => page.ts.set("magic", on)
                }
                Toggle {
                    width: parent.width
                    text: "HTTPS Certificates"
                    info: dnsScroll.d.httpsWhyNot && !dnsScroll.d.whyNot ? dnsScroll.d.httpsWhyNot : "Lets a machine get a real certificate for its name. The names of those machines are then in the public list of certificates."
                    on: !!dnsScroll.d.https
                    enabled: !dnsScroll.d.httpsWhyNot && !page.ts.busy
                    onToggledTo: (on) => page.ts.set("httpsEnabled", on)
                }
            }
            Card {
                width: parent.width
                heading: "Nameservers: Who Is Asked for the Names of the Internet"
                padding: 0
                visible: dnsScroll.here
                Rows { model: dnsScroll.d.servers || []; kind: "nameserver"; what: "Nameserver"; lastLine: true }
                NoneRow { visible: (dnsScroll.d.servers || []).length === 0; text: "None: every machine asks its own." }
                Toggle {
                    width: parent.width
                    text: "Use These Instead of Each Machine's Own"
                    on: !!dnsScroll.d.override
                    enabled: !dnsScroll.d.whyNot && !page.ts.busy && (dnsScroll.d.servers || []).length > 0
                    onToggledTo: (on) => page.ts.set("override", on)
                }
            }
            AddButton { visible: dnsScroll.here; what: "nameserver"; text: "Add a Nameserver"; whyNot: dnsScroll.d.whyNot || "" }
            Card {
                width: parent.width
                heading: "Nameservers for Certain Domains"
                padding: 0
                visible: dnsScroll.here
                Rows { model: dnsScroll.d.splits || []; kind: "split"; what: "Asked of its own nameserver" }
                NoneRow { visible: (dnsScroll.d.splits || []).length === 0; text: "None." }
            }
            AddButton { visible: dnsScroll.here; what: "split"; text: "Add a Domain"; whyNot: dnsScroll.d.whyNot || "" }
            Card {
                width: parent.width
                heading: "Search Domains: Tried at the End of a Short Name"
                padding: 0
                visible: dnsScroll.here
                Rows { model: dnsScroll.d.searches || []; kind: "searchDomain"; what: "Search domain" }
                NoneRow { visible: (dnsScroll.d.searches || []).length === 0; text: "None." }
            }
            AddButton { visible: dnsScroll.here; what: "searchDomain"; text: "Add a Search Domain"; whyNot: dnsScroll.d.whyNot || "" }
            Why { visible: dnsScroll.here && text.length > 0; text: dnsScroll.d.whyNot || "" }
        }
    }

    // ---- Users ----
    Component {
        id: usersTab
        Scroller {
            Notice { of: "users" }
            Card {
                width: parent.width
                padding: 0
                visible: page.ts.users.length > 0
                Repeater {
                    id: userRows
                    model: page.ts.users
                    ListRow {
                        required property var modelData
                        required property int index
                        width: parent ? parent.width : 0
                        text: modelData.name
                        info: [modelData.login, modelData.info].filter(t => t).join("\n")
                        state_: modelData.status
                        stateColor: modelData.good ? Theme.ok : Theme.warn
                        line: index < userRows.count - 1
                        onClicked: page.win.openTailscaleSheet(modelData.name, modelData.login, modelData.invite ? "invite" : "user", modelData.id)
                    }
                }
            }
            Words { width: parent.width; visible: !page.ts.notices.users && page.ts.users.length === 0; text: "No users found."; color: Theme.muted }
            AddButton { visible: !page.ts.notices.users; what: "invite"; text: "Invite Someone" }
        }
    }

    // ---- Access rules ----
    Component {
        id: rulesTab
        Scroller {
            Notice { of: "rules" }
            Muted { width: parent.width; visible: !page.ts.notices.rules; wrapMode: Text.Wrap; text: "Which machine may reach which, and who may use Tailscale SSH. It's the same text as on the website, comments included." }
            PillButton {
                visible: !page.ts.notices.rules
                primary: page.ts.rulesFile.writable
                iconName: page.ts.rulesFile.writable ? "edit" : "text"
                text: page.ts.rulesFile.writable ? "Edit the Rules" : "Open the Rules"
                onClicked: { page.ts.rulesFile.open(); page.win.go("EditorPage", { configs: page.ts.rulesFile }) }
            }
            Card {
                width: parent.width
                visible: !page.ts.notices.rules
                Words {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: page.ts.rules.replace(/\t/g, "  ").trim()
                    font.family: "JetBrains Mono"
                    font.pixelSize: Theme.sp(12)
                }
            }
        }
    }

    // ---- Change log ----
    Component {
        id: logTab
        ListView {
            id: logList
            readonly property real side: Math.max(Theme.margin, (width - Theme.widest) / 2)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            model: page.ts.notices.log ? [] : page.ts.log
            topMargin: Theme.margin
            bottomMargin: Theme.margin
            header: Column {
                x: logList.side
                width: logList.width - 2 * logList.side
                spacing: 12
                bottomPadding: 12
                Notice { of: "log" }
                PillButton { visible: !page.ts.notices.log; text: page.ts.logDays; iconName: "down"; onClicked: page.win.openTailscaleSheet("Which Changes", "", "logDays", "") }
                Words { width: parent.width; visible: !page.ts.notices.log && page.ts.log.length === 0; text: page.ts.search ? "No changes found." : "Nothing was changed."; color: Theme.muted }
            }
            delegate: Item {
                id: entry
                required property var modelData
                width: logList.width
                height: words.implicitHeight + 22
                Column {
                    id: words
                    x: logList.side
                    width: logList.width - 2 * logList.side
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Words { width: parent.width; text: entry.modelData.what; wrapMode: Text.Wrap }
                    Muted { width: parent.width; text: entry.modelData.who; wrapMode: Text.Wrap }
                    Muted { width: parent.width; visible: text.length > 0; text: entry.modelData.details; wrapMode: Text.Wrap }
                }
                Rectangle { x: logList.side; width: words.width; height: 1; anchors.bottom: parent.bottom; color: Theme.border }
            }
        }
    }

    // ---- Settings ----
    Component {
        id: settingsTab
        Scroller {
            id: settingsScroll
            readonly property bool here: !page.ts.notices.settings
            Notice { of: "settings" }
            Group {
                name: "Machines"
                ListRow {
                    width: parent.width
                    line: false
                    text: "A Sign-In Lasts"
                    info: page.ts.signInDays.text || ""
                    enabled: !page.ts.signInDays.whyNot && !page.ts.busy
                    opacity: enabled ? 1 : 0.5
                    onClicked: page.ts.act("add", "", "signInDays")
                    Icon { width: 22; height: 22; name: "next"; color: Theme.muted }
                }
            }
            Group { name: "Users" }
            Group { name: "Network" }
            Card {
                width: parent.width
                heading: "Keys"
                padding: 0
                visible: settingsScroll.here
                Repeater {
                    id: keyRows
                    model: page.ts.keys
                    ListRow {
                        required property var modelData
                        required property int index
                        width: parent ? parent.width : 0
                        text: modelData.name
                        info: modelData.info
                        line: index < keyRows.count - 1
                        onClicked: page.win.openTailscaleSheet(modelData.name, modelData.info, "key", modelData.id)
                    }
                }
                Words { visible: page.ts.keys.length === 0; padding: Theme.margin; text: "No keys."; color: Theme.muted }
            }
            AddButton { visible: settingsScroll.here; what: "authKey"; text: "Make an Auth Key"; whyNot: page.ts.mayChange ? "" : "x" }
            Card {
                width: parent.width
                heading: "Webhooks: Messages When Something Happens"
                padding: 0
                visible: settingsScroll.here
                Repeater {
                    id: hookRows
                    model: page.ts.webhooks
                    ListRow {
                        required property var modelData
                        required property int index
                        width: parent ? parent.width : 0
                        text: modelData.name
                        info: modelData.info
                        line: index < hookRows.count - 1
                        onClicked: page.win.openTailscaleSheet(modelData.name, modelData.info, "webhook", modelData.id)
                    }
                }
                Words { visible: page.ts.webhooks.length === 0; padding: Theme.margin; text: "None yet."; color: Theme.muted }
            }
            AddButton { visible: settingsScroll.here; what: "webhook"; text: "Add a Webhook"; whyNot: page.ts.mayChange ? "" : "x" }
            Why { visible: settingsScroll.here && !page.ts.mayChange; text: "Your key may only look." }
        }
    }
}
