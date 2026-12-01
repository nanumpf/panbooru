import QtQuick
import QtQuick.Layouts
import Panbooru

// Static copy of components/PbDialog.qml's look: title, body, right-aligned buttons.
Rectangle {
    id: root
    property string title
    property string confirmText: "OK"
    property string cancelText: "Cancel"
    property bool confirmEnabled: true
    property real dialogWidth: 520
    default property alias body: holder.data
    property Component leftAction: null
    width: dialogWidth
    height: col.implicitHeight + 52
    radius: Theme.radiusDialog
    color: Theme.dialogBg
    border.width: 1
    border.color: Theme.dialogBorder
    ColumnLayout {
        id: col
        x: 26; y: 26
        width: parent.width - 52
        spacing: 0
        Text {
            Layout.fillWidth: true
            text: root.title
            color: "#e4e8f0"
            font.pixelSize: 19; font.weight: Font.Medium; font.family: Theme.fontFamily
        }
        Item {
            id: holder
            Layout.fillWidth: true
            Layout.topMargin: 16
            implicitHeight: childrenRect.height
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 24
            spacing: 8
            Loader { sourceComponent: root.leftAction }
            Item { Layout.fillWidth: true }
            PbButton { text: root.cancelText }
            PbButton { text: root.confirmText; variant: "primary"; enabled: root.confirmEnabled }
        }
    }
}
