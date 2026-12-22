import QtQuick
import Panbooru

// One state's text in the lookup window, vertically centred; `busy` puts the spinner before it.
Item {
    id: root
    property string text
    property string detail: ""
    property bool busy: false
    property color tone: Theme.text
    anchors.fill: parent
    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 12
        Spinner { visible: root.busy; running: root.busy; size: 18; y: 1 }
        Column {
            spacing: 6
            width: root.width - (root.busy ? 30 : 0)
            Text { width: parent.width; wrapMode: Text.Wrap; text: root.text; color: root.tone; font.pixelSize: 15; font.family: Theme.fontFamily }
            Text { width: parent.width; wrapMode: Text.Wrap; visible: root.detail !== ""; text: root.detail; color: Theme.textMuted
                   font.pixelSize: Theme.fontSize; lineHeight: 1.35; font.family: Theme.fontFamily }
        }
    }
}
