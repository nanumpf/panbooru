import QtQuick
import QtQuick.Layouts
import Panbooru

// Variant of viewer/DetailsPanel.qml with the metadata row of the metadata-refresh proposal.
//   deleted:    the "Original post" field reads "Deleted on Gelbooru" instead of the link
//   checked:    muted status line ("Checked 3 days ago")
//   change:     optional change summary shown as a link ("4 tags added, 1 removed")
//   held:       optional held-change line in yellow ("Rating change waiting")
//   busy:       spinner in place of the refresh button
ViewerGlass {
    id: root
    property bool deleted: false
    property string checked: "Checked 3 days ago"
    property string change: ""
    property string held: ""
    property bool busy: false
    property bool changeOpen: false
    property var fields: [
        { k: "Resolution", v: "2480 × 3508" },
        { k: "File size", v: "4.2 MB" },
        { k: "Rating", v: "General" },
        { k: "Score", v: "182" },
        { k: "Posted", v: "14/03/2025" }
    ]
    radius: 14
    implicitHeight: col.implicitHeight + 36

    ColumnLayout {
        id: col
        x: 18; y: 18
        width: parent.width - 36
        spacing: 15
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
                    Text { text: modelData.v; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
                }
            }
            Column {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 3
                Text { text: "Original post"; color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
                Text {
                    text: root.deleted ? "Deleted on Gelbooru" : "Gelbooru"
                    color: root.deleted ? Theme.red : "#abbfdc"
                    font.pixelSize: 12; font.family: Theme.fontFamily
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: "#1fffffff" }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: -5
            Layout.bottomMargin: -6
            spacing: 6
            Column {
                Layout.fillWidth: true
                spacing: 3
                Text { text: "Metadata"; color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
                Text { text: root.checked; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
                Row {
                    visible: root.change !== ""
                    spacing: 5
                    Text {
                        text: root.change
                        color: "#abbfdc"
                        font.pixelSize: 12; font.family: Theme.fontFamily
                        font.underline: root.changeOpen
                    }
                }
                Text {
                    visible: root.held !== ""
                    text: root.held
                    color: Theme.yellow
                    font.pixelSize: 12; font.family: Theme.fontFamily
                }
            }
            Item {
                Layout.alignment: Qt.AlignTop
                implicitWidth: 30; implicitHeight: 30
                IconButton {
                    visible: !root.busy
                    anchors.fill: parent
                    iconName: "retry"; label: "Refresh metadata"; iconSize: 16
                    iconColor: "#c6cdd8"
                }
                Spinner { visible: root.busy; anchors.centerIn: parent; size: 16 }
            }
        }
    }
}
