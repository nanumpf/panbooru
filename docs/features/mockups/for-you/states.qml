import QtQuick
import QtQuick.Layouts
import Panbooru

// Close-up at 1:1 scale: one card in each state, plus its context menu.
Rectangle {
    width: 1620; height: 330
    color: Theme.background
    Data { id: data }

    Row {
        x: 36; y: 34
        spacing: 52
        Repeater {
            model: [
                { cap: "Resting", title: data.t(data.g, "frieren"), reason: "In 27 saved posts, never searched", hue: 0.36, seed: 5 },
                { cap: "Hover", title: data.t(data.r, "wlop"), reason: "You've saved 41 posts by wlop", hue: 0.58, seed: 3, hovered: true },
                { cap: "Loading previews", title: data.t(data.b, "cityscape") + " " + data.t(data.b, "rain"), reason: "Together in 14 saved posts", loading: true },
                { cap: "Offline: your own saved posts", title: data.t(data.g, "rem_(re:zero)"), reason: "In 19 saved posts", hue: 0.64, seed: 12, offline: true },
                { cap: "Not interested", dismissed: true, dismissedText: "Won't suggest mika_pikazo again" }
            ]
            Column {
                required property var modelData
                spacing: 22
                Text { text: modelData.cap; color: Theme.textFaint; font.pixelSize: 11; font.weight: Font.DemiBold
                       font.letterSpacing: 0.4; font.family: Theme.fontFamily }
                SuggestionCard {
                    width: 220
                    title: modelData.title || ""; reason: modelData.reason || ""
                    hue: modelData.hue || 0.6; seed: modelData.seed || 1
                    hovered: !!modelData.hovered; loading: !!modelData.loading; offline: !!modelData.offline
                    dismissed: !!modelData.dismissed; dismissedText: modelData.dismissedText || ""
                }
            }
        }
    }

    Text { x: 1354; y: 34; text: "Right-click"; color: Theme.textFaint; font.pixelSize: 11; font.weight: Font.DemiBold
           font.letterSpacing: 0.4; font.family: Theme.fontFamily }
    // Context menu of the hovered card (static copy of ContextMenu's look).
    PopupSurface {
        x: 1354; y: 72
        width: 230; height: menu.implicitHeight + 12
        ColumnLayout {
            id: menu
            x: 6; y: 6; width: parent.width - 12
            spacing: 0
            Repeater {
                model: [
                    { label: "Open", icon: "search", keys: "Enter" },
                    { label: "Open in background", icon: "plus", keys: "Mod+Enter", hi: true },
                    { label: "Save search", icon: "saved" },
                    { label: "Why this?", icon: "eye", sep: true },
                    { label: "Not interested", icon: "x" }
                ]
                ColumnLayout {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: 0
                    Rectangle { visible: !!modelData.sep; Layout.fillWidth: true; Layout.preferredHeight: 1
                                Layout.topMargin: 5; Layout.bottomMargin: 5; Layout.leftMargin: 4; Layout.rightMargin: 4
                                color: Theme.separator }
                    Rectangle {
                        Layout.fillWidth: true; Layout.preferredHeight: 32
                        radius: Theme.radiusMenuItem
                        color: modelData.hi ? Theme.popupHover : "transparent"
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                            spacing: 10
                            Icon { name: modelData.icon; size: 16; color: Theme.text }
                            Text { Layout.fillWidth: true; text: modelData.label; color: Theme.text
                                   font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                            KeyCaps { shortcut: modelData.keys || "" }
                        }
                    }
                }
            }
        }
    }
}
