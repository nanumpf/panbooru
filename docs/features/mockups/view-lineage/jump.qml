import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Finding a view among many: Mod+K opens a small "Go to view" field over the content. Results
// match title and query; the muted note names the parent so same-named views can be told apart.
Rectangle {
    id: page
    width: 1440; height: 900
    color: Theme.background

    FullSidebar {
        id: side
        rows: [
            { label: "blue sky cloud" },
            { label: "scenery sky" },
            { label: "kantoku", icon: "artist", tint: Theme.red, active: true },
            { label: "hatsune miku", icon: "character", tint: Theme.green, depth: 1 },
            { label: "vocaloid", tint: Theme.pink, depth: 2 },
            { label: "school uniform", depth: 1 },
            { label: "1girl solo" },
            { label: "wlop", icon: "artist", tint: Theme.red },
            { label: "night city", depth: 1 },
            { label: "ponytail" },
            { label: "long hair", depth: 1 },
            { label: "hatsune miku", icon: "character", tint: Theme.green, depth: 1 },
            { label: "sunset beach" },
            { label: "original" , tint: Theme.pink }
        ]
    }
    Item {
        x: side.width; width: parent.width - x; height: parent.height
        clip: true
        ExploreView { search.query: "kantoku"; tileSeed: 5 }
    }

    component Result: Rectangle {
        property string label
        property string icon: "search"
        property color tint: Theme.blue
        property string note: ""
        property string when: ""
        property bool hot: false
        Layout.fillWidth: true
        implicitHeight: 36
        radius: Theme.radiusMenuItem
        color: hot ? Theme.popupHover : "transparent"
        RowLayout {
            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 12
            spacing: 10
            Icon { name: icon; size: 15; color: tint }
            Text { text: label; color: tint; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            Text { text: note; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily; Layout.fillWidth: true }
            Text { text: when; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
        }
    }

    PopupSurface {
        x: side.width + (page.width - side.width - width) / 2; y: 92
        width: 520
        height: col.implicitHeight + 16
        ColumnLayout {
            id: col
            x: 8; y: 8; width: parent.width - 16
            spacing: 2
            Rectangle {
                Layout.fillWidth: true; Layout.bottomMargin: 6
                implicitHeight: 40
                radius: Theme.radiusField; color: Theme.fieldBg
                border.width: 1; border.color: Theme.focus
                RowLayout {
                    anchors.fill: parent; anchors.leftMargin: 12; anchors.rightMargin: 10
                    spacing: 10
                    Icon { name: "search"; size: 16; color: Theme.textMuted }
                    Row {
                        Layout.fillWidth: true
                        Text { text: "miku"; color: Theme.text; font.pixelSize: 14; font.family: Theme.fontFamily }
                        Rectangle { width: 1.5; height: 17; color: Theme.text; anchors.verticalCenter: parent.verticalCenter }
                    }
                    KeyCaps { shortcut: "Esc" }
                }
            }
            Result { label: "hatsune miku"; icon: "character"; tint: Theme.green; note: "from kantoku"; when: "Now"; hot: true }
            Result { label: "hatsune miku"; icon: "character"; tint: Theme.green; note: "from ponytail"; when: "3 days" }
            Result { label: "miku append"; icon: "character"; tint: Theme.green; when: "2 weeks" }
            Result { label: "vocaloid"; tint: Theme.pink; note: "from hatsune miku"; when: "Now" }
        }
    }
}
