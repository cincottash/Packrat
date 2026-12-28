// Text as it is: a file's name from the server never turns into formatting.
import QtQuick
import QtQuick.Controls.Basic

Label {
    textFormat: Text.PlainText
    font.pixelSize: Theme.body
    color: Theme.text
}
