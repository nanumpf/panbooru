import QtQuick
import Panbooru

// PbButton with a faint right-aligned count ("12 tags"), as in Settings > Blacklist.
PbButton {
    id: root
    property string count
    Text {
        anchors.right: parent.right; anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        text: root.count; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
    }
}
