import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Favorites with the blacklist in Blur mode (the library default): your own saved posts stay in
// place, blurred, with a glass eye. Hover widens it to a "Show" pill that shows that post in place
// until you leave the page; a plain click on the tile opens the viewer, blurred.
AppFrame {
    id: frame
    sidebar.page: "favorites"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]
    Item {
        anchors.fill: parent
        BlurGallery {
            x: 14; y: 112
            width: parent.width - 28
            tiles: {
                const t = sample(30, 8);
                t[3].blurred = true; t[3].peek = true;
                t[9].blurred = true;
                t[15].blurred = true;
                t[1].favorite = false;
                return t;
            }
        }
        Rectangle {
            width: parent.width; height: 106; color: Theme.background
            Text { x: 26; y: 10; height: 34; verticalAlignment: Text.AlignVCenter; text: "Favorites"; color: Theme.text; font.pixelSize: 22; font.weight: Font.Medium }
            Item {
                x: 26; y: 54; width: parent.width - 52; height: 44; clip: true
                SearchBar {
                    x: -40; width: parent.width + 40
                    trailing: Component {
                        Row {
                            spacing: 6; rightPadding: 10
                            Icon { name: "eye"; size: 14; color: Theme.textFaint; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: "3 blurred"; color: Theme.textFaint; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                        }
                    }
                }
            }
        }
    }
}
