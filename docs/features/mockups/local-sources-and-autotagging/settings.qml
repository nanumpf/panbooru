import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Settings: "Gelbooru connection" becomes "Sources" (boorus and local folders); a new
// "Auto-tagging" section holds SauceNAO and the tagger on this Mac.
Frame {
    id: frame
    sidebar.page: "settings"
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]

    component Heading: Text {
        color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium; font.family: Theme.fontFamily
        Layout.topMargin: 14
    }
    component SectionTitle: ColumnLayout {
        property string title
        Layout.fillWidth: true
        spacing: 0
        Text { text: parent.title; color: "#e4e8f0"; font.pixelSize: 18; font.weight: Font.Medium; font.family: Theme.fontFamily; Layout.topMargin: 8 }
        Rectangle { Layout.fillWidth: true; Layout.topMargin: 14; Layout.bottomMargin: 6; height: 1; color: Theme.separator; opacity: 0.6 }
    }
    component Muted: Text {
        color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily; font.features: { "tnum": 1 }
    }
    component Pct: PbTextField { implicitWidth: 64; horizontalAlignment: TextInput.AlignRight; font.features: { "tnum": 1 } }

    Item {
        anchors.fill: parent

        // Header
        Text { x: 32; y: 20; text: "Settings"; color: Theme.text; font.pixelSize: 22; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        PbTextField { x: parent.width - 32 - 260; y: 16; width: 260; leadingIcon: "search"; placeholderText: "Search settings" }

        // Sticky nav
        Item {
            x: 24; y: 68; width: 180; height: 400
            Rectangle { y: 8 * 32; width: parent.width; height: 32; radius: 8; color: "#252a35" }
            Column {
                Repeater {
                    model: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Workspaces", "Backup", "Keyboard shortcuts", "Sources", "Auto-tagging"]
                    Item {
                        required property string modelData
                        required property int index
                        width: 180; height: 32
                        Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData
                               color: parent.index === 8 ? "#f1f1f7" : "#a5a9b4"; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                    }
                }
            }
        }

        // Content (scrolled to Sources)
        ColumnLayout {
            x: 24 + 180 + 28; y: 68
            width: Math.min(parent.width - x - 24, 720)
            spacing: 4

            SectionTitle { title: "Sources" }

            OptionRow {
                label: "Gelbooru"
                hint: "<font color='" + Theme.green + "'>Credentials saved</font> · user ID and API key in the keychain"
                PbButton { text: "Replace…" }
            }
            OptionRow {
                label: "Danbooru"
                hint: "Optional key: without one, searches are limited to 2 tags"
                RowLayout { spacing: 12; PbButton { text: "Add key…"; variant: "quiet" }
                    Toggle { checked: true } }
            }
            OptionRow {
                label: "e621"
                hint: "Needs your e621 username and key; explicit files are hidden without them"
                RowLayout { spacing: 12; PbButton { text: "Add key…"; variant: "quiet" }
                    Toggle { checked: false } }
            }

            Heading { text: "Local folders" }
            Repeater {
                model: [
                    { p: "~/Pictures/art", d: "1,109 items · watching · copied into the library" },
                    { p: "/Volumes/Archive/scans", d: "4,862 items · <font color='" + Theme.yellow + "'>Disk not connected</font> · files stay in the folder" }
                ]
                OptionRow {
                    required property var modelData
                    label: modelData.p
                    hint: modelData.d
                    RowLayout { spacing: 6; PbButton { text: "Rescan"; variant: "quiet" }
                    PbButton { text: "Remove"; variant: "quiet" } }
                }
            }
            RowLayout { Layout.topMargin: 4; PbButton { text: "Add folder…" } }

            Item { Layout.preferredHeight: 22 }
            SectionTitle { title: "Auto-tagging" }

            OptionRow {
                label: "SauceNAO API key"
                hint: "<font color='" + Theme.green + "'>Key saved</font> · 61 of 100 lookups left today"
                RowLayout { spacing: 6
                    PbTextField { implicitWidth: 220; placeholderText: "Enter to replace"; echoMode: TextInput.Password }
                    PbButton { text: "Validate"; variant: "primary"; enabled: false } }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 6
                spacing: 8
                Icon { name: "shield"; size: 14; color: Theme.textFaint; Layout.alignment: Qt.AlignTop; Layout.topMargin: 1 }
                Text {
                    Layout.fillWidth: true
                    text: "SauceNAO is a third-party service. Panbooru sends it a 512 px copy of a file only when Gelbooru does not know the file's hash, and only for folders you add with Auto-tag on."
                    color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily; wrapMode: Text.Wrap; lineHeight: 1.15
                }
            }
            OptionRow {
                label: "Link matches from"
                hint: "Lower matches wait in Review matches; below 60% they are ignored"
                Pct { text: "90%" }
            }
            OptionRow {
                label: "Tagger on this Mac"
                hint: "WD ViT tagger v3 · 379 MB · Apache-2.0 · 10,861 Danbooru tags"
                RowLayout { spacing: 10
                    ColumnLayout { spacing: 4
                        PbProgressBar { implicitWidth: 120; value: 0.64 }
                        Muted { text: "243 of 379 MB"; Layout.alignment: Qt.AlignRight } }
                    PbButton { text: "Cancel"; variant: "quiet" } }
            }
            OptionRow {
                label: "Suggest tags from"
                hint: "Confidence for general tags; characters need 85%"
                Pct { text: "35%" }
            }
            OptionRow {
                label: "Tag while waiting for SauceNAO"
                hint: "Suggestions appear right away and are replaced if SauceNAO finds the post"
                Toggle { checked: true }
            }
        }
    }
}
