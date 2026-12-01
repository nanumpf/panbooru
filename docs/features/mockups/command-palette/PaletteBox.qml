import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Static Cmd+K palette: query line, grouped result rows, footer key hints.
//   scope: faint text before the query ("Wallpapers") for an album-scoped search
//   query: StyledText; "" shows `placeholder`
//   sections: [{ title, rows: [{ icon, color?, cover?, hue?, label (StyledText), detail?, keys?, selected? }] }]
//   hints: [{ keys, label }]
PopupSurface {
    id: root
    property string scope: ""
    property string query: ""
    property string placeholder: "Go to a view, album or action…"
    property var sections: []
    property var hints: [{ keys: "Enter", label: "Open" }, { keys: "Mod+Enter", label: "In new view" }, { keys: "Esc", label: "Close" }]
    width: 640
    height: col.implicitHeight
    radius: Theme.radiusPopup + 1

    Column {
        id: col
        width: parent.width
        // Query line
        Item {
            width: parent.width; height: 52
            Icon { name: "search"; size: 18; color: Theme.textMuted; x: 18; anchors.verticalCenter: parent.verticalCenter }
            Row {
                x: 48; anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                Rectangle { width: 1.5; height: 19; color: Theme.text; anchors.verticalCenter: parent.verticalCenter
                            visible: root.query === "" && root.scope === "" }
                Text { visible: root.scope !== ""; text: root.scope; color: Theme.textMuted
                       font.pixelSize: 15; font.family: Theme.fontFamily }
                Text { visible: root.scope !== ""; text: "  ›  "; color: Theme.textFaint
                       font.pixelSize: 15; font.family: Theme.fontFamily }
                Text {
                    text: root.query !== "" ? root.query : root.placeholder
                    textFormat: Text.StyledText
                    color: root.query !== "" ? Theme.text : Theme.textFaint
                    font.pixelSize: 15; font.family: Theme.fontFamily
                }
                Rectangle { width: 1.5; height: 19; color: Theme.text; anchors.verticalCenter: parent.verticalCenter
                            visible: root.query !== "" || root.scope !== "" }
            }
        }
        Rectangle { width: parent.width; height: 1; color: Theme.separator }
        Item { width: 1; height: 6 }
        Repeater {
            model: root.sections
            Column {
                id: sec
                required property var modelData
                required property int index
                width: col.width
                Item {
                    width: parent.width; height: 9
                    visible: !sec.modelData.title && sec.index > 0
                    Rectangle { x: 18; width: parent.width - 36; height: 1; y: 4; color: "#272d38" }
                }
                Item {
                    width: parent.width; height: sec.modelData.title ? 28 : 0
                    visible: !!sec.modelData.title
                    Text { x: 18; anchors.bottom: parent.bottom; anchors.bottomMargin: 6
                           text: sec.modelData.title || ""; color: Theme.textFaint
                           font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
                }
                Repeater {
                    model: sec.modelData.rows
                    Item {
                        id: r
                        required property var modelData
                        width: sec.width; height: 36
                        Rectangle {
                            x: 6; width: parent.width - 12; height: parent.height; radius: Theme.radiusMenuItem
                            color: r.modelData.selected ? Theme.popupActive : "transparent"
                        }
                        Item {
                            x: 18; width: 22; height: 22; anchors.verticalCenter: parent.verticalCenter
                            Icon { visible: !r.modelData.cover; anchors.centerIn: parent; name: r.modelData.icon || "search"
                                   size: 17; color: r.modelData.color || "#a5a9b4" }
                            Tile { visible: !!r.modelData.cover; anchors.fill: parent; radius: 6; hue: r.modelData.hue || 0.5; seed: 7 }
                        }
                        Row {
                            x: 50; anchors.verticalCenter: parent.verticalCenter
                            spacing: 10
                            Text { text: r.modelData.label; textFormat: Text.StyledText; color: r.modelData.labelColor || Theme.text
                                   font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                            Text { text: r.modelData.detail || ""; color: Theme.textFaint; visible: text !== ""
                                   font.pixelSize: 12; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                        }
                        KeyCaps { shortcut: r.modelData.keys || ""; anchors.right: parent.right; anchors.rightMargin: 18
                                  anchors.verticalCenter: parent.verticalCenter }
                    }
                }
            }
        }
        Item { width: 1; height: 6 }
        Rectangle { width: parent.width; height: 1; color: Theme.separator; visible: root.hints.length > 0 }
        Item {
            width: parent.width; height: root.hints.length > 0 ? 36 : 0
            Row {
                x: 18; anchors.verticalCenter: parent.verticalCenter
                spacing: 16
                Repeater {
                    model: root.hints
                    Row {
                        required property var modelData
                        spacing: 6
                        KeyCaps { shortcut: modelData.keys; color: Theme.textFaint; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: modelData.label; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
                               anchors.verticalCenter: parent.verticalCenter }
                    }
                }
            }
        }
    }
}
