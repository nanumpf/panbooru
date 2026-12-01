import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Export sheet over an album, "Files" format: file-name template with tag-colored tokens and
// a live preview, sidecar choices, ZIP or folder, estimate and destination.
Item {
    width: 1440; height: 900
    AlbumBackdrop { }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    Sheet {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -6
        width: 660
        title: "Export “Wallpapers”"
        subtitle: "128 posts"
        buttons: [{ text: "Cancel" }, { text: "Export", primary: true }]
        footerStart: Component {
            Column {
                spacing: 2
                Text { text: "125 files · about 412 MB"; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily
                       font.features: { "tnum": 1 } }
                Text { text: "3 not downloaded yet are skipped"; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            }
        }

        ColumnLayout {
            width: parent.width
            spacing: 14

            Segmented {
                Layout.fillWidth: true
                current: 0
                items: [ { label: "Files", icon: "image" }, { label: "CBZ", icon: "book-image" },
                         { label: "Web gallery", icon: "panel" }, { label: "Panbooru", icon: "external" } ]
            }
            Text {
                Layout.fillWidth: true
                text: "Originals with names you choose, plus tag files other apps can read."
                color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
                wrapMode: Text.Wrap
            }

            FieldRow {
                label: "File names"
                ColumnLayout {
                    width: parent.width
                    spacing: 8
                    TemplateField {
                        Layout.fillWidth: true
                        focused: true
                        rich: Tok.token("artist", "n=2") + " - " + Tok.token("character", "n=1") + " - " + Tok.token("id") + "." + Tok.token("ext")
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: prev.implicitHeight + 16
                        radius: Theme.radiusField
                        color: "#0cffffff"
                        Column {
                            id: prev
                            x: 12; y: 8; width: parent.width - 24
                            spacing: 5
                            Repeater {
                                model: [
                                    { n: Tok.c(Theme.red, "kantoku+hiten") + " - " + Tok.c(Theme.green, "hatsune miku") + " - 10482231.jpg", s: "2.4 MB" },
                                    { n: Tok.c(Theme.red, "redjuice") + " - " + Tok.c(Theme.green, "saber (fate)") + " - 9921044.png", s: "6.1 MB" },
                                    { n: Tok.c(Theme.red, "kantoku") + " - 10377120.mp4", s: "18.0 MB" }
                                ]
                                RowLayout {
                                    required property var modelData
                                    width: prev.width
                                    Text { Layout.fillWidth: true; text: modelData.n; textFormat: Text.StyledText
                                           color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily; elide: Text.ElideRight }
                                    Text { text: modelData.s; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
                                           font.features: { "tnum": 1 } }
                                }
                            }
                        }
                    }
                    Row {
                        spacing: 6
                        Icon { name: "check"; size: 13; color: Theme.green; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: "All 125 names are unique. Empty tokens drop their separator."
                               color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
                    }
                }
            }

            FieldRow {
                label: "Tag files"
                ColumnLayout {
                    width: parent.width
                    spacing: 0
                    Repeater {
                        model: [ { t: "XMP", h: "digiKam, darktable, Lightroom", on: true },
                                 { t: "JSON", h: "gallery-dl and Danbooru fields, re-importable", on: true },
                                 { t: "Text", h: "One tag per line with namespaces, for Hydrus", on: false } ]
                        RowLayout {
                            required property var modelData
                            spacing: 2
                            PbCheckBox { text: modelData.t; checked: modelData.on; Layout.preferredWidth: 84 }
                            Text { text: modelData.h; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
                        }
                    }
                }
            }

            FieldRow {
                label: "Save as"
                RowLayout {
                    width: parent.width
                    spacing: 8
                    PbComboBox { model: ["Folder", "ZIP file"]; implicitWidth: 130 }
                    Text { Layout.fillWidth: true; text: "Downloads / Wallpapers"; color: Theme.textMuted
                           font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily; elide: Text.ElideMiddle }
                    PbButton { text: "Change…"; variant: "quiet" }
                }
            }
        }
    }
}
