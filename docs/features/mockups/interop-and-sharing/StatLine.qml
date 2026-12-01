import QtQuick
import QtQuick.Layouts
import Panbooru

RowLayout {
    property string icon
    property color iconColor: Theme.textMuted
    property string text
    property string tail
    spacing: 9
    Icon { name: parent.icon; size: 15; color: parent.iconColor; Layout.alignment: Qt.AlignVCenter }
    Text { text: parent.text; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
           font.features: { "tnum": 1 } }
    Text { visible: parent.tail !== ""; text: parent.tail; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
}
