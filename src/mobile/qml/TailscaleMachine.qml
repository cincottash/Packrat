// One machine of the Tailscale network: what's known about it, and what can be done with it.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneTailscale ts: App.tailscale
    readonly property var m: ts.machine
    title: m.name || ""
    subtitle: m.server ? m.server + " in " + Qt.application.name : m.ip || ""
    // Removed, or gone from the network meanwhile.
    onMChanged: if (!m.name && StackView.status === StackView.Active) win.goBack()
    function more() { win.openTailscaleSheet(m.name, m.ip, "machine", m.id) }
    function preview(what) { if (what === "more" || what === "media:more") more() }

    actions: IconButton { iconName: "more"; text: "More"; onClicked: page.more() }

    Scroller {
        Flow {
            width: parent.width
            spacing: 8
            visible: (page.m.chips || []).length > 0
            Repeater {
                model: page.m.chips || []
                Tag { required property var modelData; text: modelData.text; tone: modelData.tone }
            }
        }
        Flow {
            width: parent.width
            spacing: 10
            PillButton {
                primary: true
                visible: page.m.authorized === false
                enabled: !page.m.whyNot && !page.ts.busy
                text: "Approve"
                onClicked: page.ts.act("machine", page.m.id, "approve")
            }
            PillButton {
                primary: page.m.authorized !== false
                visible: !!page.m.server
                iconName: "console"
                text: "Open Console"
                onClicked: page.ts.act("machine", page.m.id, "console")
            }
            PillButton { text: "Copy Address"; iconName: "copy"; onClicked: page.ts.copy(page.m.ip) }
            PillButton { text: "Test the Connection"; enabled: !page.m.testWhyNot; onClicked: page.ts.test() }
            PillButton { text: "Rename"; enabled: !page.m.whyNot; onClicked: page.ts.act("machine", page.m.id, "rename") }
        }
        Words {
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.Wrap
            text: page.ts.testText || (page.m.server || page.m.whyNot ? "" : page.m.testWhyNot || "")
            color: page.ts.testState > 0 ? Theme.ok : page.ts.testState < 0 ? Theme.err : Theme.muted
        }

        Card {
            width: parent.width
            padding: 0
            visible: !!page.m.neverShown
            Toggle {
                width: parent.width
                text: "Key Never Expires"
                info: page.m.whyNot ? page.m.whyNot : page.m.neverText || ""
                on: !!page.m.never
                enabled: !page.m.whyNot && !page.ts.busy
                onToggledTo: (on) => page.ts.set("never", on)
            }
        }

        Card {
            width: parent.width
            heading: "Details"
            padding: 0
            Repeater {
                id: facts
                model: page.m.facts || []
                AbstractButton {
                    id: fact
                    required property var modelData
                    required property int index
                    width: parent ? parent.width : 0
                    implicitHeight: Math.max(44, name.implicitHeight + 18, value.implicitHeight + 18)
                    enabled: modelData.copies
                    Accessible.name: modelData.name + ": " + modelData.value
                    onClicked: page.ts.copy(modelData.value)
                    background: Rectangle {
                        color: fact.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent"
                        Rectangle { visible: fact.index < facts.count - 1; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
                    }
                    contentItem: Item {
                        Muted {
                            id: name
                            x: Theme.margin
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, parent.width * 0.42)
                            text: fact.modelData.name
                            wrapMode: Text.Wrap
                        }
                        Words {
                            id: value
                            anchors { left: name.right; leftMargin: 14; right: copyMark.left; rightMargin: fact.modelData.copies ? 8 : 0; verticalCenter: parent.verticalCenter }
                            horizontalAlignment: Text.AlignRight
                            text: fact.modelData.value
                            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                            color: fact.modelData.tone === "ok" ? Theme.ok : fact.modelData.tone === "warn" ? Theme.warn : Theme.text
                        }
                        Icon {
                            id: copyMark
                            anchors { right: parent.right; rightMargin: Theme.margin; verticalCenter: parent.verticalCenter }
                            visible: fact.modelData.copies
                            width: visible ? 18 : 0
                            height: 18
                            name: "copy"
                            color: Theme.muted
                        }
                    }
                }
            }
        }
        PillButton {
            danger: true
            width: parent.width
            enabled: !page.m.whyNot && !page.ts.busy
            text: "Remove From Tailscale..."
            onClicked: page.ts.act("machine", page.m.id, "remove")
        }
        Muted { width: parent.width; visible: !!page.m.whyNot; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter; text: page.m.whyNot || "" }
    }
}
