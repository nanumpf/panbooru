import QtQuick
import QtQuick.Layouts
import Panbooru

// Format picker: equal segments with icon + label in a field-colored track.
//   Segmented { items: [{label, icon}]; current: 0 }
Rectangle {
    id: root
    property var items: []
    property int current: 0
    implicitHeight: 40
    radius: Theme.radiusField + 2
    color: Theme.fieldBg
    border.width: 1
    border.color: Theme.fieldBorder
    RowLayout {
        anchors.fill: parent
        anchors.margins: 3
        spacing: 3
        Repeater {
            model: root.items
            Rectangle {
                required property var modelData
                required property int index
                readonly property bool on: index === root.current
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: Theme.radiusControl
                color: on ? Theme.popupActive : "transparent"
                Row {
                    anchors.centerIn: parent
                    spacing: 8
                    Icon { name: modelData.icon; size: 15; color: on ? Theme.text : Theme.textMuted
                           anchors.verticalCenter: parent.verticalCenter }
                    Text { text: modelData.label; color: on ? Theme.text : Theme.textMuted
                           font.pixelSize: Theme.fontSize; font.weight: on ? Font.Medium : Font.Normal
                           font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                }
            }
        }
    }
}
