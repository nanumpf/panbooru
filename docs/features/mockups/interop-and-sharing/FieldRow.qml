import QtQuick
import QtQuick.Layouts
import Panbooru

// Label column (fixed width) + control column, like a compact settings row inside a dialog.
RowLayout {
    id: root
    property string label
    property string hint
    property real labelWidth: 112
    default property alias control: slot.data
    spacing: 14
    Layout.fillWidth: true
    ColumnLayout {
        Layout.preferredWidth: root.labelWidth
        Layout.alignment: Qt.AlignTop
        Layout.topMargin: 8
        spacing: 2
        Text { text: root.label; color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
    }
    Item {
        id: slot
        Layout.fillWidth: true
        implicitHeight: childrenRect.height
    }
}
