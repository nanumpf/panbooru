import QtQuick
import QtQuick.Layouts
import Panbooru

// The file-name template: a text field whose tokens are colored by tag category (braces faint),
// with a token menu button at the end. `rich` is StyledText.
Rectangle {
    id: root
    property string rich: ""
    property bool focused: false
    implicitHeight: 36
    radius: Theme.radiusField
    color: Theme.fieldBg
    border.width: 1
    border.color: focused ? Theme.focus : Theme.fieldBorder
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12; anchors.rightMargin: 3
        spacing: 4
        Text {
            Layout.fillWidth: true
            text: root.rich
            textFormat: Text.StyledText
            color: Theme.text
            font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
            elide: Text.ElideRight
            Rectangle { visible: root.focused; x: parent.contentWidth + 1; y: 2; width: 1.5; height: parent.height - 4; color: Theme.text }
        }
        IconButton { iconName: "plus"; label: "Insert token"; iconSize: 15; implicitWidth: 30; implicitHeight: 30
                     iconColor: Theme.textMuted }
    }
}
