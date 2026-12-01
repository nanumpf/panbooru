import QtQuick
import QtQuick.Layouts
import Panbooru

// viewer/DetailsPanel.qml with a provenance line on top and the local file in place of the
// original-post link when the item has no source post.
ViewerGlass {
    id: root
    property string provenance: "Tagged on this Mac"
    property string provenanceDetail: "WD tagger v3 · 2 hours ago"
    property color provenanceColor: Theme.textMuted
    property string provenanceIcon: "target"
    property string actionText: ""
    property var fields: []
    radius: 14
    implicitHeight: col.implicitHeight + 36
    ColumnLayout {
        id: col
        x: 18; y: 16
        width: parent.width - 36
        spacing: 14
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Icon { name: root.provenanceIcon; size: 14; color: root.provenanceColor; Layout.alignment: Qt.AlignTop; Layout.topMargin: 2 }
            Column {
                Layout.fillWidth: true
                spacing: 2
                Text { text: root.provenance; color: Theme.text; font.pixelSize: 12; font.weight: Font.Medium; font.family: Theme.fontFamily }
                Text { text: root.provenanceDetail; color: "#87909d"; font.pixelSize: 11; font.family: Theme.fontFamily; font.features: { "tnum": 1 } }
            }
            Text {
                visible: root.actionText !== ""
                Layout.alignment: Qt.AlignTop
                text: root.actionText
                color: "#abbfdc"; font.pixelSize: 11; font.family: Theme.fontFamily
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: "#14ffffff" }
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 12
            rowSpacing: 15
            Repeater {
                model: root.fields
                delegate: Column {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    spacing: 3
                    Text { text: modelData.k; color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
                    Text { text: modelData.v; color: modelData.link ? "#abbfdc" : Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily; elide: Text.ElideMiddle; width: parent.width }
                }
            }
        }
    }
}
