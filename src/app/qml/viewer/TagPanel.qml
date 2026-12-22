import QtQuick
import Panbooru

// Tags grouped by category (artist, character, copyright, metadata, general, deprecated) with
// post counts. Tag gestures (UI Decisions section 16):
//   click: nothing   double-click: replace   Shift-click: append
//   Cmd/Ctrl-click or middle-click: branch (background view)   right-click: menu
ViewerGlass {
    id: root

    property var groups: []
    /// `anchor`: the clicked tag label (a background-view toast sits left of it).
    signal tagActivated(string tag, string mode, var anchor)

    radius: 14
    implicitHeight: col.implicitHeight + 36

    readonly property var colors: ({
        artist: Theme.red, character: Theme.green, copyright: Theme.pink,
        metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99"
    })

    ContextMenu {
        id: menu
        property string tag: ""
        property Item anchor: null
        onTriggered: id => root.tagActivated(menu.tag, id, menu.anchor)
    }

    Column {
        id: col
        x: 18; y: 18
        width: parent.width - 36
        spacing: 12
        Repeater {
            model: root.groups
            delegate: Column {
                id: group
                required property var modelData
                width: col.width
                spacing: Shell.compact ? 0 : 5 // its rows are tall enough there
                Text {
                    textFormat: Text.PlainText
                    text: group.modelData.label
                    color: "#c6cdd8"
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    font.family: Theme.fontFamily
                }
                Repeater {
                    model: group.modelData.tags
                    delegate: Item {
                        id: row
                        objectName: "tagRow"
                        required property var modelData
                        width: group.width
                        height: Math.max(label.implicitHeight + 4, Theme.touchTarget)
                        Text {
                            id: label
                            textFormat: Text.PlainText
                            y: (parent.height - height) / 2
                            width: parent.width - countText.implicitWidth - 12
                            text: row.modelData.display
                            wrapMode: Text.Wrap
                            color: root.colors[group.modelData.category] || Theme.blue
                            font.pixelSize: 12
                            font.family: Theme.fontFamily
                            font.underline: area.containsMouse
                        }
                        Text {
                            id: countText
                            textFormat: Text.PlainText
                            anchors.right: parent.right
                            y: label.y + 2
                            text: row.modelData.count === null ? "" : Number(row.modelData.count).toLocaleString(Qt.locale(), "f", 0)
                            color: "#6e7887"
                            font.pixelSize: 10
                            font.family: Theme.fontFamily
                        }
                        MouseArea {
                            id: area
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: mouse => {
                                const mods = mouse.modifiers;
                                const tag = row.modelData.name;
                                if (mouse.button === Qt.MiddleButton)
                                    root.tagActivated(tag, "branch", label);
                                else if (mouse.button === Qt.RightButton)
                                    root.openMenu(tag, label, area, mouse.x, mouse.y);
                                else if (mods & (Qt.ControlModifier | Qt.MetaModifier))
                                    root.tagActivated(tag, "branch", label);
                                else if (mods & Qt.ShiftModifier)
                                    root.tagActivated(tag, "append", label);
                            }
                            // The right-click of a finger. Not accepted elsewhere: the click then
                            // still follows a long press.
                            onPressAndHold: mouse => {
                                if (Shell.compact)
                                    root.openMenu(row.modelData.name, label, area, mouse.x, mouse.y);
                                else
                                    mouse.accepted = false;
                            }
                            onDoubleClicked: mouse => {
                                if (mouse.button === Qt.LeftButton && mouse.modifiers === Qt.NoModifier)
                                    root.tagActivated(row.modelData.name, "replace", label);
                            }
                        }
                    }
                }
            }
        }
    }

    function openMenu(tag, anchor, item, x, y) {
        menu.tag = tag;
        menu.anchor = anchor;
        menu.show(item, x, y, [
            { id: "replace", label: qsTr("Search"), icon: "search" },
            { id: "append", label: qsTr("Append to search"), icon: "plus" },
            { id: "branch", label: qsTr("Open in background"), icon: "panel" }
        ]);
    }
}
