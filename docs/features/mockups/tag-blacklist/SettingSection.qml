import QtQuick
import QtQuick.Layouts
import Panbooru

// Section of the settings page: title, hairline, body column (same metrics as SettingsPage).
Item {
    id: sec
    property string title
    default property alias body: bodyCol.data
    width: parent ? parent.width : 720
    implicitHeight: bodyCol.implicitHeight + 70
    height: implicitHeight
    Text { text: sec.title; color: "#e4e8f0"; font.pixelSize: 18; font.weight: Font.Medium; y: 8 }
    Rectangle { y: 44; width: parent.width; height: 1; color: Theme.separator; opacity: 0.6 }
    ColumnLayout { id: bodyCol; y: 58; width: parent.width; spacing: 4 }
}
