import QtQuick
import QtQuick.Layouts
import Panbooru

// A label + hint on the left and a control on the right (SettingsPage's SettingRow look).
Item {
    id: sr
    property string label
    property string hint
    property color hintColor: Theme.textMuted
    property bool indent: false
    default property alias control: holder.data
    implicitHeight: Math.max(44, textCol.implicitHeight + 16)
    Layout.fillWidth: true
    Column {
        id: textCol
        anchors.left: parent.left
        anchors.leftMargin: sr.indent ? 28 : 0
        anchors.right: holder.left
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Text { width: parent.width; text: sr.label; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily; wrapMode: Text.Wrap }
        Text { width: parent.width; visible: sr.hint !== ""; text: sr.hint; color: sr.hintColor; font.pixelSize: 11; font.family: Theme.fontFamily; wrapMode: Text.Wrap; textFormat: Text.StyledText; lineHeight: 1.15 }
    }
    Item {
        id: holder
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: childrenRect.width
        height: childrenRect.height
    }
}
