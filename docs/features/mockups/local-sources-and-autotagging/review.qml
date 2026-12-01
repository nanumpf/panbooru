import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Review: one uncertain SauceNAO match at a time, the local file beside the candidate post.
Frame {
    id: frame
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    sidebar.albums: [
        { label: "art", hue: 0.62 },
        { label: "sketches", hue: 0.08 },
        { label: "wallpapers", hue: 0.35 }
    ]

    component Meta: Text {
        color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
        font.features: { "tnum": 1 }
    }
    component Caption: Text {
        color: "#87909d"; font.pixelSize: 11; font.family: Theme.fontFamily; font.weight: Font.DemiBold
        font.letterSpacing: 0.2
    }
    component TagLine: Text {
        property color c: Theme.blue
        color: c; font.pixelSize: 12; font.family: Theme.fontFamily
    }

    Item {
        anchors.fill: parent

        // Header (same placement as the Settings title)
        RowLayout {
            x: 32; y: 17; width: parent.width - 64; height: 34
            spacing: 12
            Text { text: "Review matches"; color: Theme.text; font.pixelSize: 22; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
            Text { Layout.alignment: Qt.AlignBaseline; text: "2 of 6"; color: Theme.textFaint; font.pixelSize: 13; font.family: Theme.fontFamily; font.features: { "tnum": 1 } }
            Item { Layout.fillWidth: true }
            PbButton { text: "Skip"; variant: "quiet" }
        }

        // Two columns: this file, the candidate
        Row {
            id: pair
            x: 32; y: 82
            spacing: 24
            readonly property real colW: (frame.contentArea.width - 64 - 24) / 2

            // Local file
            Column {
                width: pair.colW
                spacing: 12
                RowLayout {
                    width: parent.width
                    Caption { text: "THIS FILE" }
                    Item { Layout.fillWidth: true }
                    Text { text: " "; font.pixelSize: 12 }
                }
                Rectangle {
                    width: parent.width; height: 520; radius: 14; color: "#0f1217"
                    Tile { anchors.centerIn: parent; height: 488; width: 488 * 0.71; hue: 0.74; seed: 31; light: 0.46; radius: 16 }
                }
                Column {
                    spacing: 4
                    Text { text: "sketches/IMG_0412.png"; color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily }
                    Meta { text: "1,200 × 1,700 · 1.8 MB · added 2 hours ago" }
                }
                Column {
                    spacing: 4
                    Caption { text: "TAGGED ON THIS MAC"; topPadding: 6 }
                    Text {
                        width: pair.colW
                        textFormat: Text.StyledText
                        wrapMode: Text.Wrap
                        lineHeight: 1.3
                        font.pixelSize: 12; font.family: Theme.fontFamily
                        opacity: 0.62
                        text: "<font color='" + Theme.green + "'>original_character</font> &nbsp; "
                              + "<font color='" + Theme.blue + "'>1girl &nbsp; solo &nbsp; long hair &nbsp; white dress &nbsp; outdoors &nbsp; sky &nbsp; smile</font>"
                    }
                }
            }

            // Candidate
            Column {
                width: pair.colW
                spacing: 12
                RowLayout {
                    width: parent.width
                    Caption { text: "GELBOORU #9,812,345" }
                    Item { Layout.fillWidth: true }
                    Text { text: "72% similar"; color: Theme.yellow; font.pixelSize: 12; font.family: Theme.fontFamily; font.features: { "tnum": 1 } }
                }
                Rectangle {
                    width: parent.width; height: 520; radius: 14; color: "#0f1217"
                    Tile { anchors.centerIn: parent; height: 488; width: 488 * 0.707; hue: 0.74; seed: 31; light: 0.5; sat: 0.5; radius: 16 }
                }
                Column {
                    spacing: 4
                    Text { text: "Larger version on Gelbooru"; color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily }
                    Meta { text: "2,480 × 3,508 · 4.1 MB · General · score 41" }
                }
                Column {
                    spacing: 4
                    Caption { text: "TAGS ON GELBOORU"; topPadding: 6 }
                    Text {
                        width: pair.colW
                        textFormat: Text.StyledText
                        wrapMode: Text.Wrap
                        lineHeight: 1.3
                        font.pixelSize: 12; font.family: Theme.fontFamily
                        text: "<font color='" + Theme.red + "'>example_artist</font> &nbsp; "
                              + "<font color='" + Theme.green + "'>original_character</font> &nbsp; "
                              + "<font color='" + Theme.pink + "'>original</font> &nbsp; "
                              + "<font color='" + Theme.blue + "'>1girl &nbsp; solo &nbsp; long hair &nbsp; white dress &nbsp; sundress &nbsp; outdoors &nbsp; cloud &nbsp; sky &nbsp; smile &nbsp; +14</font>"
                    }
                }
            }
        }

        // Actions
        RowLayout {
            anchors.horizontalCenter: parent.horizontalCenter
            y: parent.height - 70
            spacing: 10
            PbButton { text: "Not a match" }
            KeyCaps { shortcut: "Backspace" ; Layout.rightMargin: 18 }
            PbButton { text: "Use this post"; variant: "primary" }
            KeyCaps { shortcut: "Enter" }
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            y: parent.height - 28
            text: "Using the post replaces the tags from this Mac and keeps your file. Not a match keeps the tags from this Mac."
            color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
        }
    }
}
