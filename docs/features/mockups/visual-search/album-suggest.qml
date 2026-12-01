import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Album picker from a tile: the album whose images are closest to this post comes first,
// marked "Suggested" in faint text. Nothing is added on its own.
AppFrame {
    ExploreView {
        id: ex
        search.richQuery: "<font color='" + Theme.red + "'>kantoku</font>"
        search.query: "kantoku"
        tileSeed: 5
        // Hover actions on the third tile of the first row.
        Component.onCompleted: { const t = ex.gallery.sample(40, 5); t[3].favorite = true; ex.gallery.tiles = t; }
        Row {
            id: actions
            x: 877; y: ex.galleryTop + 7
            spacing: 5
            Rectangle { id: albumBtn; width: 29; height: 29; radius: 9; color: "#d9292e3b"
                Icon { anchors.centerIn: parent; name: "book-image"; size: 16; color: "white" } }
            Rectangle { width: 29; height: 29; radius: 9; color: "#9c10131c"
                Icon { anchors.centerIn: parent; name: "heart-fill"; size: 16; color: Theme.red } }
        }
        PopupSurface {
            x: actions.x; y: actions.y + 29 + 6
            width: 268 + 16; height: pick.implicitHeight + 16
            ColumnLayout {
                id: pick
                x: 8; y: 8
                width: 268
                spacing: 4
                Text { Layout.leftMargin: 6; Layout.topMargin: 2; text: qsTr("Albums"); color: Theme.textMuted
                       font.pixelSize: 12; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
                Repeater {
                    model: [ { n: "Wallpapers", s: true }, { n: "Sketches" }, { n: "Night scenes" }, { n: "Kantoku best" } ]
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 2
                        PbCheckBox { Layout.fillWidth: true; Layout.preferredWidth: 10; text: modelData.n; checked: false }
                        Text { visible: !!modelData.s; text: qsTr("Suggested"); color: Theme.textFaint
                               font.pixelSize: 11; font.family: Theme.fontFamily; Layout.rightMargin: 4 }
                        IconButton { iconName: "target"; label: "Use as target"; iconSize: 16
                                     implicitWidth: 28; implicitHeight: 28; iconColor: Theme.textMuted }
                    }
                }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.separator }
                PbButton { Layout.fillWidth: true; variant: "quiet"; iconName: "plus"; text: qsTr("Create album") }
            }
        }
    }
}
