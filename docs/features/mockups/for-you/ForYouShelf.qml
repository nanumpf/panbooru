import QtQuick
import QtQuick.Layouts
import Panbooru

// The "For you" shelf at the top of a blank New search view: header line, then one column per
// group (Artists, Characters, Tag combinations, From your albums) with two suggestions each.
Item {
    id: root
    property string basis: "From 1,284 saved posts"
    property var groups: []
    property int perGroup: 2
    readonly property real colGap: 28
    readonly property real colW: (width - colGap * (groups.length - 1)) / Math.max(1, groups.length)
    height: 46 + 30 + perGroup * 164 + (perGroup - 1) * 22

    // Header
    Item {
        id: head
        width: parent.width; height: 34
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 12
            Text { text: "For you"; color: Theme.text; font.pixelSize: 16; font.weight: Font.DemiBold
                   font.family: Theme.fontFamily; anchors.baseline: basisText.baseline }
            Text { id: basisText; text: root.basis; color: Theme.textFaint; font.pixelSize: 12
                   font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter; anchors.verticalCenterOffset: 1 }
        }
        Row {
            anchors.right: parent.right; anchors.rightMargin: -6; anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            IconButton { iconName: "shuffle"; label: "Show others"; iconColor: Theme.textMuted; iconSize: 16 }
            IconButton { iconName: "up"; label: "Collapse"; iconColor: Theme.textMuted; iconSize: 16 }
        }
    }

    Row {
        y: 46
        spacing: root.colGap
        Repeater {
            model: root.groups
            Column {
                id: col
                required property var modelData
                width: root.colW
                spacing: 0
                Item {
                    width: parent.width; height: 30
                    Row {
                        spacing: 7
                        Icon { name: col.modelData.icon; size: 14; color: col.modelData.color
                               anchors.verticalCenter: parent.verticalCenter }
                        Text { text: col.modelData.label; color: Theme.textMuted; font.pixelSize: 12
                               font.weight: Font.Medium; font.family: Theme.fontFamily
                               anchors.verticalCenter: parent.verticalCenter }
                    }
                    Text {
                        anchors.right: parent.right; anchors.top: parent.top; anchors.topMargin: 1
                        text: col.modelData.more || ""
                        color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
                    }
                }
                Column {
                    spacing: 22
                    Repeater {
                        model: col.modelData.items
                        SuggestionCard {
                            required property var modelData
                            width: col.width
                            title: modelData.title; reason: modelData.reason
                            hue: modelData.hue; seed: modelData.seed
                            hovered: !!modelData.hovered; loading: !!modelData.loading
                            dismissed: !!modelData.dismissed; dismissedText: modelData.dismissedText || ""
                            offline: !!modelData.offline
                        }
                    }
                }
            }
        }
    }
}
