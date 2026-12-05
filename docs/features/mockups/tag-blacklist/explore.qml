import QtQuick
import Panbooru
import "../kit"

// Explore with blacklisted tags sent as -tag: pages stay full and the progress exact. The search
// field shows a quiet "Blacklist on"; its tooltip lists the tags left out and the ones skipped
// because the query asks for them. Clicking runs the search without the blacklist as a new view.
AppFrame {
    id: frame
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky blood", icon: "search", active: true } ]
    Tok { id: k }
    Item {
        anchors.fill: parent
        MockGallery {
            x: 14; y: 16 + 44 + 14
            width: parent.width - 28
            tiles: sample(34, 5)
        }
        SearchBar {
            id: bar
            x: 26; y: 16; width: parent.width - 52
            richQuery: k.g("scenery") + " " + k.g("sky") + " " + k.g("blood")
            trailing: Component {
                Rectangle {
                    implicitWidth: hr.implicitWidth + 18; implicitHeight: 26
                    radius: 7; color: Theme.buttonHover
                    Row {
                        id: hr
                        anchors.centerIn: parent
                        spacing: 6
                        Icon { name: "eye"; size: 14; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: "Blacklist on"; color: Theme.textMuted; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                    }
                }
            }
        }
        // tooltip of "Blacklist on" (PbToolTip look), under the hovered control
        Rectangle {
            x: bar.width - 4 * 32 - 230; y: 16 + 44 + 2
            width: tcol.implicitWidth + 24; height: tcol.implicitHeight + 16
            radius: 8; color: "#f2181b21"; border.width: 1; border.color: Theme.popupBorder
            Column {
                id: tcol
                x: 12; y: 8
                spacing: 4
                Text { text: "Left out: " + k.g("gore") + ", " + k.a("artist_name") + ", " + k.m("photo_(medium)") + ", " + k.r("explicit");
                       textFormat: Text.StyledText; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
                Text { text: "Not left out (in the query): " + k.g("blood");
                       textFormat: Text.StyledText; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily }
                Text { text: "Click to search without the blacklist";
                       color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
            }
        }
    }
}
