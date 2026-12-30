// Whatever about the Tailscale network needs something typed, ticked or chosen: the fields come from App.tailscale.form.
// It stays open until Tailscale has said yes, so nothing typed is lost.
import QtQuick
import QtQuick.Controls.Basic

AppPage {
    id: page
    readonly property PhoneTailscale ts: App.tailscale
    property var form: ({})                   // as it was when this opened
    property var values: ({})
    property string problem
    property bool touched: false              // what's wrong is said once something was typed
    title: form.title || ""

    Component.onCompleted: {
        form = ts.form
        const v = {}
        for (const f of form.fields) v[f.key] = f.value
        values = v
        before = JSON.stringify(v)
        problem = ts.formProblem(values)
    }
    function put(key, value) {
        const v = Object.assign({}, values)
        v[key] = value
        values = v
        touched = true
        problem = ts.formProblem(v)
    }
    function submit() {
        touched = true
        Qt.inputMethod.commit()
        if (problem.length || ts.formBusy) return
        Qt.inputMethod.hide()
        ts.submitForm(values)
    }
    // Leaving with something typed or chosen asks first.
    property string before
    function handleBack() {
        if (!ts.formBusy && JSON.stringify(values) !== before) {
            leaving.ask({ title: "Leave Without Saving?", text: "What you typed or chose here is lost then.", buttons: ["Stay", "Leave Without Saving"] })
            return true
        }
        ts.leaveForm()
        return false
    }
    function backClicked() { if (!handleBack()) win.goBack() }
    dialogs: [leaving]
    QuestionDialog {
        id: leaving
        onAnswered: (button) => { if (button === 1) { page.ts.leaveForm(); page.win.goBack() } }
    }
    Connections {
        target: page.ts
        function onFormDone() { page.win.goBack() }
    }

    Scroller {
        id: scroller
        Words {
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: Theme.muted
            lineHeight: 1.1
            text: page.form.text || ""
        }
        Repeater {
            model: page.form.fields || []
            Column {
                id: one
                required property var modelData
                readonly property var f: modelData
                width: parent ? parent.width : 0
                Field {
                    width: parent.width
                    visible: one.f.kind === "text" || one.f.kind === "number"
                    label: one.f.label
                    info: one.f.info || ""
                    placeholder: one.f.placeholder || ""
                    hints: one.f.kind === "number" ? Qt.ImhDigitsOnly : Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    enterKey: Qt.EnterKeyDone
                    Component.onCompleted: if (visible) text = one.f.value
                    onTextChanged: if (visible && text !== String(page.values[one.f.key])) page.put(one.f.key, text)
                    onAccepted: page.submit()
                }
                Card {
                    width: parent.width
                    padding: 0
                    visible: one.f.kind === "switch"
                    Toggle {
                        width: parent.width
                        text: one.f.label
                        info: one.f.info || ""
                        on: !!page.values[one.f.key]
                        enabled: !one.f.off
                        onToggledTo: (on) => page.put(one.f.key, on)
                    }
                }
                Card {
                    width: parent.width
                    heading: one.f.label
                    padding: 0
                    visible: one.f.kind === "choice"
                    Repeater {
                        id: choices
                        model: one.f.options || []
                        Choice {
                            required property var modelData
                            required property int index
                            text: modelData.text
                            on: page.values[one.f.key] === modelData.key
                            last: index === choices.count - 1
                            onClicked: page.put(one.f.key, modelData.key)
                        }
                    }
                }
            }
        }
        Words {
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.Wrap
            text: page.ts.formBusy ? "Asking Tailscale…" : page.ts.formError.length ? page.ts.formError : page.touched ? page.problem : ""
            color: page.ts.formBusy ? Theme.muted : page.ts.formError.length ? Theme.err : Theme.warn
        }
        PillButton {
            width: parent.width
            primary: true
            text: page.form.yes || ""
            enabled: !page.problem.length && !page.ts.formBusy
            onClicked: page.submit()
        }
    }
}
