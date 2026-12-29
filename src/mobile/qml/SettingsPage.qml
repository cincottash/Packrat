import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    title: "Settings"

    component Line: Rectangle { width: parent ? parent.width : 0; height: 1; color: Theme.border }

    Scroller {
        Card {
            width: parent.width
            heading: "Safety"
            padding: 0
            Toggle {
                width: parent.width
                text: "Unlock With Fingerprint or PIN"
                info: App.canLock ? "Asked at the start, and after a minute away" : "This phone has no screen lock: set one up in Android's settings first"
                enabled: App.canLock
                on: App.lock && App.canLock
                onToggledTo: (on) => App.lock = on
            }
            Line {}
            Toggle {
                width: parent.width
                text: "Allow Deleting From This Phone"
                info: "Off: Files has no Delete button, and Docker removes nothing. On: both ask each time"
                on: App.allowDelete
                onToggledTo: (on) => App.allowDelete = on
            }
        }
        Card {
            width: parent.width
            visible: App.canStay
            heading: "Connection"
            padding: 0
            Toggle {
                width: parent.width
                text: "Stay Connected in the Background"
                info: "Console sessions, uploads and downloads go on while another app is in front. Android shows a notification as long as it does"
                on: App.stay
                onToggledTo: (on) => App.stay = on
            }
            Line { visible: noNote.visible }
            ListRow {
                id: noNote
                width: parent.width
                visible: App.stay && !App.mayNotify
                height: visible ? implicitHeight : 0
                line: false
                text: "Notifications Are Off"
                info: "It stays connected, but Android can't show it. Tap to allow them"
                onClicked: App.askToNotify()
                Icon { width: 40; height: 24; name: "next"; color: Theme.muted }
            }
        }
        Card {
            width: parent.width
            heading: "Appearance"
            padding: 0
            ListRow {
                width: parent.width
                text: "Theme"
                info: App.themeName
                onClicked: page.win.go("ThemesPage")
                Icon { width: 40; height: 24; name: "next"; color: Theme.muted }
            }
            Item {
                width: parent.width
                height: Math.max(64, sizeWords.implicitHeight + 20)
                Column {
                    id: sizeWords
                    anchors { left: parent.left; leftMargin: Theme.margin; right: smaller.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Words { width: parent.width; text: "Text Size in the Editor and Console"; wrapMode: Text.Wrap }
                    Muted { width: parent.width; text: "The rest follows the phone's own text size"; wrapMode: Text.Wrap }
                }
                IconButton { id: smaller; anchors { right: size.left; verticalCenter: parent.verticalCenter } iconName: "minus"; text: "Smaller"; enabled: App.textSize > 9; onClicked: App.textSize -= 1 }
                Words { id: size; anchors { right: larger.left; verticalCenter: parent.verticalCenter } width: Math.max(28, implicitWidth); horizontalAlignment: Text.AlignHCenter; text: App.textSize }
                IconButton { id: larger; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } iconName: "plus"; text: "Larger"; enabled: App.textSize < 24; onClicked: App.textSize += 1 }
            }
        }
        Card {
            width: parent.width
            heading: "Console"
            padding: 0
            Toggle {
                width: parent.width
                text: "Keep the Screen On"
                info: "While the console is open"
                on: App.keepOn
                onToggledTo: (on) => App.keepOn = on
            }
        }
        Card {
            width: parent.width
            heading: "About"
            padding: 0
            ListRow {
                width: parent.width
                text: "Guide"
                info: "How things are set up, and what to do when something doesn't work"
                onClicked: page.win.go("GuidePage")
                Icon { width: 40; height: 24; name: "next"; color: Theme.muted }
            }
            ListRow {
                width: parent.width
                text: "Privacy Policy"
                info: "Opens in the browser"
                line: false
                onClicked: Qt.openUrlExternally("https://github.com/cincottash/Packrat/blob/main/PRIVACY.md")
                Icon { width: 40; height: 24; name: "next"; color: Theme.muted }
            }
        }
        Muted {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: Qt.application.name + " " + App.version
        }
    }
}
