// A text of the guide, with its bold names, commands and links.
import QtQuick

Text {
    id: text
    property string words
    property string more                      // at its end, in the color of a link
    text: App.guide.html(words, String(Theme.link), String(Theme.track)) + (more ? " <font color=\"" + Theme.link + "\">" + more + "</font>" : "")
    textFormat: Text.RichText
    wrapMode: Text.Wrap
    lineHeight: 1.18
    font.pixelSize: Theme.body
    color: Theme.soft
    onLinkActivated: (link) => { if (link.startsWith("guide:")) Window.window.go("GuideArticle", { article: link.substring(6) }) }
}
