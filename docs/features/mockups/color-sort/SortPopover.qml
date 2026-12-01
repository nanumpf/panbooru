import QtQuick
import QtQuick.Layouts
import Panbooru

// The sort popover with the proposed Color section. Explore: the Gelbooru sorts stay radios and
// color arrangement is a separate chip pair (loaded posts only). Collections: Hue and Brightness
// are plain sorts in the radio list.
PopupSurface {
    id: root
    property bool explore: true
    property var sorts: ["Newest", "Oldest", "Highest score", "Random"]
    property string sort: "Newest"
    property string arrange: ""        // explore only: "Hue" | "Brightness" | ""
    property int swatch: -1
    width: col.implicitWidth + 18
    height: col.implicitHeight + 18

    component Title: Text {
        color: Theme.textMuted; font.pixelSize: 12; font.weight: Font.DemiBold; font.family: Theme.fontFamily
        Layout.leftMargin: 4
    }
    ColumnLayout {
        id: col
        x: 9; y: 9
        spacing: 2
        Title { text: "Sorting" }
        Repeater {
            model: root.sorts
            Radio { required property string modelData; text: modelData; checked: root.sort === modelData }
        }
        Rectangle { Layout.fillWidth: true; Layout.topMargin: 7; Layout.bottomMargin: 8; implicitHeight: 1; color: Theme.separator }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Title { text: "Color" }
            Text { visible: root.explore; text: "· loaded posts"; color: Theme.textFaint
                   font.pixelSize: 12; font.family: Theme.fontFamily }
        }
        Row {
            visible: root.explore
            Layout.leftMargin: 4; Layout.topMargin: 6; Layout.bottomMargin: 4
            spacing: 6
            Chip { text: "Hue"; on: root.arrange === "Hue" }
            Chip { text: "Brightness"; on: root.arrange === "Brightness" }
        }
        Swatches {
            Layout.leftMargin: 7; Layout.topMargin: 8; Layout.bottomMargin: 6
            selected: root.swatch
            size: 18
        }
    }
}
