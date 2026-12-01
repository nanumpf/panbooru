import QtQuick
import Panbooru

// Static copy of the sort popover's RadioButton look.
Item {
    id: root
    property string text
    property bool checked: false
    width: 190; height: 28
    Rectangle {
        x: 4; anchors.verticalCenter: parent.verticalCenter
        width: 18; height: 18; radius: 9
        color: Theme.fieldBg
        border.width: 1
        border.color: root.checked ? Theme.accent : "#46506a"
        Rectangle { anchors.centerIn: parent; visible: root.checked; width: 10; height: 10; radius: 5; color: Theme.accent }
    }
    Text {
        x: 32; anchors.verticalCenter: parent.verticalCenter
        text: root.text; color: Theme.text
        font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
    }
}
