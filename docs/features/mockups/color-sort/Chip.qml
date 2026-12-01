import QtQuick
import Panbooru

// Static copy of the Posted popover's preset chip.
Rectangle {
    id: root
    property string text
    property bool on: false
    width: label.implicitWidth + 24; height: 28; radius: 14
    color: on ? Theme.popupActive : Theme.buttonBg
    border.width: 1; border.color: on ? Theme.accent : "transparent"
    Text { id: label; anchors.centerIn: parent; text: root.text; color: Theme.text
           font.pixelSize: 12; font.family: Theme.fontFamily }
}
