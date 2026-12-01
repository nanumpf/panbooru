import QtQuick
import Panbooru
import "../kit"

// Quick Look: Space on the hovered tile opens a peek over the gallery. Not the viewer: no
// backdrop, no tags, no zoom. Arrows move to neighbors, Space or Escape closes, Enter opens the
// viewer at this post.
AppFrame {
    id: frame
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red, active: true },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    ExploreView { id: ex; search.query: "kantoku"; tileSeed: 5 }

    // Scrim over the whole window (sidebar included), drawn from the frame root.
    Item {
        parent: frame
        anchors.fill: parent
        Rectangle { anchors.fill: parent; color: "#b8000000" }

        Item {
            id: stage
            x: frame.sidebar.width; width: parent.width - x; height: parent.height
            readonly property real aspect: 0.72
            Item {
                id: pic
                height: stage.height - 240
                width: height * stage.aspect
                anchors.horizontalCenter: parent.horizontalCenter
                y: 80
                SquircleMask {
                    anchors.fill: parent
                    radius: 16
                    Art { anchors.fill: parent; hue: 0.04; seed: 17; light: 0.52 }
                }
            }
            // Neighbor hints at the edges of the peek.
            Rectangle {
                x: pic.x - 64; anchors.verticalCenter: pic.verticalCenter
                width: 40; height: 40; radius: 12
                color: "#b3101318"; border.width: 1; border.color: "#1affffff"
                Icon { anchors.centerIn: parent; name: "left"; size: 18; color: Theme.text }
            }
            Rectangle {
                x: pic.x + pic.width + 24; anchors.verticalCenter: pic.verticalCenter
                width: 40; height: 40; radius: 12
                color: "#b3101318"; border.width: 1; border.color: "#1affffff"
                Icon { anchors.centerIn: parent; name: "right"; size: 18; color: Theme.text }
            }
            // Footer: actions, facts, how to get out.
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: pic.y + pic.height + 22
                height: 44; radius: 14
                width: bar.implicitWidth + 16
                color: "#b3101318"; border.width: 1; border.color: "#1affffff"
                Row {
                    id: bar
                    anchors.verticalCenter: parent.verticalCenter
                    x: 8
                    spacing: 6
                    IconButton { iconName: "book-image"; label: "Add to album"; showTooltip: false }
                    IconButton { iconName: "heart-fill"; label: "Unfavorite"; iconColor: Theme.red; showTooltip: false }
                    Rectangle { width: 1; height: 20; color: "#2affffff"; anchors.verticalCenter: parent.verticalCenter }
                    Item { width: 6; height: 1 }
                    Text { text: "2480 × 3508"; color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily
                           anchors.verticalCenter: parent.verticalCenter }
                    Text { text: "·  12 of 240"; color: Theme.textMuted; font.pixelSize: 13; font.family: Theme.fontFamily
                           anchors.verticalCenter: parent.verticalCenter }
                    Item { width: 14; height: 1 }
                    Rectangle { width: 1; height: 20; color: "#2affffff"; anchors.verticalCenter: parent.verticalCenter }
                    Item { width: 8; height: 1 }
                    KeyCaps { shortcut: "Enter"; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: "Open"; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
                           anchors.verticalCenter: parent.verticalCenter }
                    Item { width: 8; height: 1 }
                    KeyCaps { shortcut: "Space"; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: "Close"; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
                           anchors.verticalCenter: parent.verticalCenter }
                    Item { width: 8; height: 1 }
                }
            }
        }
    }
}
