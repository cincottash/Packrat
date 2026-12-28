// How the server is reached, Tailscale, and what makes it reachable from outside: DuckDNS and Nginx Proxy Manager.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneNetwork net: App.network
    title: "Network"
    subtitle: App.server.name
    onShown: { net.look(); net.measure() }

    actions: IconButton {
        iconName: "refresh"
        text: "Check Again"
        onClicked: { page.net.look(); page.net.measure() }
    }
    function preview(what) { if (what === "end") scroller.contentY = scroller.contentHeight - scroller.height }

    component Choice: AbstractButton {
        id: choice
        property string info
        property bool on: false
        property bool last: false
        width: parent ? parent.width : 0
        implicitHeight: Math.max(60, words.implicitHeight + 20)
        opacity: enabled ? 1 : 0.45
        Accessible.role: Accessible.RadioButton
        Accessible.checked: on
        Accessible.name: text + ". " + info
        background: Rectangle {
            color: choice.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
            Rectangle { visible: !choice.last; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
        }
        contentItem: Item {
            Rectangle {
                id: dot
                x: Theme.margin + 2   // in the middle of the icons below, the texts in one line with theirs
                anchors.verticalCenter: parent.verticalCenter
                width: 22
                height: 22
                radius: 11
                color: "transparent"
                border.width: 2
                border.color: choice.on ? Theme.accent : Theme.muted
                Rectangle { anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: Theme.accent; visible: choice.on }
            }
            Column {
                id: words
                anchors { left: dot.right; leftMargin: 16; right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
                spacing: 2
                Words { width: parent.width; text: choice.text; wrapMode: Text.Wrap }
                Muted { width: parent.width; text: choice.info; visible: text.length > 0; wrapMode: Text.Wrap }
            }
        }
    }

    Scroller {
        id: scroller
        Card {
            width: parent.width
            heading: "How the Server Is Reached"
            padding: 0
            visible: App.server.state !== "none"
            Choice {
                text: "Automatic"
                info: "The home address first, then Tailscale"
                on: page.net.way === "auto"
                onClicked: page.net.way = "auto"
            }
            Choice {
                text: "Home Address Only"
                info: "Works on the home network"
                on: page.net.way === "address"
                enabled: page.net.routes.some(r => !r.tailscale)
                onClicked: page.net.way = "address"
            }
            Choice {
                text: "Tailscale Only"
                info: page.net.hasTailscaleAddress ? "Works anywhere" : "This server has no Tailscale address yet"
                on: page.net.way === "tailscale"
                enabled: page.net.hasTailscaleAddress
                last: page.net.routes.length === 0
                onClicked: page.net.way = "tailscale"
            }
            Repeater {
                id: routes
                model: page.net.routes
                ListRow {
                    required property var modelData
                    required property int index
                    width: parent ? parent.width : 0
                    text: modelData.title
                    info: modelData.host
                    state_: modelData.state
                    stateColor: modelData.inUse ? Theme.ok : modelData.failed ? Theme.err : Theme.muted
                    iconName: modelData.tailscale ? "network" : "home"
                    line: index < routes.count - 1
                    onClicked: page.net.measure()
                }
            }
        }

        // What came of the way that was just chosen.
        Card {
            width: parent.width
            visible: App.server.state === "connecting" || App.server.state === "failed"
            Words {
                width: parent.width
                wrapMode: Text.Wrap
                text: App.server.state === "connecting" ? "Connecting to " + App.server.name + "..." : App.server.error
                color: App.server.state === "connecting" ? Theme.text : Theme.err
            }
            PillButton {
                visible: App.server.state === "failed"
                text: "Try Again"
                onClicked: { App.server.connectNow(); page.net.measure() }
            }
        }

        Card {
            width: parent.width
            heading: "Tailscale on This Phone"
            Words {
                width: parent.width
                wrapMode: Text.Wrap
                text: page.net.tailscaleText
                color: page.net.tailscaleOn ? Theme.ok : Theme.text
            }
            Muted {
                width: parent.width
                visible: text.length > 0
                wrapMode: Text.Wrap
                text: page.net.serverTailscale
            }
            Flow {
                width: parent.width
                spacing: 10
                PillButton {
                    visible: page.net.tailscaleInstalled
                    enabled: !page.net.tailscaleBusy
                    primary: !page.net.tailscaleOn
                    text: page.net.tailscaleOn ? "Turn Off" : "Turn On"
                    onClicked: page.net.turnTailscale(!page.net.tailscaleOn)
                }
                PillButton {
                    primary: !page.net.tailscaleInstalled
                    text: page.net.tailscaleInstalled ? "Open the Tailscale App" : "Get the Tailscale App"
                    onClicked: page.net.openTailscale()
                }
                PillButton {
                    visible: page.net.offer.length > 0
                    primary: page.net.tailscaleOn
                    text: "Use " + page.net.offer + " for This Server"
                    width: Math.min(implicitWidth, parent.width)
                    onClicked: page.net.useOffer()
                }
            }
        }

        Card {
            width: parent.width
            heading: "DuckDNS"
            Words {
                width: parent.width
                visible: text.length > 0
                wrapMode: Text.Wrap
                text: page.net.duckText
                color: page.net.duckState > 0 ? Theme.ok : page.net.duckState < 0 ? Theme.err : Theme.text
            }
            Field {
                id: duckDomain
                width: parent.width
                label: "Domain"
                placeholder: "myserver.duckdns.org"
                hints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                text: page.net.duckDomain
                enterKey: Qt.EnterKeyDone
                onAccepted: if (duckCheck.enabled) duckCheck.clicked()
            }
            Field {
                id: duckToken
                width: parent.width
                label: "Token"
                echo: TextInput.Password
                hints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                placeholder: page.net.duckHasToken ? "Kept, locked by Android" : "From duckdns.org"
                info: "Only needed to point the domain at your server's address again."
                enterKey: Qt.EnterKeyDone
                onAccepted: Qt.inputMethod.hide()   // changing the address takes its own tap
            }
            Flow {
                width: parent.width
                spacing: 10
                PillButton {
                    id: duckCheck
                    text: page.net.duckBusy ? "Checking..." : "Check"
                    enabled: !page.net.duckBusy && duckDomain.text.trim().length > 0
                    onClicked: { Qt.inputMethod.hide(); page.net.duckDomain = duckDomain.text; page.net.duckCheck() }
                }
                PillButton {
                    text: "Update the Address"
                    enabled: !page.net.duckBusy && duckDomain.text.trim().length > 0 && (page.net.duckHasToken || duckToken.text.length > 0)
                    onClicked: { Qt.inputMethod.hide(); page.net.duckDomain = duckDomain.text; page.net.duckUpdate(duckToken.text); duckToken.text = "" }
                }
            }
        }

        Card {
            width: parent.width
            heading: "Nginx Proxy Manager"
            Repeater {
                model: page.net.npmHosts
                Column {
                    required property var modelData
                    width: parent ? parent.width : 0
                    spacing: 2
                    Words { width: parent.width; text: modelData.name; wrapMode: Text.WrapAnywhere }
                    Muted { width: parent.width; text: modelData.info; wrapMode: Text.Wrap; color: modelData.bad ? Theme.err : Theme.muted }
                }
            }
            Words { width: parent.width; visible: text.length > 0; wrapMode: Text.Wrap; text: page.net.npmText }
            Field {
                id: npmUrl
                width: parent.width
                label: "Address"
                placeholder: "http://192.168.1.20:81"
                hints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                text: page.net.npmUrl
                enterKey: Qt.EnterKeyNext
                onAccepted: npmEmail.focusBox()
            }
            Field {
                id: npmEmail
                width: parent.width
                label: "Email"
                hints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
                text: page.net.npmEmail
                enterKey: Qt.EnterKeyNext
                onAccepted: npmPassword.focusBox()
            }
            Field {
                id: npmPassword
                width: parent.width
                label: "Password"
                echo: TextInput.Password
                hints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                placeholder: page.net.npmHasPassword ? "Kept, locked by Android" : ""
                enterKey: Qt.EnterKeyDone
                onAccepted: if (npmShow.enabled) npmShow.clicked()
            }
            PillButton {
                id: npmShow
                text: page.net.npmBusy ? "Loading..." : "Show the Proxy Hosts"
                enabled: !page.net.npmBusy && npmUrl.text.trim().length > 0 && npmEmail.text.trim().length > 0 && (page.net.npmHasPassword || npmPassword.text.length > 0)
                onClicked: { Qt.inputMethod.hide(); page.net.npmLoad(npmUrl.text, npmEmail.text, npmPassword.text); npmPassword.text = "" }
            }
        }
    }
}
