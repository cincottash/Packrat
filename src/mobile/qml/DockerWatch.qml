// Keeps a Docker screen up to date while it's the one that shows.
import QtQuick
import QtQuick.Controls.Basic

Timer {
    required property var page
    interval: 5000
    repeat: true
    running: page.StackView.status === StackView.Active && App.server.on && !App.locked && Qt.application.state === Qt.ApplicationActive
    onTriggered: App.docker.tick()
}
