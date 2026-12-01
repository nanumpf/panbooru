import QtQuick
import QtQuick.Layouts
import Panbooru

// Static copy of components/PbDialog.qml's look (no Popup): title, optional subtitle, body,
// footer with a left status slot and right-aligned buttons.
//   Sheet { title: "..."; buttons: [{text: "Cancel"}, {text: "Export", primary: true}] }
PopupSurface {
    id: root
    property string title
    property string subtitle
    property var buttons: [{ text: "Cancel" }, { text: "OK", primary: true }]
    property Component footerStart: null
    property real pad: 26
    default property alias body: holder.data
    radius: Theme.radiusDialog
    color: Theme.dialogBg
    border.color: Theme.dialogBorder
    shadowStrength: 0.6
    width: 640
    height: col.implicitHeight + pad * 2

    ColumnLayout {
        id: col
        x: root.pad; y: root.pad
        width: root.width - root.pad * 2
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Text {
                text: root.title
                color: "#e4e8f0"
                font.pixelSize: 19; font.weight: Font.Medium; font.family: Theme.fontFamily
            }
            Text {
                visible: root.subtitle !== ""
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignBaseline
                text: root.subtitle
                color: Theme.textFaint
                font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
                elide: Text.ElideRight
            }
            Item { visible: root.subtitle === ""; Layout.fillWidth: true }
        }
        Item {
            id: holder
            Layout.fillWidth: true
            Layout.topMargin: 18
            implicitHeight: childrenRect.height
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 24
            spacing: 8
            Loader { sourceComponent: root.footerStart; Layout.alignment: Qt.AlignVCenter }
            Item { Layout.fillWidth: true }
            Repeater {
                model: root.buttons
                PbButton {
                    required property var modelData
                    text: modelData.text
                    variant: modelData.primary ? "primary" : (modelData.variant || "plain")
                    iconName: modelData.icon || ""
                    enabled: modelData.enabled !== false
                }
            }
        }
    }
}
