// An article of the guide. Its steps show how far they are: done ones are folded to a line that says how the app knows,
// the next one has a filled number.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    property string article
    property string part                      // the heading to begin at
    readonly property PhoneGuide guide: App.guide
    readonly property var what: guide.article(article)
    readonly property var steps: guide.round >= 0 ? guide.steps(article) : []
    readonly property int done: steps.filter(s => s.state === "done").length
    title: what.name || ""
    subtitle: guide.round >= 0 ? guide.foot(article) : ""
    barLine: !steps.length
    onShown: { arrived = true; guide.look() }

    // Asked for one heading: there from the start, not after the screen has slid in.
    property bool arrived: false
    function toPart() {
        if (arrived || !part) return
        for (let i = 0; i < items.count; ++i) {
            const x = items.itemAt(i)
            if (x && x.modelData.text === part) scroller.contentY = Math.max(0, Math.min(x.y + Theme.margin - 6, scroller.contentHeight - scroller.height))
        }
    }
    function preview(what) { if (what === "end") scroller.contentY = scroller.contentHeight - scroller.height; else if (what === "down") scroller.contentY = Math.min(scroller.contentHeight - scroller.height, scroller.contentY + scroller.height * 0.85) }

    Rectangle {
        id: progress
        x: Math.max(Theme.margin, (parent.width - Theme.widest) / 2)
        width: Math.min(parent.width - 2 * Theme.margin, Theme.widest)
        height: visible ? 6 : 0
        radius: 3
        visible: page.steps.length > 0 && !page.tight
        color: Theme.track
        Accessible.role: Accessible.ProgressBar
        Accessible.name: page.done + " of " + page.steps.length + " steps done"
        Rectangle {
            width: parent.width * page.done / Math.max(1, page.steps.length)
            height: parent.height
            radius: 3
            color: Theme.link
            Behavior on width { enabled: page.arrived; NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
        }
    }

    Item {
        anchors { left: parent.left; right: parent.right; top: progress.bottom; bottom: parent.bottom }
        Scroller {
            id: scroller
            gap: 0
            onContentHeightChanged: page.toPart()
            onHeightChanged: page.toPart()
            GuideWords {
                width: parent.width
                words: page.what.intro || ""
            }
            Repeater {
                id: items
                model: page.what.items
                Loader {
                    id: slot
                    required property var modelData
                    width: parent ? parent.width : 0
                    sourceComponent: modelData.kind === "step" ? step : block
                    Component {
                        id: step
                        GuideStep {
                            width: slot.width
                            step: slot.modelData
                            progress: page.steps[slot.modelData.step] || ({ state: "later", text: "", seen: false })
                            onTicked: (on) => page.guide.tick(page.article, slot.modelData.step, on)
                        }
                    }
                    Component {
                        id: block
                        GuideBlock { width: slot.width; block: slot.modelData }
                    }
                }
            }
        }
    }
}
