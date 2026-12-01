import QtQuick
import Panbooru
import "../kit"

// Full window: colored query, live count beside the filter buttons, autocomplete open for the
// tag at the caret. The gallery still shows the applied search; Search is pending.
AppFrame {
    sidebar.views: [
        { label: "kantoku hatsune_miku", icon: "artist", color: Theme.red, active: true },
        { label: "scenery sky", icon: "search" },
        { label: "landscape", icon: "search" }
    ]
    Item {
        anchors.fill: parent
        MockGallery {
            x: 14; y: 74; width: parent.width - 28
            tiles: sample(40, 5)
        }
        FieldBar {
            id: bar
            x: 26; y: 16; width: parent.width - 52
            count: "1,284"
            search: "pending"
            tokens: [
                { segs: [{ s: "kantoku", c: Theme.red }] },
                { segs: [{ s: "hatsune_miku", c: Theme.green }] },
                { segs: [{ s: "-", c: Theme.textFaint }, { s: "1boy", c: Theme.blue }] },
                { segs: [{ s: "score", c: Theme.textMuted }, { s: ":>", c: Theme.textFaint }, { s: "20", c: Theme.text }] },
                { segs: [{ s: "blue_h", c: Theme.text }], caret: true }
            ]
        }
        // Autocomplete (same look as SearchRow's suggestPopup).
        PopupSurface {
            x: bar.x + bar.field.x; y: bar.y + bar.field.y + bar.field.height + 6
            width: bar.field.width; height: list.height + 12
            Column {
                id: list
                x: 6; y: 6; width: parent.width - 12
                Repeater {
                    model: [
                        { n: "blue hair", c: Theme.blue, k: "1,688,204" },
                        { n: "blue headwear", c: Theme.blue, k: "148,930" },
                        { n: "blue hoodie", c: Theme.blue, k: "21,476" },
                        { n: "blue hat", c: "#888f99", k: "12,051" },
                        { n: "blue halo", c: Theme.blue, k: "3,912" }
                    ]
                    Rectangle {
                        required property var modelData
                        required property int index
                        width: list.width; height: 32; radius: Theme.radiusMenuItem
                        color: "transparent"
                        Text { x: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.n; color: modelData.c
                               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                               text: modelData.k; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                    }
                }
            }
        }
    }
}
