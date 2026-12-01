import QtQuick
import QtQuick.Layouts
import Panbooru

// Close-up of Settings: a new "Slideshow" section after Playback, with the screensaver rows.
// Copies the look of SettingsPage's Section and SettingRow.
Rectangle {
    width: 820; height: 380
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
        Text { text: qsTr("Slideshow"); color: "#e4e8f0"; font.pixelSize: 18; font.weight: Font.Medium; y: 8 }
        Rectangle { y: 44; width: parent.width; height: 1; color: Theme.separator; opacity: 0.6 }
        ColumnLayout {
            y: 58; width: parent.width; spacing: 4
            SettingRow {
                label: qsTr("Interval")
                hint: qsTr("Time per image. Also set from the slideshow bar")
                PbComboBox { model: ["5 s"]; implicitWidth: 140 }
            }
            SettingRow {
                label: qsTr("Play videos to end")
                hint: qsTr("Off shows videos for one interval, muted")
                PbSwitch { checked: true }
            }
            SettingRow {
                label: qsTr("Longest video")
                hint: qsTr("Longer videos move on after this time")
                PbComboBox { model: ["2 min"]; implicitWidth: 140 }
            }
            SettingRow {
                label: qsTr("Screensaver")
                hint: qsTr("After the app is idle in the foreground, play a slideshow full screen. Any key or click ends it")
                PbComboBox { model: [qsTr("After 10 min")]; implicitWidth: 140 }
            }
            SettingRow {
                label: qsTr("Screensaver source")
                hint: qsTr("Shuffled. Saved images only, so it works offline")
                PbComboBox { model: [qsTr("Favorites")]; implicitWidth: 140 }
            }
        }
    }
}
