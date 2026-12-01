import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Export sheet, "Panbooru" format: share an album as a small link/file (default) or as a full
// package with the originals.
Item {
    width: 1440; height: 900
    AlbumBackdrop { }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    Sheet {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -6
        width: 660
        title: "Share “Wallpapers”"
        subtitle: "128 posts"
        buttons: [{ text: "Close" }]
        footerStart: Component {
            Row {
                spacing: 7
                Icon { name: "shield"; size: 14; color: Theme.textFaint; anchors.verticalCenter: parent.verticalCenter }
                Text { text: "Only public post ids and tags. No account, key or file paths."
                       color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
                       anchors.verticalCenter: parent.verticalCenter }
            }
        }

        ColumnLayout {
            width: parent.width
            spacing: 14
            Segmented { Layout.fillWidth: true; current: 3
                items: [ { label: "Files", icon: "image" }, { label: "CBZ", icon: "book-image" },
                         { label: "Web gallery", icon: "panel" }, { label: "Panbooru", icon: "external" } ] }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                ChoiceCard {
                    Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.fillHeight: true
                    on: true; title: "Link"; size: "1 KB"
                    text: "Post ids, order and the cover. Their Panbooru fetches images and tags from Gelbooru."
                }
                ChoiceCard {
                    Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.fillHeight: true
                    title: "Package"; size: "412 MB"
                    text: "Originals and tags in one file. Works offline and keeps posts deleted on Gelbooru."
                }
            }

            // The code
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 58
                radius: Theme.radiusField
                color: Theme.fieldBg
                border.width: 1; border.color: Theme.fieldBorder
                Text {
                    x: 12; y: 10; width: parent.width - 24
                    text: "panbooru://album/1#eJx1kMtOwzAQRX9l5HVBdhInadhVQhUbFrCtWEycSWvVcSLbBQTi37GTSi0VLGzN3Ll3HvOFI06IHfdj7XnCDzq6m6ruqbg6YoBuoUc5CNvR4h4c5vYcmLjhiuE0k1jg9vbGzLy7Abb2Bv0eWTcHXuZOnNDOFhIL2kwakJqgu1BZTNnBGdnRo4j6fm8fk9wWzR"
                    color: Theme.textMuted
                    font.pixelSize: 12; font.family: Qt.platform.os === "osx" ? "Menlo" : "monospace"
                    wrapMode: Text.WrapAnywhere; maximumLineCount: 2; elide: Text.ElideRight
                    lineHeight: 1.2
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                PbButton { text: "Copy link"; variant: "primary" }
                PbButton { text: "Save .panbooru file…" }
                Item { Layout.fillWidth: true }
                Text { text: "The file also carries tags and a cover preview."; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            }
        }
    }
}
