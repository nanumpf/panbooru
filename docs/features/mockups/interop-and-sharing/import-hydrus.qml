import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Import sheet: Hydrus via the Client API. Connection, a Hydrus search, the namespace → category
// mapping preview and the destination.
Item {
    width: 1440; height: 900
    AppFrame {
        sidebar.page: "albums"
        sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red },
                         { label: "hatsune_miku", icon: "character", color: Theme.green },
                         { label: "scenery sky", icon: "search" } ]
        ColumnLayout {
            anchors.fill: parent; anchors.leftMargin: 26; anchors.rightMargin: 26; anchors.topMargin: 20
            spacing: 14
            Text { text: "Albums"; color: Theme.text; font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily }
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 38; spacing: 8
                PbTextField { Layout.fillWidth: true; Layout.maximumWidth: 460; implicitHeight: 38; placeholderText: "Search albums…"; leadingIcon: "search" }
                IconButton { iconName: "sort"; label: "Sort albums" }
                Item { Layout.fillWidth: true }
                PbButton { text: "Import…"; variant: "quiet"; iconName: "download" }
                PbButton { text: "Create album"; iconName: "plus" }
            }
            Row {
                Repeater {
                    model: [ { t: "Wallpapers", s: "128 items", h: [0.58, 0.08, 0.9, 0.35] },
                             { t: "Sketches", s: "64 items", h: [0.08, 0.12, 0.02, 0.15] } ]
                    Item {
                        required property var modelData
                        width: 194; height: 286
                        Fan { anchors.horizontalCenter: parent.horizontalCenter; y: 23; hues: modelData.h }
                        Column { y: 215; width: parent.width; spacing: 4
                            Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.t; color: Theme.text; font.pixelSize: 14; font.weight: Font.Medium }
                            Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.s; color: Theme.textFaint; font.pixelSize: 11 } }
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    Sheet {
        anchors.centerIn: parent
        width: 860
        title: "Import"
        buttons: [{ text: "Cancel" }, { text: "Import 1,284", primary: true }]
        footerStart: Component {
            Column {
                spacing: 2
                Text { text: "1,284 files · about 3.1 GB"; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
                Text { text: "212 already stored are linked, not copied"; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            }
        }

        RowLayout {
            width: parent.width
            spacing: 22
            SourceList { current: 1; Layout.alignment: Qt.AlignTop }
            Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                spacing: 12

                FieldRow {
                    label: "Client API"; labelWidth: 84
                    RowLayout { width: parent.width; spacing: 8
                        PbTextField { Layout.preferredWidth: 150; text: "127.0.0.1:45869" }
                        PbTextField { Layout.fillWidth: true; text: "••••••••••••••••"; echoMode: TextInput.Normal }
                        Row { spacing: 6; Layout.leftMargin: 4; Layout.rightMargin: 4
                            Icon { name: "check"; size: 14; color: Theme.green; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: "Connected"; color: Theme.green; font.pixelSize: 12; font.family: Theme.fontFamily } } }
                }
                Text { Layout.leftMargin: 98; Layout.topMargin: -6; text: "The access key is kept in the keychain. Panbooru only reads."
                       color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }

                FieldRow {
                    label: "Files"; labelWidth: 84
                    RowLayout { width: parent.width; spacing: 8
                        PbTextField { Layout.fillWidth: true; text: "system:archive  creator:kantoku"; leadingIcon: "search" }
                        Text { text: "1,284 files"; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily } }
                }

                FieldRow {
                    label: "Tags"; labelWidth: 84
                    ColumnLayout {
                        width: parent.width
                        spacing: 0
                        MapRow { Layout.fillWidth: true; from: "creator:"; to: "Artist"; color: Theme.red; count: "38 tags" }
                        MapRow { Layout.fillWidth: true; from: "character:"; to: "Character"; color: Theme.green; count: "112 tags" }
                        MapRow { Layout.fillWidth: true; from: "series:"; to: "Copyright"; color: Theme.pink; count: "41 tags" }
                        MapRow { Layout.fillWidth: true; from: "meta:"; to: "Metadata"; color: Theme.yellow; count: "19 tags" }
                        MapRow { Layout.fillWidth: true; from: "no namespace"; to: "General"; color: Theme.blue; count: "1,906 tags" }
                        MapRow { Layout.fillWidth: true; from: "rating:"; to: "Post rating"; color: Theme.textMuted; count: "4 values" }
                        MapRow { Layout.fillWidth: true; from: "person:"; to: "General"; editable: true; count: "7 tags" }
                    }
                }

                FieldRow {
                    label: "Add to"; labelWidth: 84
                    RowLayout { width: parent.width; spacing: 8
                        PbComboBox { model: ["New album"]; implicitWidth: 140 }
                        PbTextField { Layout.fillWidth: true; text: "From Hydrus" } }
                }
                OptionLine { Layout.leftMargin: 94; text: "Find Gelbooru posts by md5"; hint: "Links files to their posts and real tag categories" }
            }
        }
    }
}
