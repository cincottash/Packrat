// The articles of one topic of the guide.
import QtQuick

AppPage {
    id: page
    property var topic: ({ name: "", info: "", articles: [] })
    title: topic.name
    subtitle: topic.info

    Scroller {
        Card {
            width: parent.width
            padding: 0
            Repeater {
                id: rows
                model: page.topic.articles
                ListRow {
                    required property var modelData
                    required property int index
                    width: parent ? parent.width : 0
                    text: modelData.title
                    info: modelData.info
                    line: index < rows.count - 1
                    onClicked: page.win.go("GuideArticle", { article: modelData.id })
                    Icon { width: 40; height: 22; name: "next"; color: Theme.muted }
                }
            }
        }
    }
}
