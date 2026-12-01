import QtQuick
import QtQuick.Layouts
import Panbooru

// Label + hint on the left, control on the right (SettingsPage's SettingRow).
Item {
    id: sr
    property string label
    property string hint
    default property alias control: holder.data
    Layout.fillWidth: true
    implicitHeight: Math.max(44, textCol.implicitHeight + 16)
    Column {
        id: textCol
        anchors.left: parent.left; anchors.right: holder.left; anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Text { width: parent.width; text: sr.label; color: Theme.text; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
        Text { width: parent.width; visible: sr.hint !== ""; text: sr.hint; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
    }
    Item { id: holder; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; width: childrenRect.width; height: childrenRect.height }
}
