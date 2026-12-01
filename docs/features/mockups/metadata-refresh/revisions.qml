import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// The change summary opened: tag diff of the latest refresh, a held rating change, and the
// revision history with "Use this version".
ViewerFrame {
    id: frame
    hue: 0.08; seed: 33; aspect: 0.75
    panelWidth: 340
    panel: Column {
        x: 0; y: 64
        width: frame.panelWidth - 8
        spacing: 8
        DetailsCard {
            width: parent.width
            checked: "Updated 2 Nov 2026"
            change: "4 tags added, 1 removed"
            changeOpen: true
            held: "Rating change waiting"
        }
        ViewerGlass {
            id: card
            width: parent.width
            radius: 14
            implicitHeight: col.implicitHeight + 36
            component Head: Text { color: "#c6cdd8"; font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
            component TagLine: Item {
                id: tl
                property string sign: "+"
                property string label
                property color tint: Theme.blue
                property bool removed: false
                width: parent ? parent.width : 0; height: 20
                Text { width: 14; y: 2; text: tl.sign; color: "#6e7887"; font.pixelSize: 12; font.family: Theme.fontFamily }
                Text {
                    x: 14; y: 2; text: tl.label; color: tl.tint; opacity: tl.removed ? 0.55 : 1
                    font.pixelSize: 12; font.family: Theme.fontFamily; font.strikeout: tl.removed
                }
            }
            ColumnLayout {
                id: col
                x: 18; y: 18
                width: parent.width - 36
                spacing: 6
                Head { text: "Rating" }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Text { text: "General"; color: Theme.text; font.pixelSize: 12 }
                    Icon { name: "right"; size: 12; color: Theme.textFaint }
                    Text { text: "Sensitive"; color: Theme.yellow; font.pixelSize: 12 }
                    Item { Layout.fillWidth: true }
                }
                Text {
                    Layout.fillWidth: true
                    text: "Held until you decide. Safe workspaces already hide this post."
                    color: Theme.textFaint; font.pixelSize: 11; wrapMode: Text.Wrap
                }
                Row {
                    Layout.topMargin: 2
                    spacing: 4
                    TaskButton { text: "Apply" }
                    TaskButton { text: "Keep General"; quiet: true }
                }
                Rectangle { Layout.fillWidth: true; Layout.topMargin: 8; Layout.bottomMargin: 6; Layout.preferredHeight: 1; color: "#1fffffff" }
                Head { text: "Tags" }
                Column {
                    Layout.fillWidth: true
                    TagLine { label: "blue sky" }
                    TagLine { label: "cloud" }
                    TagLine { label: "outdoors" }
                    TagLine { label: "absurdres"; tint: Theme.yellow }
                    TagLine { sign: "−"; label: "sky"; removed: true }
                }
                Rectangle { Layout.fillWidth: true; Layout.topMargin: 8; Layout.bottomMargin: 6; Layout.preferredHeight: 1; color: "#1fffffff" }
                Head { text: "History" }
                Repeater {
                    model: [
                        { t: "2 Nov 2026", d: "Refreshed · +4 −1", cur: true },
                        { t: "20 Jun 2026", d: "Refreshed · +2", cur: false },
                        { t: "14 Mar 2025", d: "Saved", cur: false }
                    ]
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 28
                        spacing: 8
                        Rectangle {
                            width: 8; height: 8; radius: 4
                            color: modelData.cur ? Theme.blue : "transparent"
                            border.width: 1; border.color: modelData.cur ? Theme.blue : "#5b6472"
                        }
                        Text { text: modelData.t; color: Theme.text; font.pixelSize: 12 }
                        Text { Layout.fillWidth: true; text: modelData.d; color: Theme.textMuted; font.pixelSize: 11; elide: Text.ElideRight }
                        TaskButton { visible: !modelData.cur; text: "Use"; quiet: true }
                        Text { visible: modelData.cur; text: "Current"; color: Theme.textFaint; font.pixelSize: 11; rightPadding: 9 }
                    }
                }
            }
        }
    }
}
