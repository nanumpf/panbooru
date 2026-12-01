import QtQuick
import Panbooru
import "../kit"

// Explore with the blacklist in Hide mode: matching posts leave no gap; the search field carries
// a quiet "6 hidden" (eye icon, faint text). Clicking it shows them for this search, blurred.
AppFrame {
    id: frame
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search", active: true } ]
    Tok { id: k }
    Item {
        anchors.fill: parent
        BlurGallery {
            x: 14; y: 16 + 44 + 14
            width: parent.width - 28
            tiles: sample(34, 5)
        }
        SearchBar {
            x: 26; y: 16; width: parent.width - 52
            richQuery: k.g("scenery") + " " + k.g("sky")
            trailing: Component {
                Rectangle {
                    implicitWidth: hr.implicitWidth + 18; implicitHeight: 26
                    radius: 7; color: "transparent"
                    Row {
                        id: hr
                        anchors.centerIn: parent
                        spacing: 6
                        Icon { name: "eye"; size: 14; color: Theme.textFaint; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: "6 hidden"; color: Theme.textFaint; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                    }
                    Rectangle { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; anchors.rightMargin: -2; width: 1; height: 18; color: Theme.separator }
                }
            }
        }
    }
}
