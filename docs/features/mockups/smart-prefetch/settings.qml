import QtQuick
import QtQuick.Layouts
import Panbooru

// Close-up of Settings, Viewer section: "Image quality" replaces "Viewer image size" and
// "Image preload count". The list is shown open beside its box.
// Copies the look of SettingsPage's Section and SettingRow.
Rectangle {
    width: 860; height: 360
    color: Theme.background

    component SettingRow: Item {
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
        Item {
            id: holder
            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
            width: childrenRect.width; height: childrenRect.height
        }
    }

    Item {
        x: 40; y: 24
        width: parent.width - 80
        Text { text: qsTr("Viewer"); color: "#e4e8f0"; font.pixelSize: 18; font.weight: Font.Medium; y: 8 }
        Rectangle { y: 44; width: parent.width; height: 1; color: Theme.separator; opacity: 0.6 }
        ColumnLayout {
            y: 58; width: parent.width; spacing: 4
            SettingRow {
                label: qsTr("Enlarge from width")
                hint: qsTr("Source pixels. Width or height can qualify the image")
                PbTextField { text: "1920"; implicitWidth: 140 }
            }
            SettingRow {
                label: qsTr("Image quality")
                hint: qsTr("Balanced shows a sample when the original would be slow, then sharpens")
                PbComboBox { model: [qsTr("Balanced")]; implicitWidth: 160 }
            }
            SettingRow {
                label: qsTr("Next after add")
                hint: qsTr("In the viewer, a quick add to the target album advances to the next image")
                PbSwitch { checked: true }
            }
        }
    }

    // The open list of the quality box, as a popup next to it.
    PopupSurface {
        x: parent.width - 40 - 260; y: 24 + 58 + 44 + 4 + 46
        width: 260; height: popCol.implicitHeight + 12
        Column {
            id: popCol
            x: 6; y: 6; width: parent.width - 12
            Repeater {
                model: [
                    { t: qsTr("Prefer speed"), h: qsTr("Samples; originals only when zooming") },
                    { t: qsTr("Balanced"), h: qsTr("Original when it arrives in time") },
                    { t: qsTr("Prefer quality"), h: qsTr("Always the original; waits for it") }
                ]
                Rectangle {
                    required property var modelData
                    required property int index
                    width: popCol.width; height: 46; radius: Theme.radiusMenuItem
                    color: index === 1 ? Theme.popupActive : "transparent"
                    Column {
                        x: 10; anchors.verticalCenter: parent.verticalCenter; spacing: 2
                        Text { text: modelData.t; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        Text { text: modelData.h; color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily }
                    }
                }
            }
        }
    }
}
