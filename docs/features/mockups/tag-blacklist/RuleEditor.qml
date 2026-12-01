import QtQuick
import QtQuick.Layouts
import Panbooru

// Multi-line plain-text rule editor: one rule per line, tags colored by category (like the search
// field), `-` and `rating:` muted. `lines` is a list of StyledText strings; `counts` optional
// right-aligned hit counts per line ("12 hidden today"); `caretLine` draws the caret at the end.
Rectangle {
    id: root
    property var lines: []
    property var counts: []
    property int caretLine: -1
    property bool focused: false
    Layout.fillWidth: true
    implicitHeight: col.implicitHeight + 20
    radius: Theme.radiusField
    color: Theme.fieldBg
    border.width: 1
    border.color: focused ? Theme.focus : Theme.fieldBorder
    Column {
        id: col
        x: 14; y: 10
        width: parent.width - 28
        Repeater {
            model: root.lines
            Item {
                required property string modelData
                required property int index
                width: col.width; height: 24
                Text {
                    id: t
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData; textFormat: Text.StyledText
                    color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily
                }
                Rectangle { visible: root.caretLine === index; x: t.implicitWidth + 1; anchors.verticalCenter: parent.verticalCenter; width: 1.5; height: 16; color: Theme.text }
                Text {
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    text: root.counts[index] || ""; color: Theme.textFaint; font.pixelSize: 11
                }
            }
        }
    }
}
