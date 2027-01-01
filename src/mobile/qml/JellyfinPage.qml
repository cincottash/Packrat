// The Jellyfin server: who is watching, what is new, the libraries, and the scan. Before that: signing in.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneJellyfin jelly: App.jellyfin
    property string shows                     // for the pictures: "signin" or "code"
    readonly property string how: shows ? "out" : jelly.state === "ready" && !jelly.came ? "asking" : jelly.state
    title: "Jellyfin"
    subtitle: shows ? App.server.name : jelly.watching.length && full.width > width - 180 ? jelly.summary.split(", ").pop() : jelly.summary
    needsServer: !jelly.sample
    showsLock: true
    onShown: jelly.look()
    TextMetrics { id: full; text: page.jelly.summary; font.pixelSize: Theme.small }      // (too long for the bar: who is watching matters more)
    function preview(what) { if (what === "signin" || what === "code") shows = what }
    Connections {
        target: App.server
        function onConnected() { page.jelly.look() }
    }
    Timer {      // only while it is looked at
        interval: 5000
        repeat: true
        running: page.StackView.status === StackView.Active && App.server.on && !App.locked && Qt.application.state === Qt.ApplicationActive
        onTriggered: page.jelly.tick()
        onRunningChanged: if (running) page.jelly.look()          // back in front
    }

    actions: [
        IconButton {
            iconName: "search"
            text: "Search"
            visible: page.how === "ready"
            onClicked: { page.jelly.openSearch(); page.win.go("JellyfinList") }
        },
        IconButton {
            iconName: "more"
            text: "More"
            onClicked: page.win.openSheet("Jellyfin", page.jelly.user ? "Signed in as " + page.jelly.user : "", [
                page.how === "out" ? null : { text: "Refresh", icon: "refresh", run: () => page.jelly.refresh() },
                page.how === "out" ? null : { text: "Open in Jellyfin", icon: "open", run: () => Qt.openUrlExternally(page.jelly.web()) },
                { text: "Guide: Jellyfin on the Phone", icon: "guide", run: () => page.win.go("GuideArticle", { article: "phone-jellyfin" }) },
                page.how === "out" ? null : { text: "Sign Out", icon: "power", run: () => page.jelly.signOut() }
            ])
        }
    ]

    // A pause or a stop: grey when it can't be done, and a tap says why.
    component Does: IconButton {
        property string whyNot
        iconSize: 22
        width: 44
        iconColor: whyNot ? Qt.alpha(Theme.text, 0.35) : Theme.text
        Accessible.description: whyNot
    }

    Loader {
        anchors.fill: parent
        sourceComponent: page.how === "out" ? signIn : page.how === "ready" ? all : waiting
    }

    Component {
        id: waiting
        Scroller {
            Card {
                width: parent.width
                gap: 14
                Row {
                    spacing: 12
                    visible: page.how === "asking"
                    BusyIndicator { width: 32; height: 32; running: parent.visible; palette.dark: Theme.accent }
                    Muted { anchors.verticalCenter: parent.verticalCenter; text: "Asking Jellyfin…" }
                }
                Words { width: parent.width; visible: page.how === "away"; wrapMode: Text.Wrap; lineHeight: 1.1; text: page.jelly.problem }
                Flow {
                    width: parent.width
                    spacing: 10
                    visible: page.how === "away"
                    PillButton { primary: true; text: "Try Again"; onClicked: page.jelly.refresh() }
                    PillButton { text: "Open Docker"; iconName: "docker"; onClicked: page.win.go("DockerPage") }
                }
            }
        }
    }

    Component {
        id: signIn
        Scroller {
            id: form
            property bool typed: false                 // the address is the user's own from now on
            readonly property bool asked: page.jelly.code.length > 0 || page.shows === "code"
            function go() {
                Qt.inputMethod.commit()
                if (page.jelly.busy) return
                Qt.inputMethod.hide()
                page.jelly.signIn(address.text, name.text, password.text)
            }
            Card {
                width: parent.width
                gap: 14
                Words { width: parent.width; text: "Sign In to Jellyfin"; font.pixelSize: Theme.sp(18); font.weight: Font.DemiBold; wrapMode: Text.Wrap; Accessible.role: Accessible.Heading }
                Muted {
                    width: parent.width
                    font.pixelSize: Theme.sp(14)
                    wrapMode: Text.Wrap
                    text: page.shows ? "Found on your server: Media Server, version 10.11.0"
                        : page.jelly.found ? "Found on your server: " + page.jelly.found
                        : page.jelly.searching ? "Looking for it on your server…" : "It wasn't found on your server. Type its address."
                }
                Column {
                    width: parent.width
                    spacing: 14
                    visible: !form.asked
                    Field {
                        id: address
                        width: parent.width
                        label: "Address"
                        placeholder: "192.168.1.20:8096"
                        hints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        enterKey: Qt.EnterKeyNext
                        onEdited: form.typed = true
                        onAccepted: name.focusBox()
                        Binding on text { when: !form.typed; value: page.shows ? "http://192.168.1.20:8096" : page.jelly.address }
                    }
                    Field {
                        id: name
                        width: parent.width
                        label: "User Name"
                        hints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        enterKey: Qt.EnterKeyNext
                        onAccepted: password.focusBox()
                    }
                    Field {
                        id: password
                        width: parent.width
                        label: "Password"
                        echo: TextInput.Password
                        hints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        enterKey: Qt.EnterKeyDone
                        checked: true
                        wrong: page.jelly.wrong
                        onAccepted: form.go()
                        Connections {
                            target: page.jelly
                            function onChanged() { password.wrong = page.jelly.busy ? "" : page.jelly.wrong }
                        }
                    }
                    PillButton {
                        width: parent.width
                        primary: true
                        text: page.jelly.busy ? "Signing In…" : "Sign In"
                        enabled: !page.jelly.busy
                        whyNot: name.text.trim().length ? "" : "Type your Jellyfin user name first."
                        onClicked: form.go()
                    }
                    PillButton {
                        width: parent.width
                        text: "Use Quick Connect"
                        enabled: !page.jelly.busy
                        onClicked: { Qt.inputMethod.hide(); page.jelly.quickConnect(address.text) }
                    }
                }
                Column {
                    width: parent.width
                    spacing: 14
                    visible: form.asked
                    Words {
                        width: parent.width
                        text: "Type this code in Jellyfin on a device where you are signed in. There, tap your picture, then Quick Connect."
                        wrapMode: Text.Wrap
                        lineHeight: 1.1
                    }
                    Words {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        readonly property string six: page.shows ? "482913" : page.jelly.code
                        text: six.length === 6 ? six.slice(0, 3) + " " + six.slice(3) : six
                        Accessible.name: "Code " + six.split("").join(" ")
                        font.pixelSize: Theme.sp(36)
                        font.weight: Font.DemiBold
                        font.letterSpacing: 3
                    }
                    Row {
                        spacing: 12
                        BusyIndicator { width: 28; height: 28; running: form.asked; palette.dark: Theme.accent }
                        Muted { anchors.verticalCenter: parent.verticalCenter; text: "Waiting for the other device…" }
                    }
                    PillButton { text: "Cancel"; onClicked: page.jelly.stopQuickConnect() }
                }
            }
            Muted {
                width: parent.width
                leftPadding: 4
                rightPadding: 4
                wrapMode: Text.Wrap
                text: "This phone keeps the sign-in, locked away by Android. It doesn't keep the password."
            }
        }
    }

    Component {
        id: all
        Scroller {
            id: home
            gap: 14

            Card {
                width: parent.width
                heading: "Watching Now"
                padding: 14
                gap: 14
                Muted { width: parent.width; visible: page.jelly.watching.length === 0; text: "Nobody is watching right now"; font.pixelSize: Theme.body; topPadding: 4; bottomPadding: 4; wrapMode: Text.Wrap }
                Repeater {
                    model: page.jelly.watching
                    Column {
                        id: one
                        required property var modelData
                        required property int index
                        readonly property var time: page.jelly.times[modelData.id] || ({})
                        readonly property string whyNot: App.server.readOnly || (modelData.control ? "" : "This player can't be paused or stopped from here.")
                        width: parent ? parent.width : 0
                        spacing: 12
                        Rectangle { width: parent.width; height: 1; color: Theme.border; visible: one.index > 0 }
                        Item {
                            width: parent.width
                            height: Math.max(still.height, words.implicitHeight, 48)
                            JellyPicture { id: still; anchors.verticalCenter: parent.verticalCenter; width: 76; height: 46; picture: one.modelData.picture; iconName: one.modelData.icon }
                            Column {
                                id: words
                                anchors { left: still.right; leftMargin: 12; right: does.left; rightMargin: 2; verticalCenter: parent.verticalCenter }
                                spacing: 1
                                Words { width: parent.width; text: one.modelData.title; font.weight: Font.DemiBold; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                                Muted { width: parent.width; text: one.modelData.who; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                            }
                            Row {
                                id: does
                                anchors { right: parent.right; rightMargin: -12; verticalCenter: parent.verticalCenter }
                                Does {
                                    iconName: one.modelData.paused ? "play" : "pause"
                                    text: (one.modelData.paused ? "Go On, " : "Pause, ") + one.modelData.title
                                    whyNot: one.whyNot
                                    onClicked: whyNot ? page.win.say(whyNot) : page.jelly.pause(one.modelData.id)
                                }
                                Does {
                                    iconName: "stop"
                                    text: "Stop, " + one.modelData.title
                                    whyNot: one.whyNot
                                    onClicked: whyNot ? page.win.say(whyNot) : page.jelly.stop(one.modelData.id)
                                }
                            }
                        }
                        Item {
                            width: parent.width
                            height: Math.max(6, clock.implicitHeight)
                            Rectangle {
                                anchors { left: parent.left; right: clock.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                                height: 6
                                radius: 3
                                color: Theme.track
                                Rectangle { width: Math.max(height, parent.width * Math.min(100, one.time.share || 0) / 100); height: parent.height; radius: 3; color: one.modelData.paused ? Theme.muted : Theme.accent }
                            }
                            Muted { id: clock; anchors { right: parent.right; verticalCenter: parent.verticalCenter } text: one.time.text || ""; font.features: ({ "tnum": 1 }) }
                        }
                    }
                }
            }

            Column {
                width: parent.width
                visible: page.jelly.latest.length > 0
                spacing: 8
                Item {
                    width: parent.width
                    height: newName.implicitHeight
                    Words { id: newName; leftPadding: 4; text: "New"; color: Theme.muted; font.pixelSize: Theme.small; font.weight: Font.DemiBold; Accessible.role: Accessible.Heading }
                    AbstractButton {
                        id: seeAll
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                        width: Math.max(Theme.touch, seeAllText.implicitWidth + 8)
                        height: Theme.touch                       // larger than its line: only its touch goes over the edge
                        text: "See All"
                        Accessible.name: "See All That Is New"
                        onClicked: { page.jelly.openNew(); page.win.go("JellyfinList") }
                        background: Item {}
                        contentItem: Item { Words { id: seeAllText; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } text: seeAll.text; color: Theme.link; opacity: seeAll.pressed ? 0.6 : 1; font.pixelSize: Theme.small; font.weight: Font.DemiBold } }
                    }
                }
                Row {
                    id: posters
                    readonly property int across: Math.max(App.fontScale > 1.25 ? 2 : 3, Math.floor((width + spacing) / Theme.sp(144)))
                    width: parent.width
                    spacing: 14
                    Repeater {
                        model: page.jelly.latest.slice(0, posters.across)
                        JellyPoster {
                            required property var modelData
                            width: Math.floor((posters.width - posters.spacing * (posters.across - 1)) / posters.across)
                            text: modelData.name
                            info: modelData.info
                            picture: modelData.picture
                            iconName: modelData.icon
                            square: modelData.square
                            onClicked: page.win.go("JellyfinTitle", { titleId: modelData.id })
                        }
                    }
                }
            }

            Card {
                width: parent.width
                heading: "Libraries"
                padding: 0
                Repeater {
                    model: page.jelly.libraries
                    AbstractButton {
                        id: library
                        required property var modelData
                        required property int index
                        width: parent ? parent.width : 0
                        implicitHeight: Math.max(54, libraryName.implicitHeight + 24)
                        text: modelData.name
                        Accessible.name: text + (modelData.count ? ", " + modelData.count : "")
                        onClicked: { page.jelly.openLibrary(modelData.id); page.win.go("JellyfinList") }
                        background: Rectangle {
                            color: library.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
                            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 14; rightMargin: 14 } height: 1; color: Theme.border }
                        }
                        contentItem: Item {
                            Icon { id: kind; x: 14; anchors.verticalCenter: parent.verticalCenter; width: 24; height: 24; name: library.modelData.icon; color: Theme.link }
                            Words { id: libraryName; anchors { left: kind.right; leftMargin: 14; right: count.left; rightMargin: 10; verticalCenter: parent.verticalCenter } text: library.text; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                            Muted { id: count; anchors { right: arrow.left; rightMargin: 8; verticalCenter: parent.verticalCenter } text: library.modelData.count; font.pixelSize: Theme.sp(14) }
                            Icon { id: arrow; anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } width: 18; height: 18; name: "next"; color: Theme.muted }
                        }
                    }
                }
                Muted { width: parent.width; visible: page.jelly.libraries.length === 0; padding: 14; text: "There is no library yet"; font.pixelSize: Theme.body; wrapMode: Text.Wrap }
                Item {
                    id: scanning
                    readonly property bool beside: width - 28 - scan.implicitWidth - 12 >= Theme.sp(96)
                    width: parent.width
                    height: beside ? Math.max(scan.height, last.implicitHeight) + 24 : scan.height + (last.text.length ? last.implicitHeight + 10 : 0) + 24
                    Muted { id: last; x: 14; y: scanning.beside ? (parent.height - height) / 2 : 12; width: scanning.beside ? scan.x - 26 : parent.width - 28; text: page.jelly.scan; wrapMode: Text.Wrap }
                    PillButton {
                        id: scan
                        x: scanning.beside ? parent.width - width - 14 : 14
                        y: parent.height - height - 12
                        width: scanning.beside ? implicitWidth : parent.width - 28
                        primary: true
                        text: page.jelly.scanning ? "Scanning…" : "Scan the Libraries"
                        whyNot: page.jelly.whyNoScan
                        onClicked: page.jelly.startScan()
                    }
                }
            }
        }
    }
}
