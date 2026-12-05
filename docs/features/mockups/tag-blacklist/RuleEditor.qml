import QtQuick
import QtQuick.Layouts
import Panbooru

// Multi-line plain-text editor: one tag per line, tags colored by category (like the search field).
// `lines`: [{ t: StyledText, error?: "message", unknown?: bool }]. An error line gets a red
// underline and its message right-aligned; an unknown tag a faint dotted underline and
// "unknown tag". `caretLine` draws the caret at the end of that line.
Rectangle {
    id: root
    property var lines: []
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
                id: line
                required property var modelData
                required property int index
                width: col.width; height: 26
                Text {
                    id: t
                    anchors.verticalCenter: parent.verticalCenter
                    text: line.modelData.t; textFormat: Text.StyledText
                    color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily
                }
                // red underline for a line that is ignored
                Rectangle {
                    visible: !!line.modelData.error
                    x: 0; y: t.y + t.height - 1; width: t.implicitWidth; height: 1.5
                    color: Theme.red
                }
                // faint dotted underline for an unknown tag
                Row {
                    visible: !!line.modelData.unknown
                    x: 0; y: t.y + t.height - 1
                    spacing: 2
                    Repeater {
                        model: Math.floor(t.implicitWidth / 4)
                        Rectangle { width: 2; height: 1; color: Theme.textMuted }
                    }
                }
                Rectangle { visible: root.caretLine === line.index; x: t.implicitWidth + 1; anchors.verticalCenter: parent.verticalCenter; width: 1.5; height: 16; color: Theme.text }
                Text {
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    text: line.modelData.error ? line.modelData.error : line.modelData.unknown ? "unknown tag" : ""
                    color: line.modelData.error ? Theme.red : Theme.textFaint
                    font.pixelSize: 11; font.family: Theme.fontFamily
                }
            }
        }
    }
}
