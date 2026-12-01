import QtQuick
import QtQuick.Layouts
import Panbooru

// One namespace → category mapping line.
RowLayout {
    id: root
    property string from
    property string to
    property color color: Theme.text
    property string count
    property bool editable: false
    spacing: 10
    implicitHeight: 30
    Text { Layout.preferredWidth: 120; text: root.from; color: Theme.textMuted; font.pixelSize: Theme.fontSize
           font.family: Theme.fontFamily }
    Icon { name: "right"; size: 13; color: Theme.textFaint; Layout.alignment: Qt.AlignVCenter }
    Item {
        Layout.fillWidth: true; implicitHeight: 30
        Row {
            visible: !root.editable
            anchors.verticalCenter: parent.verticalCenter
            spacing: 7
            Rectangle { width: 7; height: 7; radius: 3.5; color: root.color; anchors.verticalCenter: parent.verticalCenter }
            Text { text: root.to; color: root.color; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
        }
        PbComboBox { visible: root.editable; model: [root.to]; implicitWidth: 150; implicitHeight: 30; anchors.verticalCenter: parent.verticalCenter }
    }
    Text { text: root.count; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily; font.features: { "tnum": 1 } }
}
