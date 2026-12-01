import QtQuick
import QtQuick.Layouts
import Panbooru

// Close-up: the Import sheet with the Panbooru source (paste a link or drop a file) and with an
// Eagle library (folders become albums).
Rectangle {
    width: 1440; height: 440
    color: Theme.background

    Sheet {
        x: 30; y: 30; width: 676
        title: "Import"
        buttons: [{ text: "Cancel" }, { text: "Continue", primary: true }]
        RowLayout {
            width: parent.width
            spacing: 20
            SourceList { current: 0; width: 180; Layout.alignment: Qt.AlignTop }
            Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }
            ColumnLayout {
                Layout.fillWidth: true; Layout.alignment: Qt.AlignTop
                spacing: 10
                Text { text: "Paste a link"; color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                PbTextField { Layout.fillWidth: true; text: "panbooru://album/1#eJx1kMtOwzAQRX9l5HVBdhInadhVQh"; focus: true }
                Row { spacing: 6
                    Icon { name: "check"; size: 13; color: Theme.green; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: "Album link · 128 posts"; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily } }
                Rectangle {
                    Layout.fillWidth: true; Layout.topMargin: 6
                    implicitHeight: 112
                    radius: 12
                    color: "transparent"
                    border.width: 1; border.color: Theme.fieldBorder
                    Column {
                        anchors.centerIn: parent
                        spacing: 8
                        Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "download"; size: 20; color: Theme.textFaint }
                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: "Drop a .panbooru file or package here"
                               color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily }
                        PbButton { anchors.horizontalCenter: parent.horizontalCenter; text: "Choose file…"; variant: "quiet"; implicitHeight: 28 }
                    }
                }
            }
        }
    }

    Sheet {
        x: 734; y: 30; width: 676
        title: "Import"
        buttons: [{ text: "Cancel" }, { text: "Import 1,595", primary: true }]
        footerStart: Component {
            Text { text: "1,595 files · 3 albums"; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
        }
        RowLayout {
            width: parent.width
            spacing: 20
            SourceList { current: 2; width: 180; Layout.alignment: Qt.AlignTop }
            Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }
            ColumnLayout {
                Layout.fillWidth: true; Layout.alignment: Qt.AlignTop
                spacing: 10
                RowLayout { Layout.fillWidth: true; spacing: 8
                    Text { Layout.fillWidth: true; text: "~/Pictures/Refs.library"; color: Theme.text; elide: Text.ElideMiddle
                           font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                    PbButton { text: "Change…"; variant: "quiet"; implicitHeight: 28 } }
                Text { text: "Folders become albums"; color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                Column {
                    Layout.fillWidth: true
                    spacing: 0
                    Repeater {
                        model: [ { n: "Backgrounds", c: "812", on: true }, { n: "Characters / Miku", c: "406", on: true },
                                 { n: "Characters / Other", c: "377", on: true }, { n: "Poses", c: "290", on: false } ]
                        RowLayout {
                            required property var modelData
                            width: parent.width
                            PbCheckBox { text: modelData.n; checked: modelData.on }
                            Item { Layout.fillWidth: true }
                            Text { text: modelData.c; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily; font.features: { "tnum": 1 } }
                        }
                    }
                }
                Text { Layout.fillWidth: true; wrapMode: Text.Wrap; lineHeight: 1.15
                       text: "Eagle tags have no categories: they come in as General unless a Gelbooru post is found by md5. Stars and annotations are not imported."
                       color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            }
        }
    }
}
