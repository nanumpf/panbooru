import QtQuick
import QtQuick.Layouts
import Panbooru

// Close-up: the Export sheet's CBZ and Web gallery bodies side by side.
Rectangle {
    width: 1440; height: 420
    color: Theme.background

    component Est: Column {
        property string a
        property string b
        spacing: 2
        Text { text: parent.a; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
        Text { text: parent.b; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
    }

    Sheet {
        x: 40; y: 40; width: 660
        title: "Export “Sketches”"; subtitle: "64 posts"
        buttons: [{ text: "Cancel" }, { text: "Export", primary: true }]
        footerStart: Component { Est { a: "1 file · about 96 MB"; b: "Sketches.cbz in Downloads" } }
        ColumnLayout {
            width: parent.width
            spacing: 14
            Segmented { Layout.fillWidth: true; current: 1
                items: [ { label: "Files", icon: "image" }, { label: "CBZ", icon: "book-image" },
                         { label: "Web gallery", icon: "panel" }, { label: "Panbooru", icon: "external" } ] }
            Text { text: "A comic archive for Komga, Kavita, Mihon or YACReader. Album order, cover first."
                   color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            FieldRow {
                label: "Videos"
                RowLayout { width: parent.width; spacing: 10
                    PbComboBox { model: ["Use a still frame", "Leave out"]; implicitWidth: 170 }
                    Text { text: "4 videos"; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily } Item { Layout.fillWidth: true } }
            }
            FieldRow {
                label: "Metadata"
                ColumnLayout { width: parent.width; spacing: 0
                    OptionLine { text: "ComicInfo.xml"; hint: "Title, artists, characters, age rating"; boxWidth: 130 }
                    OptionLine { text: "Panbooru data"; hint: "All tags and ids, so it imports back"; boxWidth: 130 } }
            }
        }
    }

    Sheet {
        x: 740; y: 40; width: 660
        title: "Export “Sketches”"; subtitle: "64 posts"
        buttons: [{ text: "Cancel" }, { text: "Export", primary: true }]
        footerStart: Component { Est { a: "64 pages · about 38 MB"; b: "Opens offline in any browser" } }
        ColumnLayout {
            width: parent.width
            spacing: 14
            Segmented { Layout.fillWidth: true; current: 2
                items: [ { label: "Files", icon: "image" }, { label: "CBZ", icon: "book-image" },
                         { label: "Web gallery", icon: "panel" }, { label: "Panbooru", icon: "external" } ] }
            Text { text: "A folder with index.html, a grid, a viewer and tag filters. Nothing loads from the internet."
                   color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            FieldRow {
                label: "Images"
                PbComboBox { model: ["Large, 2048 px", "Originals"]; implicitWidth: 170 }
            }
            FieldRow {
                label: "Show"
                ColumnLayout { width: parent.width; spacing: 0
                    OptionLine { text: "Tags"; hint: "Click a tag to filter the grid"; boxWidth: 130 }
                    OptionLine { text: "Post links"; hint: "Gelbooru post page per image"; checked: false; boxWidth: 130 } }
            }
        }
    }
}
