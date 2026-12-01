import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Adding a local folder: the dialog after the folder was picked and scanned.
AppFrame {
    id: frame
    sidebar.page: "albums"
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    ExploreView { tileSeed: 5 }

    Rectangle { parent: frame; anchors.fill: parent; color: Theme.scrim }

    DialogMock {
        parent: frame
        anchors.centerIn: parent
        anchors.horizontalCenterOffset: 0
        dialogWidth: 540
        title: "Add a folder"
        confirmText: "Add 1,109 files"

        ColumnLayout {
            width: parent.width
            spacing: 0

            // Folder and scan result
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: scanCol.implicitHeight + 24
                radius: 11
                color: "#10141d"
                border.width: 1; border.color: "#2b3341"
                ColumnLayout {
                    id: scanCol
                    x: 14; y: 12
                    width: parent.width - 28
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Icon { name: "book-image"; size: 16; color: Theme.textMuted }
                        Text { Layout.fillWidth: true; text: "~/Pictures/art"; color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily; font.weight: Font.Medium; elide: Text.ElideMiddle }
                        PbButton { text: "Change…"; variant: "quiet"; implicitHeight: 26; leftPadding: 10; rightPadding: 10; font.pixelSize: 12 }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "1,321 images and videos in 6 folders · 3.4 GB"
                        color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
                        font.features: { "tnum": 1 }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "212 are already in your library and are skipped"
                        color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
                        font.features: { "tnum": 1 }
                    }
                }
            }

            OptionRow {
                Layout.topMargin: 10
                label: "Copy into the library"
                hint: "Same disk: copies are clones and take no extra space. Off: files stay in the folder and Panbooru reads them there."
                Toggle { checked: true }
            }
            OptionRow {
                label: "Watch for new files"
                hint: "New files in this folder are added as they appear. Deleting a file here never removes it from Panbooru."
                Toggle { checked: true }
            }
            OptionRow {
                label: "Albums"
                hint: "art 412 · sketches 128 · wallpapers 744 · 3 more"
                PbComboBox { model: ["One per subfolder", "One for the folder", "None"]; implicitWidth: 176 }
            }
            OptionRow {
                label: "Read gallery-dl metadata"
                hint: "34 files have a .json beside them. Their tags and source are used, and they skip auto-tagging."
                Toggle { checked: true }
            }

            Rectangle { Layout.fillWidth: true; Layout.topMargin: 6; Layout.bottomMargin: 4; height: 1; color: Theme.separator; opacity: 0.6 }

            OptionRow {
                label: "Auto-tag"
                hint: "Gelbooru by file hash, then SauceNAO, then the tagger on this Mac."
                Toggle { checked: true }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 2
                spacing: 8
                Icon { name: "shield"; size: 14; color: Theme.textFaint; Layout.alignment: Qt.AlignTop; Layout.topMargin: 1 }
                Text {
                    Layout.fillWidth: true
                    text: "SauceNAO receives a 512 px copy of each file Gelbooru does not know. Nothing else leaves this Mac."
                    color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
                    wrapMode: Text.Wrap; lineHeight: 1.15
                }
            }
        }
    }
}
