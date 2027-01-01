// One title of Jellyfin's: its poster, what it's about, the facts of its file, and what is in it (a show's seasons, a
// season's episodes, an album's songs).
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    property string titleId
    readonly property PhoneJellyfin jelly: App.jellyfin
    readonly property var it: jelly.details[titleId] || ({})
    title: it.kind || ""
    needsServer: !jelly.sample
    onShown: jelly.openTitle(titleId)

    // What is in it as posters (seasons, a collection's movies), or as rows (episodes, songs).
    readonly property var inside: it.inside || []
    readonly property bool asRows: it.insideName === "Episodes" || it.insideName === "Songs"

    Scroller {
        gap: 18
        Row {
            spacing: 12
            visible: !page.it.came && !page.it.problem
            BusyIndicator { width: 32; height: 32; running: parent.visible; palette.dark: Theme.accent }
            Muted { anchors.verticalCenter: parent.verticalCenter; text: "Asking Jellyfin…" }
        }
        Words { width: parent.width; visible: text.length > 0; text: page.it.problem || ""; wrapMode: Text.Wrap }

        Item {
            id: head
            width: parent.width
            height: Math.max(poster.height, words.implicitHeight)
            visible: !!page.it.came
            JellyPicture {
                id: poster
                width: Math.min(150, Math.round(parent.width * 0.36))
                height: Math.round(width * (page.it.square ? 1 : 1.5))
                corner: 12
                picture: page.it.picture || ""
                iconName: page.it.icon || "video"
            }
            Column {
                id: words
                anchors { left: poster.right; leftMargin: 16; right: parent.right }
                spacing: 6
                Words { width: parent.width; text: page.it.title || ""; font.pixelSize: Theme.sp(20); font.weight: Font.DemiBold; wrapMode: Text.Wrap; maximumLineCount: 5; elide: Text.ElideRight; Accessible.role: Accessible.Heading }
                Muted { width: parent.width; text: page.it.info || ""; visible: text.length > 0; font.pixelSize: Theme.sp(14); wrapMode: Text.Wrap }
                Muted { width: parent.width; text: page.it.facts || ""; visible: text.length > 0; font.pixelSize: Theme.sp(14); wrapMode: Text.Wrap }
            }
        }
        PillButton {
            visible: !!page.it.came
            primary: true
            iconName: "open"
            text: "Open in Jellyfin"
            onClicked: Qt.openUrlExternally(page.jelly.web(page.titleId))
        }
        Words {
            width: parent.width
            visible: text.length > 0
            text: page.it.about || ""
            color: Theme.soft
            wrapMode: Text.Wrap
            lineHeight: 1.15
        }

        Card {
            width: parent.width
            heading: page.it.insideName || ""
            padding: 0
            visible: page.asRows && page.inside.length > 0
            Repeater {
                id: rows
                model: page.asRows ? page.inside : []
                AbstractButton {
                    id: one
                    required property var modelData
                    required property int index
                    readonly property bool wide: !!modelData.wide
                    width: parent ? parent.width : 0
                    implicitHeight: Math.max(wide ? 74 : 54, lines.implicitHeight + 18)
                    text: modelData.name
                    enabled: wide                 // (a song has no page of its own)
                    Accessible.name: text + (modelData.info ? ", " + modelData.info : "") + (modelData.played ? ", Watched" : "")
                    onClicked: page.win.go("JellyfinTitle", { titleId: modelData.id })
                    background: Rectangle {
                        color: one.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
                        Rectangle { visible: one.index < rows.count - 1; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
                    }
                    contentItem: Item {
                        JellyPicture {
                            id: still
                            x: 12
                            anchors.verticalCenter: parent.verticalCenter
                            visible: one.wide
                            width: visible ? 92 : 0
                            height: 52
                            picture: one.modelData.picture || ""
                            iconName: one.modelData.icon
                        }
                        Column {
                            id: lines
                            anchors { left: still.right; leftMargin: one.wide ? 14 : 4; right: seen.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                            spacing: 2
                            Words { width: parent.width; text: one.text; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                            Muted { width: parent.width; visible: one.wide && text.length > 0; text: one.modelData.info || ""; elide: Text.ElideRight }
                        }
                        Icon { id: seen; anchors { right: length.left; rightMargin: length.visible ? 10 : 0; verticalCenter: parent.verticalCenter } visible: one.wide && !!one.modelData.played; width: visible ? 20 : 0; height: 20; name: "check"; color: Theme.ok }
                        Muted { id: length; anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter } visible: !one.wide; width: visible ? implicitWidth : 0; text: one.wide ? "" : one.modelData.info || "" }
                    }
                }
            }
        }
        Column {
            width: parent.width
            spacing: 10
            visible: !page.asRows && page.inside.length > 0
            Words { leftPadding: 4; text: page.it.insideName || ""; color: Theme.muted; font.pixelSize: Theme.small; font.weight: Font.DemiBold; Accessible.role: Accessible.Heading }
            Grid {
                id: posters
                width: parent.width
                columns: Math.max(App.fontScale > 1.25 ? 2 : 3, Math.floor((width + spacing) / Theme.sp(144)))
                spacing: 14
                Repeater {
                    model: page.asRows ? [] : page.inside
                    JellyPoster {
                        required property var modelData
                        width: Math.floor((posters.width - posters.spacing * (posters.columns - 1)) / posters.columns)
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
            heading: "Facts"
            padding: 0
            visible: facts.count > 0
            Repeater {
                id: facts
                model: page.it.rows || []
                FactRow {
                    required property var modelData
                    required property int index
                    fact: modelData
                    line: index < facts.count - 1
                }
            }
        }
    }
}
