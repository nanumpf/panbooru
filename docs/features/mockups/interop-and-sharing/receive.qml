import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Opening a .panbooru file or a panbooru:// link: preview sheet over the current view.
Item {
    width: 1440; height: 900
    AppFrame {
        ExploreView { search.richQuery: "<font color='#eb8492'>kantoku</font>"; tileSeed: 9 }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    Sheet {
        anchors.centerIn: parent
        width: 600
        title: "Shared album"
        subtitle: "Wallpapers.panbooru"
        buttons: [{ text: "Cancel" }, { text: "Add album", primary: true }]
        footerStart: Component {
            Text { text: "Downloads run in the background."; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
        }

        ColumnLayout {
            width: parent.width
            spacing: 20
            RowLayout {
                Layout.fillWidth: true
                spacing: 26
                Fan { Layout.alignment: Qt.AlignTop; sheetWidth: 132; sheetHeight: 150; hovered: false; hues: [0.58, 0.62, 0.52, 0.66] }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 4
                    spacing: 6
                    Text { text: "Wallpapers"; color: Theme.text; font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily }
                    Text {
                        Layout.fillWidth: true
                        textFormat: Text.StyledText
                        wrapMode: Text.Wrap
                        font.pixelSize: 12; font.family: Theme.fontFamily
                        color: Theme.textFaint
                        text: "<font color='#eb8492'>kantoku</font>, <font color='#eb8492'>hiten</font>, <font color='#eb8492'>redjuice</font> · "
                              + "<font color='#99c8a3'>hatsune miku</font> · <font color='#dcb0cf'>vocaloid</font>"
                    }
                    Item { implicitHeight: 6 }
                    StatLine { icon: "image"; text: "128 posts"; tail: "in the sender's order, with their cover" }
                    StatLine { icon: "check"; iconColor: Theme.green; text: "41 already in your library" }
                    StatLine { icon: "download"; text: "87 to download from Gelbooru"; tail: "about 260 MB" }
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.separator }
            FieldRow {
                label: "Add to"
                labelWidth: 70
                RowLayout {
                    width: parent.width
                    spacing: 8
                    PbComboBox { model: ["New album"]; implicitWidth: 140 }
                    PbTextField { Layout.fillWidth: true; text: "Wallpapers (2)" }
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.topMargin: -12
                Layout.leftMargin: 84
                text: "“Wallpapers” already exists. Choose it in the list to merge into it."
                color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily; wrapMode: Text.Wrap
            }
        }
    }
}
