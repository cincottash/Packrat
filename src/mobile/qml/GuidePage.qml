// The guide's first screen: a search, the large cards to begin with, the topics, and what may not be working.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneGuide guide: App.guide
    readonly property bool finding: findBox.text.trim().length > 0
    readonly property var found: finding ? guide.find(findBox.text) : []
    title: "Guide"
    subtitle: "Works without the internet"
    barLine: false
    onShown: guide.look()

    function handleBack() {
        if (!findBox.text.length) return false
        endSearch()
        return true
    }
    function endSearch() {
        findBox.text = ""
        findBox.focus = false
        Qt.inputMethod.hide()
    }
    function preview(what, more) { if (what === "find") findBox.text = more; else if (what === "end") scroller.contentY = scroller.contentHeight - scroller.height }

    component Heading: Words {
        width: parent ? parent.width : 0
        font.pixelSize: Theme.medium
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
        Accessible.role: Accessible.Heading
    }
    // A line that leads somewhere, from one edge of the screen to the other.
    component Line: ListRow {
        x: -Theme.margin
        width: parent ? parent.width + 2 * Theme.margin : 0
        least: 50
        line: false
        Icon { width: 40; height: 22; name: "next"; color: Theme.muted }
    }

    Rectangle {
        id: box
        x: Math.max(Theme.margin, (parent.width - Theme.widest) / 2)
        y: 2
        width: Math.min(parent.width - 2 * Theme.margin, Theme.widest)
        height: Math.max(Theme.touch, findBox.contentHeight + 22)
        radius: height / 2
        color: Theme.card
        border.width: findBox.activeFocus ? 2 : 1
        border.color: findBox.activeFocus ? Theme.accent : Theme.border
        Icon { id: glass; anchors { left: parent.left; leftMargin: 15; verticalCenter: parent.verticalCenter } width: 20; height: 20; name: "search"; color: Theme.muted }
        TextField {
            id: findBox
            anchors { left: glass.right; leftMargin: 4; right: clear.left; top: parent.top; bottom: parent.bottom }
            leftPadding: 8
            rightPadding: 4
            verticalAlignment: TextInput.AlignVCenter
            font.pixelSize: Theme.body
            color: Theme.text
            placeholderText: "Search the guide"
            placeholderTextColor: Theme.muted
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            EnterKey.type: Qt.EnterKeySearch
            Accessible.name: "Search the guide"
            onAccepted: { focus = false; Qt.inputMethod.hide() }
            background: Item {}
        }
        IconButton {
            id: clear
            anchors { right: parent.right; rightMargin: 5; verticalCenter: parent.verticalCenter }
            visible: findBox.text.length > 0
            width: visible ? 42 : 8
            iconSize: 20
            iconName: "close"
            iconColor: Theme.muted
            text: "Clear the Search"
            onClicked: page.endSearch()
        }
    }

    Item {
        anchors { left: parent.left; right: parent.right; top: box.bottom; topMargin: 4; bottom: parent.bottom }

        Scroller {
            id: scroller
            visible: !page.finding
            gap: 0
            Heading { text: "Start Here"; bottomPadding: 12 }
            Flickable {
                id: cards
                property real tallest: 0
                x: -Theme.margin
                width: parent.width + 2 * Theme.margin
                height: tallest
                contentWidth: row.width
                contentHeight: height
                leftMargin: Theme.margin
                rightMargin: Theme.margin
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.HorizontalFlick
                Row {
                    id: row
                    spacing: 12
                    Repeater {
                        model: page.guide.start
                        AbstractButton {
                            id: card
                            required property var modelData
                            implicitWidth: Math.max(214, Theme.sp(190))
                            implicitHeight: picture.height + words.implicitHeight + 26
                            height: cards.tallest
                            onImplicitHeightChanged: cards.tallest = Math.max(cards.tallest, implicitHeight)
                            text: modelData.title
                            Accessible.name: text + ", " + modelData.foot
                            onClicked: page.win.go("GuideArticle", { article: modelData.id })
                            background: Rectangle {
                                radius: Theme.radius
                                color: card.pressed ? Qt.tint(Theme.card, Qt.alpha(Theme.text, 0.1)) : Theme.card
                                border.color: Theme.border
                            }
                            contentItem: Item {
                                Image {
                                    id: picture
                                    width: parent.width
                                    height: Math.round(width * 122 / 234)
                                    sourceSize: Qt.size(width, height)
                                    source: width > 0 ? "image://icons/drawing/" + card.modelData.id + (App.dark ? "/dark" : "/light") : ""
                                }
                                Column {
                                    id: words
                                    anchors { left: parent.left; right: parent.right; top: picture.bottom; leftMargin: 14; rightMargin: 14; topMargin: 10 }
                                    spacing: 3
                                    Words { width: parent.width; text: card.text; font.weight: Font.DemiBold; wrapMode: Text.Wrap }
                                    Muted { width: parent.width; text: card.modelData.foot; wrapMode: Text.Wrap }
                                }
                            }
                        }
                    }
                }
            }
            Heading { text: "All Topics"; topPadding: 26; bottomPadding: 4 }
            Repeater {
                model: page.guide.topics
                Line {
                    required property var modelData
                    text: modelData.name
                    iconName: modelData.icon
                    onClicked: {
                        if (modelData.articles.length === 1) page.win.go("GuideArticle", { article: modelData.articles[0].id })
                        else page.win.go("GuideTopic", { topic: modelData })
                    }
                }
            }
            Heading { text: "Something's Not Working?"; topPadding: 24; bottomPadding: 4 }
            Repeater {
                model: page.guide.problems
                Line {
                    required property var modelData
                    text: modelData.text
                    onClicked: page.win.go("GuideArticle", { article: modelData.article, part: modelData.part })
                }
            }
        }

        Scroller {
            visible: page.finding
            gap: 0
            Words {
                width: parent.width
                visible: !page.found.length
                topPadding: 8
                wrapMode: Text.Wrap
                color: Theme.muted
                text: "Nothing about that. Try one word, such as \"password\"."
            }
            Repeater {
                model: page.found
                Line {
                    required property var modelData
                    text: modelData.title
                    info: modelData.text
                    line: true
                    onClicked: page.win.go("GuideArticle", { article: modelData.article, part: modelData.part })
                }
            }
        }
    }
}
